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
static struct sc8280xp_scanout scanout;
static size_t mapped_bytes, table_bytes;
static unsigned next_table;
static u32 address[3];

static void *mdss, *smmu, *allocation;
static u64 *tables;
static u64 table_phys;
static u32 saved_enable, last_frame, generation;
static u64 sequence, timestamp, completed_seq, completed_ns, underruns;
static bool pending, attached, translating;
static const u32 bank_offsets[] = {0, 0x10, 0x30, 0x38};
static u32 saved_bank[4];
static u64 saved_ttbr;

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
    u64 cursor = 0x200000;
    for (unsigned i = 0; i < 2; i++) {
        if (cursor < end && cursor + mapped_bytes > config->console_phys)
            cursor = end;
        if (cursor + mapped_bytes > (1ull << 32))
            return false;
        address[i] = cursor;
        cursor += mapped_bytes;
    }
    // Upper bound includes shared intermediate tables at window boundaries.
    unsigned pages = 1;
    for (unsigned i = 0; i < 3; i++) {
        u64 last = address[i] + (u64)mapped_bytes - 1;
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
    for (unsigned off = 0; off < mapped_bytes; off += 4096) {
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

static void write_address(u32 addr)
{
    writel(addr, mdss + SOURCE);
    writel(REQUEST, mdss + FLUSH);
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
        if (pending && entered == __atomic_load_n(&generation, __ATOMIC_RELAXED) &&
            !(readl(mdss + FLUSH) & REQUEST)) {
            pending = false;
            completed_seq = sequence;
            completed_ns = timestamp;
            pdos_wakeup(&pending, 1);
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
    if (smmu)
        pdos_unmap_phys(smmu, 0x100000);
    if (mdss)
        pdos_unmap_phys(mdss, 0x40000);
    tables = mdss = smmu = NULL;
    return 0;
}

// Read-only check before publishing the framebuffer provider. Recheck at takeover.
int sc8280xp_dpu_probe(const struct sc8280xp_scanout *config)
{
    if (mdss || !layout(config))
        return -ENODEV;
    mdss = pdos_map_phys(scanout.mdss, 0x40000, 1);
    smmu = pdos_map_phys(scanout.smmu, 0x100000, 1);
    bool valid = mdss && smmu && inherited();
    sc8280xp_dpu_stop();
    return valid ? 0 : -ENODEV;
}

int sc8280xp_dpu_start(struct pd_msm_bo *const pair[2])
{
    if (translating)
        return -EBUSY;
    if (mdss && sc8280xp_dpu_stop()) // retry a previously failed IRQ detach
        return -EIO;
    int err = -ENODEV;
    mdss = pdos_map_phys(scanout.mdss, 0x40000, 1);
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
