// SC8280XP inherited-panel scanout. Register values and ordering are from
// spec/sc8280xp-display.md sections 12, 13 and 18–21.
// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#include <linux/kernel.h>
#include <linux/io.h>
#include <linux/delay.h>
#include <linux/ktime.h>
#include "pd_fbsd_os.h"
#include "pd_msm.h"
#include "sc8280xp_dpu.h"

#define SOURCE 0x5014
#define FLUSH 0x16018
#define REQUEST 0x200c1
#define ENABLE 0x1010
#define STATUS 0x1014
#define ACK 0x1018
#define VSYNC (1u << 23)
#define UNDERRUN (1u << 22)
#define FRAME 0x3a0ac
#define LINE 0x3a0b0
#define CB 0x84000
// Hardware cursor, sc8280xp-display.md section 22. Offsets are from the MDSS
// base, which is DPU offset + 0x1000.
#define CURSOR_PIPE 0x29000         // sspp_10, DPU +0x28000 (22.2)
#define CURSOR_CLK 0x12bc           // DPU +0x2bc, bit 8 set then cleared (22.5)
#define LM0 0x45000                 // DPU +0x44000
#define LM1 0x46000                 // DPU +0x45000
#define CTL0 0x16000                // DPU +0x15000
#define CURSOR_FLUSH (1u << 24)     // flush bit with the cursor staged (22.4)
#define CURSOR_DIM 64               // a choice (22.8), not a limit found
#define CURSOR_PITCH (CURSOR_DIM * 4)
#define CURSOR_SLOT_BYTES (CURSOR_PITCH * CURSOR_DIM)
// Three slots can be busy at once: latched, applied and wanted. A fourth is
// always free to draw into.
#define CURSOR_SLOTS 4
#define CURSOR_BYTES (CURSOR_SLOT_BYTES * CURSOR_SLOTS)
static struct sc8280xp_scanout scanout;
static size_t mapped_bytes, table_bytes;
static unsigned next_table;
static u32 address[4];              // the flip pair, the console, the cursor slots

static void *mdss, *smmu, *allocation;
static u64 *tables;
static u64 table_phys;
static u32 saved_enable, last_frame, generation;
static u64 sequence, timestamp, completed_seq, completed_ns, underruns;
static bool pending, attached, translating;
static const u32 bank_offsets[] = {0, 0x10, 0x30, 0x38};
static u32 saved_bank[4];
static u64 saved_ttbr;

// What a slot holds: a cursor image, shifted left and up by the part clipped
// off the screen's left and top edges. The source origin register is never
// nonzero under Linux (22.3), so left and top clipping is done in the image.
struct cursor_slot {
    u32 image, sx, sy;              // image generation 0: nothing
};
// The cursor as shown on screen: a slot, its clipped size and its position.
struct cursor_view {
    bool shown;
    unsigned slot;
    u32 x, y, w, h;
};
static struct {
    // process context, serialized by the caller (the framebuffer lock)
    u32 pixels[CURSOR_DIM * CURSOR_DIM];
    u32 width, height, image;       // image 0: none set
    s32 x, y;
    struct cursor_slot slots[CURSOR_SLOTS];
    u32 *cpu;                       // uncached view of the slots
    void *allocation;
    u64 phys;
    // under pdos_wait_lock: wanted by process context, applied by the vblank
    // interrupt, latched once a vblank consumes the flush that applied it
    struct cursor_view want, applied;
    bool dirty, applied_pending;
    unsigned latched;
    // LM0's staging as the firmware left it, restored for the console. The
    // firmware stages the primary at 5 in LM0 alone (22.9); the cursor uses
    // Linux's LM0 staging, primary 2 and cursor 3 (22.4).
    bool restaged;
    u32 fw_ctl0, fw_lm0, fw_lm0_20, fw_lm0_24, fw_lm0_38, fw_lm0_3c;
} cursor;

static bool inherited(void)
{
    const u32 dimensions = scanout.height << 16 | scanout.width;
    const struct { u32 reg, value; } state[] = {
        {0x5000, dimensions}, {0x5008, 0}, {0x500c, dimensions}, {0x5010, 0},
        {SOURCE, address[2]}, {0x5018, 0}, {0x501c, 0}, {0x5020, 0},
        {0x5024, scanout.pitch}, {0x5028, 0}, {0x5030, 0x237ff}, {0x5034, 0x03020001},
        {0x5038, 0x80000000}, {ENABLE, 0},
    };
    for (unsigned i = 0; i < ARRAY_SIZE(state); i++)
        if (readl(mdss + state[i].reg) != state[i].value)
            return false;
    if ((readl(mdss + FLUSH) & REQUEST) || (readl(smmu) & 1) || readl(smmu + 0x20) != 0x4c017ea2 ||
        readl(smmu + 0x24) != 0x6000006e || readl(smmu + 0x810) != 0x84021000 ||
        readl(smmu + 0xc10) != 4 || readl(smmu + 0x1010) != 0x1f000 ||
        readl(smmu + 0x1810) != 1 || readl(smmu + CB) != 0xe0 ||
        readq(smmu + CB + 0x20) || readq(smmu + CB + 0x28))
        return false;
    for (unsigned i = 0; i < 162; i++)
        if (i != 4 && (readl(smmu + 0x800 + i * 4) & (1u << 31)) &&
            (readl(smmu + 0xc00 + i * 4) & 0x300ff) == 4)
            return false;
    return true;
}

static size_t window_bytes(unsigned slot)
{
    return slot == 3 ? CURSOR_BYTES : mapped_bytes;
}

// The inherited bank bypasses translation, so the initial source IOVA
// must equal the firmware physical address until the identity map is live.
static bool layout(const struct sc8280xp_scanout *config)
{
    u64 bytes = (u64)config->pitch * config->height;
    if (!config->width || !config->height || config->width > 65535 ||
        config->height > 65535 || config->pitch > 65535 ||
        config->pitch < config->width * 4 || (config->pitch & 63) ||
        (config->console_phys & 4095) || config->console_phys >= (1ull << 32))
        return false;
    mapped_bytes = (bytes + 4095) & ~4095ull;
    u64 end = config->console_phys + mapped_bytes;
    if (end > (1ull << 32))
        return false;
    address[2] = config->console_phys;
    // The flip pair, then the cursor slots, placed clear of the console's
    // identity mapping.
    static const unsigned order[] = {0, 1, 3};
    u64 next = 0x200000;
    for (unsigned j = 0; j < ARRAY_SIZE(order); j++) {
        size_t bytes = window_bytes(order[j]);
        if (next < end && next + bytes > config->console_phys)
            next = end;
        if (next + bytes > (1ull << 32))
            return false;
        address[order[j]] = next;
        next += bytes;
    }
    // Upper bound includes shared intermediate tables at window boundaries.
    unsigned pages = 1;
    for (unsigned i = 0; i < ARRAY_SIZE(address); i++) {
        u64 last = address[i] + (u64)window_bytes(i) - 1;
        pages += 1 + (last >> 30) - (address[i] >> 30);
        pages += 1 + (last >> 21) - (address[i] >> 21);
    }
    table_bytes = pages * 4096;
    scanout = *config;
    return true;
}

static u64 *child_table(u64 *entry)
{
    if (!*entry) {
        if (next_table >= table_bytes / 4096)
            return NULL;
        *entry = (table_phys + next_table++ * 4096) | 3;
    }
    return tables + (((*entry & ~4095ull) - table_phys) / sizeof(*tables));
}

static int map_pixels(unsigned slot, const struct pd_msm_chunk *chunks, unsigned count)
{
    u32 va = address[slot];
    unsigned chunk = 0;
    size_t within = 0;
    for (unsigned off = 0; off < window_bytes(slot); off += 4096) {
        if (chunk == count || chunks[chunk].size - within < 4096)
            return -EINVAL;
        u64 phys = chunks[chunk].phys + within;
        if ((phys & 4095) || phys >= (1ull << 36))
            return -EINVAL;
        u32 page_va = va + off;
        u64 *l2 = child_table(&tables[page_va >> 30]);
        u64 *l3 = l2 ? child_table(&l2[(page_va >> 21) & 511]) : NULL;
        if (!l3)
            return -EINVAL;
        l3[(page_va >> 12) & 511] =
            phys | 0xe43; // AF, nG, outer shareable, attr index zero
        within += 4096;
        if (within == chunks[chunk].size) {
            within = 0;
            chunk++;
        }
    }
    return 0;
}

// With the cursor staged, Linux flushes both pipes in every transaction (22.6).
static u32 flush_bits(void)
{
    return REQUEST | (cursor.applied.shown ? CURSOR_FLUSH : 0);
}

static void write_address(u32 addr)
{
    writel(addr, mdss + SOURCE);
    writel(flush_bits(), mdss + FLUSH);
    (void)readl(mdss + FLUSH);
}

static void set_bits(u32 reg, u32 bits, bool on)
{
    u32 v = readl(mdss + reg);
    writel(on ? v | bits : v & ~bits, mdss + reg);
}

// Writes a cursor view to the pipe, mixers and CTL, then flushes (22.6). Only
// the registers that change with the cursor are written: nothing here clears
// the primary's staging or blend, so they keep their inherited values, unlike
// Linux, which zeroes and rewrites them each time. Caller holds pdos_wait_lock.
static void program_cursor(const struct cursor_view *v)
{
    if (v->shown) {
        const u32 p = CURSOR_PIPE;
        const u32 size = v->h << 16 | v->w;
        writel(address[3] + v->slot * CURSOR_SLOT_BYTES, mdss + p + 0x14);
        writel(0, mdss + p + 0x18);
        writel(0, mdss + p + 0x1c);
        writel(0, mdss + p + 0x20);
        writel(CURSOR_PITCH, mdss + p + 0x24);
        writel(0, mdss + p + 0x28);
        writel(size, mdss + p + 0x00);
        writel(0, mdss + p + 0x08);
        writel(size, mdss + p + 0x0c);
        writel(v->y << 16 | v->x, mdss + p + 0x10);
        for (u32 o = 0x100; o <= 0x120; o += 0x10) {
            writel(0, mdss + p + o);
            writel(0, mdss + p + o + 4);
            writel(size, mdss + p + o + 8);
        }
        writel(0, mdss + p + 0x170);
        writel(0x237ff, mdss + p + 0x30);       // AR24 linear (22.3)
        writel(0x03020001, mdss + p + 0x34);
        writel(0x80000000, mdss + p + 0x38);
        writel(0x80000000, mdss + p + 0x138);
        writel(9, mdss + p + 0x134);
        writel(0xf, mdss + p + 0x60);
        writel(0xfe00, mdss + p + 0x64);
        writel(0, mdss + p + 0x74);
        writel(0, mdss + p + 0x78);
        writel(1, mdss + p + 0x6c);
        set_bits(CURSOR_CLK, 0x100, true);
        set_bits(CURSOR_CLK, 0x100, false);
        if (!cursor.restaged) {
            writel(0x01000002, mdss + CTL0);
            writel(0x100, mdss + LM0 + 0x20);
            writel(0x00ff0000, mdss + LM0 + 0x24);
            cursor.restaged = true;
        }
        writel(0x00ff0000, mdss + LM0 + 0x3c);
        writel(0x600, mdss + LM0 + 0x38);
        writel(0x6, mdss + LM0);
        writel(3, mdss + CTL0 + 0x70);
        set_bits(CTL0 + 0xfc, 4, true);
    } else {
        if (cursor.restaged)
            writel(0x2, mdss + LM0);
        writel(0, mdss + CTL0 + 0x70);
        set_bits(CTL0 + 0xfc, 4, false);
    }
    cursor.applied = *v;
    cursor.applied_pending = true;
    writel(flush_bits(), mdss + FLUSH);
    (void)readl(mdss + FLUSH);
}

void sc8280xp_dpu_panic(void)
{
    if (!__atomic_load_n(&translating, __ATOMIC_ACQUIRE))
        return;
    write_address(address[2]);
    u64 start = ktime_get_ns();
    while ((readl(mdss + FLUSH) & REQUEST) && ktime_get_ns() - start < 20000000)
        ;
}

static u64 vblank_timestamp(u64 sampled_ns, u32 line, const struct sc8280xp_scanout *mode)
{
    if (!line || line > mode->lines_per_frame || !mode->line_period_ns)
        return sampled_ns;
    u64 elapsed_ns = (u64)(line - 1) * mode->line_period_ns;
    return elapsed_ns <= sampled_ns ? sampled_ns - elapsed_ns : sampled_ns;
}

static void handle_interrupt(u32 entered)
{
    int lock = pdos_wait_lock();
    u32 status = (readl(mdss + 0x10) & 1) ? readl(mdss + STATUS) & (VSYNC | UNDERRUN) : 0;
    if (status)
        writel(status, mdss + ACK);
    if (status & UNDERRUN)
        underruns++;
    if (status & VSYNC) {
        u32 frame = readl(mdss + FRAME);
        u32 line = readl(mdss + LINE);
        timestamp = vblank_timestamp(ktime_get_ns(), line, &scanout);
        sequence += (u32)(frame - last_frame);
        last_frame = frame;
        bool flushed = !(readl(mdss + FLUSH) & (REQUEST | CURSOR_FLUSH));
        if (pending && entered == __atomic_load_n(&generation, __ATOMIC_RELAXED) && flushed) {
            pending = false;
            completed_seq = sequence;
            completed_ns = timestamp;
            pdos_wakeup(&pending, 1);
        }
        // The cursor is applied here, just after a vblank, and so latches at
        // the next one. Its flush only ever adds bits, so it can delay a
        // flip's retirement by a frame but never retire one early.
        if (cursor.applied_pending && flushed) {
            cursor.applied_pending = false;
            if (cursor.applied.shown)
                cursor.latched = cursor.applied.slot;
        }
        if (cursor.dirty && __atomic_load_n(&translating, __ATOMIC_ACQUIRE)) {
            cursor.dirty = false;
            program_cursor(&cursor.want);
        }
    }
    pdos_wait_unlock(lock);
}

void sc8280xp_dpu_interrupt(void)
{
    // Snapshot before taking the lock: a racing flush changes the generation.
    handle_interrupt(__atomic_load_n(&generation, __ATOMIC_ACQUIRE));
}

static int wait_pending(int *lock)
{
    u64 start = ktime_get_ns();
    while (pending) {
        u64 elapsed = ktime_get_ns() - start;
        if (elapsed >= 100000000)
            return -ETIMEDOUT;
        pdos_wait_sleep(&pending, (100000000 - elapsed) / 1000 + 1, 0, lock);
    }
    return 0;
}

// Caller serializes commits, including console recovery. On timeout both
// mappings remain pinned and the next caller must drain this transaction.
int sc8280xp_dpu_flip(unsigned slot, u64 *seq, u64 *ns)
{
    if (!translating || slot >= ARRAY_SIZE(address))
        return -ENODEV;
    int lock = pdos_wait_lock();
    int err = wait_pending(&lock);
    if (!err && address[slot] != address[2] && (readl(smmu + CB + 0x58) & 0xc00001fe))
        err = -EIO;
    if (!err) {
        write_address(address[slot]);
        pending = true;
        __atomic_add_fetch(&generation, 1, __ATOMIC_RELEASE);
        err = wait_pending(&lock);
        if (!err && (readl(smmu + CB + 0x58) & 0xc00001fe))
            err = -EIO;
        if (!err) {
            *seq = completed_seq;
            *ns = completed_ns;
        }
    }
    pdos_wait_unlock(lock);
    return err;
}

// Draws the image, shifted by what is clipped off the left and top, into a
// slot no vblank can be reading: neither latched, applied nor wanted.
static void cursor_slot(u32 sx, u32 sy, unsigned *out)
{
    for (unsigned s = 0; s < CURSOR_SLOTS; s++) {
        struct cursor_slot *slot = &cursor.slots[s];
        if (slot->image == cursor.image && slot->sx == sx && slot->sy == sy) {
            *out = s;
            return;
        }
    }
    int lock = pdos_wait_lock();
    unsigned busy = 1u << cursor.latched;
    if (cursor.applied.shown)
        busy |= 1u << cursor.applied.slot;
    if (cursor.want.shown)
        busy |= 1u << cursor.want.slot;
    pdos_wait_unlock(lock);
    unsigned s = 0;
    while (busy & (1u << s))
        s++;
    // At most three are busy, so one of the four is free.
    u32 *dst = cursor.cpu + s * (CURSOR_SLOT_BYTES / 4);
    for (u32 row = 0; row < CURSOR_DIM; row++)
        for (u32 col = 0; col < CURSOR_DIM; col++)
            dst[row * CURSOR_DIM + col] =
                row + sy < cursor.height && col + sx < cursor.width ?
                cursor.pixels[(row + sy) * CURSOR_DIM + col + sx] : 0;
    wmb();
    cursor.slots[s] = (struct cursor_slot){ .image = cursor.image, .sx = sx, .sy = sy };
    *out = s;
}

// Clips the cursor to the panel and hands the result to the next vblank.
static int cursor_update(void)
{
    struct cursor_view v = { .shown = false };
    s64 x = cursor.x, y = cursor.y;
    if (cursor.image) {
        u32 sx = x < 0 ? (u32)min_t(s64, -x, CURSOR_DIM) : 0;
        u32 sy = y < 0 ? (u32)min_t(s64, -y, CURSOR_DIM) : 0;
        s64 left = x < 0 ? 0 : x, top = y < 0 ? 0 : y;
        s64 w = min_t(s64, (s64)cursor.width - sx, (s64)scanout.width - left);
        s64 h = min_t(s64, (s64)cursor.height - sy, (s64)scanout.height - top);
        if (w > 0 && h > 0) {
            cursor_slot(sx, sy, &v.slot);
            v = (struct cursor_view){ .shown = true, .slot = v.slot,
                .x = (u32)left, .y = (u32)top, .w = (u32)w, .h = (u32)h };
        }
    }
    int lock = pdos_wait_lock();
    cursor.want = v;
    cursor.dirty = true;
    pdos_wait_unlock(lock);
    return 0;
}

// An ARGB8888 premultiplied image with a tight pitch, or none (NULL or a zero
// size). Applied at the next vblank, never waits. Caller serializes.
int sc8280xp_dpu_cursor_image(const u32 *pixels, u32 width, u32 height)
{
    if (!translating || !cursor.cpu)
        return -ENODEV;
    if (width > CURSOR_DIM || height > CURSOR_DIM)
        return -EINVAL;
    if (!pixels || !width || !height) {
        cursor.image = 0;
        return cursor_update();
    }
    for (u32 row = 0; row < height; row++)
        memcpy(&cursor.pixels[row * CURSOR_DIM], pixels + row * width, width * 4);
    cursor.width = width;
    cursor.height = height;
    // a new generation, never 0, so no slot matches it until drawn
    if (++cursor.image == 0)
        cursor.image = 1;
    return cursor_update();
}

// The image's top left in panel coordinates, possibly off the panel.
int sc8280xp_dpu_cursor_move(s32 x, s32 y)
{
    if (!translating || !cursor.cpu)
        return -ENODEV;
    cursor.x = x;
    cursor.y = y;
    return cursor_update();
}

static void restore_bank(void)
{
    writel(saved_bank[0], smmu + CB);
    (void)readl(smmu + CB);
    writeq(saved_ttbr, smmu + CB + 0x20);
    for (unsigned i = 1; i < ARRAY_SIZE(bank_offsets); i++)
        writel(saved_bank[i], smmu + CB + bank_offsets[i]);
    __atomic_store_n(&translating, false, __ATOMIC_RELEASE);
}

int sc8280xp_dpu_stop(void)
{
    u64 seq, ns;
    if (translating) {
        // Unstage the cursor in the same transaction as the console: its slots
        // are unmapped when the bank returns to bypass.
        int lock = pdos_wait_lock();
        static const struct cursor_view hidden = { .shown = false };
        cursor.dirty = false;
        cursor.want = hidden;
        if (cursor.applied.shown)
            program_cursor(&hidden);
        if (cursor.restaged) {
            writel(cursor.fw_ctl0, mdss + CTL0);
            writel(cursor.fw_lm0, mdss + LM0);
            writel(cursor.fw_lm0_20, mdss + LM0 + 0x20);
            writel(cursor.fw_lm0_24, mdss + LM0 + 0x24);
            writel(cursor.fw_lm0_38, mdss + LM0 + 0x38);
            writel(cursor.fw_lm0_3c, mdss + LM0 + 0x3c);
            cursor.restaged = false;
        }
        pdos_wait_unlock(lock);
        int err = sc8280xp_dpu_flip(2, &seq, &ns);
        if (err)
            return err;
        restore_bank();
    }
    if (attached) {
        writel(saved_enable, mdss + ENABLE);
        (void)readl(mdss + ENABLE);
        if (pd_msm_display_irq_detach())
            return -EIO;
        attached = false;
    }
    if (underruns) {
        printf("pd msm: display underruns: %llu\n", (unsigned long long)underruns);
        underruns = 0;
    }
    if (tables)
        pd_msm_dma_free(tables, allocation, table_bytes);
    if (cursor.cpu)
        pd_msm_dma_free(cursor.cpu, cursor.allocation, CURSOR_BYTES);
    cursor.cpu = NULL;
    if (smmu)
        pdos_unmap_phys(smmu, 0x100000);
    if (mdss)
        pdos_unmap_phys(mdss, SC8280XP_MDSS_BYTES);
    tables = mdss = smmu = NULL;
    return 0;
}

// Read-only check before publishing the framebuffer provider. Recheck at takeover.
int sc8280xp_dpu_probe(const struct sc8280xp_scanout *config)
{
    if (mdss || !layout(config))
        return -ENODEV;
    mdss = pdos_map_phys(scanout.mdss, SC8280XP_MDSS_BYTES, 1);
    smmu = pdos_map_phys(scanout.smmu, 0x100000, 1);
    bool valid = mdss && smmu && inherited();
    sc8280xp_dpu_stop();
    return valid ? 0 : -ENODEV;
}

// What the cursor path finds at takeover, for comparison with Linux's state
// in sc8280xp-display.md 22.4 and 22.7.
static void log_cursor_state(void)
{
    static const u32 pipe[] = {0x44, 0x48, 0x4c, 0x13c, 0x194, 0x198, 0x19c, 0x1a0,
                               0x1a4, 0x1a8, 0x1bc, 0x1c0, 0x1f0, 0x1f4};
    printf("pd msm: dpu: cursor at takeover: ctl0 +0 %08x +4 %08x +70 %08x +74 %08x +fc %08x, "
           "clk +2bc %08x\n", readl(mdss + CTL0), readl(mdss + CTL0 + 4), readl(mdss + CTL0 + 0x70),
           readl(mdss + CTL0 + 0x74), readl(mdss + CTL0 + 0xfc), readl(mdss + CURSOR_CLK));
    for (u32 lm = LM0; lm <= LM1; lm += LM1 - LM0)
        printf("pd msm: dpu: cursor at takeover: lm%u +0 %08x +20 %08x +24 %08x +38 %08x +3c %08x\n",
               lm == LM0 ? 0 : 1, readl(mdss + lm), readl(mdss + lm + 0x20), readl(mdss + lm + 0x24),
               readl(mdss + lm + 0x38), readl(mdss + lm + 0x3c));
    char line[256];
    int n = 0;
    for (u32 base = 0; base < 0x100; base += 0x40) {
        n = 0;
        for (u32 o = base; o < base + 0x40; o += 4)
            n += snprintf(line + n, sizeof(line) - n, " %08x", readl(mdss + CTL0 + o));
        printf("pd msm: dpu: takeover ctl0 +%02x:%s\n", base, line);
    }
    for (u32 base = 0; base < 0xc0; base += 0x40) {
        n = 0;
        for (u32 o = base; o < base + 0x40; o += 4)
            n += snprintf(line + n, sizeof(line) - n, " %08x", readl(mdss + LM0 + o));
        printf("pd msm: dpu: takeover lm0 +%02x:%s\n", base, line);
    }
    n = 0;
    for (unsigned i = 0; i < ARRAY_SIZE(pipe) && n < (int)sizeof(line); i++)
        n += snprintf(line + n, sizeof(line) - n, " +%x %08x", pipe[i],
                      readl(mdss + CURSOR_PIPE + pipe[i]));
    printf("pd msm: dpu: cursor at takeover: sspp_10%s\n", line);
}

int sc8280xp_dpu_start(struct pd_msm_bo *const pair[2])
{
    if (translating)
        return -EBUSY;
    if (mdss && sc8280xp_dpu_stop()) // retry a previously failed IRQ detach
        return -EIO;
    int err = -ENODEV;
    mdss = pdos_map_phys(scanout.mdss, SC8280XP_MDSS_BYTES, 1);
    smmu = pdos_map_phys(scanout.smmu, 0x100000, 1);
    if (!mdss || !smmu || !inherited())
        goto fail;
    tables = pd_msm_dma_alloc(table_bytes, &table_phys, &allocation);
    if (!tables || table_phys + table_bytes > (1ull << 36)) {
        err = -ENOMEM;
        goto fail;
    }
    next_table = 1;
    const struct pd_msm_chunk console = { .phys = scanout.console_phys, .size = mapped_bytes };
    if (map_pixels(0, pair[0]->chunks, pair[0]->nchunks) ||
        map_pixels(1, pair[1]->chunks, pair[1]->nchunks) || map_pixels(2, &console, 1))
        goto fail;
    // The cursor is optional: without its slots the display still flips.
    memset(&cursor, 0, sizeof(cursor));
    cursor.fw_ctl0 = readl(mdss + CTL0);
    cursor.fw_lm0 = readl(mdss + LM0);
    cursor.fw_lm0_20 = readl(mdss + LM0 + 0x20);
    cursor.fw_lm0_24 = readl(mdss + LM0 + 0x24);
    cursor.fw_lm0_38 = readl(mdss + LM0 + 0x38);
    cursor.fw_lm0_3c = readl(mdss + LM0 + 0x3c);
    cursor.cpu = pd_msm_dma_alloc(CURSOR_BYTES, &cursor.phys, &cursor.allocation);
    if (cursor.cpu) {
        const struct pd_msm_chunk slots = { .phys = cursor.phys, .size = CURSOR_BYTES };
        if (map_pixels(3, &slots, 1)) {
            pd_msm_dma_free(cursor.cpu, cursor.allocation, CURSOR_BYTES);
            cursor.cpu = NULL;
        }
    }
    if (!cursor.cpu)
        printf("pd msm: dpu: no cursor slots, the cursor stays in software\n");
    log_cursor_state();
    wmb();
    for (unsigned i = 0; i < ARRAY_SIZE(bank_offsets); i++)
        saved_bank[i] = readl(smmu + CB + bank_offsets[i]);
    saved_ttbr = readq(smmu + CB + 0x20);
    saved_enable = readl(mdss + ENABLE);
    last_frame = readl(mdss + FRAME);
    if (pd_msm_display_irq_attach(scanout.irq))
        goto fail;
    attached = true;
    writel(4, smmu + CB + 0x610);
    writel(0, smmu + CB + 0x7f0);
    for (unsigned i = 0; readl(smmu + CB + 0x7f4) & 1; i++) {
        if (i == 10000) {
            err = -ETIMEDOUT;
            goto fail;
        }
        udelay(1);
    }
    writel(0x38011, smmu + CB + 0x10);
    writel(0x800020, smmu + CB + 0x30);
    writel(0x44, smmu + CB + 0x38);
    writeq(table_phys | (4ull << 48), smmu + CB + 0x20);
    if (readl(smmu + CB + 0x10) != 0x38071 || readl(smmu + CB + 0x30) != 0x800020 ||
        readl(smmu + CB + 0x38) != 0x44 ||
        readq(smmu + CB + 0x20) != (table_phys | (4ull << 48))) {
        restore_bank();
        goto fail;
    }
    writel(0x1127, smmu + CB);
    if (readl(smmu + CB) != 0x127 || readl(smmu + CB + 0x58) & 0xc00001fe) {
        restore_bank();
        goto fail;
    }
    // Only the identity-mapped console has been fetched so far. A failed
    // bring-up can still return to bypass without retiring a GEM buffer.
    int lock = pdos_wait_lock();
    pending = true;
    __atomic_add_fetch(&generation, 1, __ATOMIC_RELEASE);
    writel(VSYNC | UNDERRUN, mdss + ACK);
    writel(saved_enable | VSYNC | UNDERRUN, mdss + ENABLE);
    err = wait_pending(&lock);
    pending = false;
    pdos_wait_unlock(lock);
    if (err || (readl(smmu + CB + 0x58) & 0xc00001fe) || pd_msm_display_register_panic()) {
        restore_bank();
        if (!err)
            err = -EIO;
        goto fail;
    }
    __atomic_store_n(&translating, true, __ATOMIC_RELEASE);
    return 0;
fail:
    sc8280xp_dpu_stop();
    return err;
}
