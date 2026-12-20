// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#include "test.h"
#include "pd_msm.h"

static int pdos_wait_lock(void) { return 0; }
static void pdos_wait_unlock(int state) {}
static void pdos_wakeup(const void *event, int all) {}
static int pdos_wait_sleep(const void *event, s64 us, int intr, int *state)
{
    udelay(us);
    return 0;
}

// Fake DMA normally uses host pointers as physical addresses. Give table
// walks an address within the 36-bit output range implemented by this bank.
static void *display_dma_alloc(size_t size, u64 *phys, void **alloc)
{
    void *cpu = pd_msm_dma_alloc(size, phys, alloc);
    *phys = 0x108000000;
    return cpu;
}
#define pd_msm_dma_alloc display_dma_alloc
#include "../sc8280xp_dpu.c"

int pd_msm_display_irq_attach(uint32_t intid) { return intid == 115 ? 0 : -1; }
int pd_msm_display_irq_detach(void) { return 0; }
int pd_msm_display_register_panic(void) { return 0; }

static const struct sc8280xp_scanout panel_config = {
    .mdss = 0xae00000, .smmu = 0x15000000, .irq = 115, .console_phys = 0xc6200000,
    .width = 1920, .height = 1200, .pitch = 7680, .lines_per_frame = 1232, .line_period_ns = 13530,
};

TEST(vblank_timestamp_uses_mode_timing)
{
    struct sc8280xp_scanout mode = {0};
    CHECK_EQ(vblank_timestamp(50000, 3, &mode), 50000);
    mode.lines_per_frame = 4;
    mode.line_period_ns = 10000;
    CHECK_EQ(vblank_timestamp(50000, 0, &mode), 50000);
    CHECK_EQ(vblank_timestamp(50000, 1, &mode), 50000);
    CHECK_EQ(vblank_timestamp(50000, 4, &mode), 20000);
    CHECK_EQ(vblank_timestamp(50000, 5, &mode), 50000);
    CHECK_EQ(vblank_timestamp(100, 2, &mode), 100);
}

TEST(reject_invalid_modes)
{
    struct sc8280xp_scanout invalid = panel_config;
    invalid.pitch = 64;
    CHECK(!layout(&invalid));
    invalid = panel_config;
    invalid.console_phys = 0xfffff000;
    CHECK(!layout(&invalid));
    invalid.console_phys = 0x200000;
    CHECK(layout(&invalid));
    CHECK(address[0] >= invalid.console_phys + mapped_bytes);
}

TEST(page_tables_cover_only_pixels)
{
    struct sc8280xp_scanout other = panel_config;
    other.console_phys = 0x3ffff000;
    other.width = 1366;
    other.height = 769;
    other.pitch = 5504;
    CHECK(layout(&other));
    tables = calloc(1, table_bytes);
    table_phys = 0x108000000;
    next_table = 1;
    for (unsigned slot = 0; slot < 3; slot++) {
        u64 phys = slot == 2 ? other.console_phys : 0x100000000ull + slot * 0x1000000;
        struct pd_msm_chunk chunks[] = {
            { .phys = phys + 0x2000000, .size = 0xc000 },
            { .phys = phys, .size = mapped_bytes - 0xc000 },
        };
        CHECK_EQ(map_pixels(slot, chunks, 2), 0);
        for (u32 off = 0; off < mapped_bytes; off += 4096) {
            u32 va = address[slot] + off;
            unsigned l2 = ((tables[va >> 30] & ~4095ull) - table_phys) / 8;
            u64 desc = tables[l2 + ((va >> 21) & 511)];
            unsigned l3 = ((desc & ~4095ull) - table_phys) / 8;
            u64 expected = off < 0xc000 ? chunks[0].phys + off : phys + off - 0xc000;
            CHECK_EQ(tables[l3 + ((va >> 12) & 511)], expected | 0xe43);
            if (off + 4096 == mapped_bytes)
                CHECK_EQ(tables[l3 + ((va >> 12) & 511) + 1], 0);
        }
    }
    free(tables);
    tables = NULL;
}

TEST(retire_only_after_matching_callback)
{
    struct fake_win *dpu = fake_win_new("mdss", SC8280XP_MDSS_BYTES);
    mdss = dpu->mem;
    smmu = fake_win_new("sys-smmu", 0x100000)->mem;
    CHECK(layout(&panel_config));
    translating = true;
    sequence = last_frame = underruns = 0;
    u64 seq = 0, ns = 0;
    CHECK_EQ(sc8280xp_dpu_flip(1, &seq, &ns), -ETIMEDOUT);
    CHECK(pending);
    CHECK_EQ(readl(mdss + SOURCE), address[1]);
    CHECK_EQ(sc8280xp_dpu_flip(0, &seq, &ns), -ETIMEDOUT);
    CHECK_EQ(readl(mdss + SOURCE), address[1]);
    fake_reg_set(dpu, 0x10, 1);
    fake_reg_set(dpu, STATUS, VSYNC | UNDERRUN);
    fake_reg_set(dpu, FRAME, 3);
    fake_reg_set(dpu, LINE, 5);
    sc8280xp_dpu_interrupt(); // flush still pending
    CHECK(pending);
    fake_reg_set(dpu, FLUSH, 1u << 29);
    handle_interrupt(generation - 1); // callback entered during submission
    CHECK(pending);
    fake_reg_set(dpu, FRAME, 5); // coalesced IRQ
    sc8280xp_dpu_interrupt();
    CHECK(!pending);
    CHECK_EQ(completed_seq, 5);
    CHECK_EQ(completed_ns, ktime_get_ns() - 4 * 13530);
    CHECK_EQ(readl(mdss + ACK), VSYNC | UNDERRUN);
    CHECK_EQ(underruns, 3);
}

static struct fake_win *panel;

static void vblank(void)
{
    fake_reg_set(panel, 0x10, 1);
    fake_reg_set(panel, STATUS, VSYNC);
    fake_reg_set(panel, FRAME, fake_reg(panel, FRAME) + 1);
    fake_reg_set(panel, LINE, 1);
    fake_reg_set(panel, FLUSH, 1u << 29);
    sc8280xp_dpu_interrupt();
}

static void context_write(struct fake_win *win, u32 reg, u32 value)
{
    if (reg == CB)
        fake_reg_set(win, reg, value & ~(1u << 12));
    if (reg == CB + 0x10)
        fake_reg_set(win, reg, value | 0x60);
}

// The inherited state of sections 12 and 13, and a flip pair.
static struct fake_win *handoff_setup(struct pd_msm_bo *pair[2])
{
    // A test may have set the driver's state by hand; fake_reset freed its windows.
    mdss = smmu = NULL;
    tables = NULL;
    translating = attached = pending = false;
    memset(&cursor, 0, sizeof(cursor));
    CHECK(layout(&panel_config));
    panel = fake_win_new("mdss", SC8280XP_MDSS_BYTES);
    struct fake_win *system = fake_win_new("system smmu", 0x100000);
    fake_phys_region(0xae00000, panel->mem, panel->size);
    fake_phys_region(0x15000000, system->mem, system->size);
    system->on_write = context_write;
    fake_reg_set(panel, 0x5000, 0x04b00780);
    fake_reg_set(panel, 0x500c, 0x04b00780);
    fake_reg_set(panel, SOURCE, panel_config.console_phys);
    fake_reg_set(panel, 0x5024, 7680);
    fake_reg_set(panel, 0x5030, 0x237ff);
    fake_reg_set(panel, 0x5034, 0x03020001);
    fake_reg_set(panel, 0x5038, 0x80000000);
    fake_reg_set(system, 0x20, 0x4c017ea2);
    fake_reg_set(system, 0x24, 0x6000006e);
    fake_reg_set(system, 0x810, 0x84021000);
    fake_reg_set(system, 0xc10, 4);
    fake_reg_set(system, 0x1010, 0x1f000);
    fake_reg_set(system, 0x1810, 1);
    fake_reg_set(system, CB, 0xe0);
    fake_reg_set(system, CB + 0x10, 0x60);
    static struct pd_msm_chunk chunks[2];
    chunks[0] = (struct pd_msm_chunk){ .phys = 0x110000000, .size = mapped_bytes };
    chunks[1] = (struct pd_msm_chunk){ .phys = 0x120000000, .size = mapped_bytes };
    struct pd_msm_chunk unused[2] = {
        { .phys = 0x110000000, .size = mapped_bytes },
        { .phys = 0x120000000, .size = mapped_bytes },
    };
    (void)unused;
    static struct pd_msm_bo first, second;
    first = (struct pd_msm_bo){.chunks = chunks, .nchunks = 1};
    second = (struct pd_msm_bo){.chunks = chunks + 1, .nchunks = 1};
    pair[0] = &first;
    pair[1] = &second;
    return system;
}

TEST(handoff_and_restore)
{
    struct pd_msm_bo *pair[2];
    struct fake_win *system = handoff_setup(pair);

    // A competing route in the final group disqualifies the context.
    fake_reg_set(system, 0x800 + 161 * 4, 1u << 31);
    fake_reg_set(system, 0xc00 + 161 * 4, 4);
    CHECK_EQ(sc8280xp_dpu_probe(&panel_config), -ENODEV);
    CHECK_EQ(sc8280xp_dpu_start(pair), -ENODEV);
    CHECK_EQ(fake_reg(system, CB), 0xe0);
    fake_reg_set(system, 0x800 + 161 * 4, 0);
    CHECK_EQ(sc8280xp_dpu_probe(&panel_config), 0);
    CHECK_EQ(sc8280xp_dpu_start(pair), -ETIMEDOUT);
    CHECK_EQ(fake_reg(system, CB), 0xe0);
    CHECK_EQ(fake_reg(panel, ENABLE), 0);
    CHECK_EQ(fake_live.dma, 0);

    fake_tick = vblank;
    CHECK_EQ(sc8280xp_dpu_start(pair), 0);
    u64 seq, ns;
    CHECK_EQ(sc8280xp_dpu_flip(0, &seq, &ns), 0);
    CHECK_EQ(fake_reg(panel, SOURCE), address[0]);
    CHECK_EQ(sc8280xp_dpu_stop(), 0);
    CHECK_EQ(fake_reg(panel, SOURCE), panel_config.console_phys);
    CHECK_EQ(fake_reg(system, CB), 0xe0);
    CHECK_EQ(fake_reg(system, CB + 0x10), 0x60);
    CHECK_EQ(fake_reg(system, CB + 0x20), 0);
    CHECK_EQ(fake_reg(panel, ENABLE), 0);
    CHECK_EQ(fake_live.dma, 0);
}

// sc8280xp-display.md 22.8: the cursor reaches the hardware only at a vblank,
// with section 22's registers, clipped to the panel, and leaves with the console.
TEST(cursor_shows_clips_and_hides)
{
    struct pd_msm_bo *pair[2];
    (void)handoff_setup(pair);
    // the firmware's single-mixer staging (22.9)
    fake_reg_set(panel, CTL0, 0x01000005);
    fake_reg_set(panel, LM0 + 0x20, 0x400);
    fake_reg_set(panel, LM0 + 0x24, 0x00ff0000);
    fake_reg_set(panel, LM0 + 0x38, 0x400);
    fake_reg_set(panel, LM0 + 0x3c, 0x00ff0000);
    fake_tick = vblank;
    CHECK_EQ(sc8280xp_dpu_cursor_move(0, 0), -ENODEV);
    CHECK_EQ(sc8280xp_dpu_start(pair), 0);
    CHECK(cursor.cpu != NULL);
    u32 image[32 * 32];
    for (u32 i = 0; i < 32 * 32; i++)
        image[i] = 0xff000000 | i;
    CHECK_EQ(sc8280xp_dpu_cursor_image(image, 32, 32), 0);
    CHECK_EQ(sc8280xp_dpu_cursor_move(100, 200), 0);
    CHECK_EQ(fake_reg(panel, CURSOR_PIPE + 0x14), 0);
    vblank();
    u32 base = fake_reg(panel, CURSOR_PIPE + 0x14);
    CHECK(base >= address[3] && base < address[3] + CURSOR_BYTES &&
          (base - address[3]) % CURSOR_SLOT_BYTES == 0);
    CHECK_EQ(fake_reg(panel, CURSOR_PIPE + 0x24), CURSOR_PITCH);
    CHECK_EQ(fake_reg(panel, CURSOR_PIPE + 0x00), 32 << 16 | 32);
    CHECK_EQ(fake_reg(panel, CURSOR_PIPE + 0x0c), 32 << 16 | 32);
    CHECK_EQ(fake_reg(panel, CURSOR_PIPE + 0x10), 200 << 16 | 100);
    CHECK_EQ(fake_reg(panel, CURSOR_PIPE + 0x30), 0x237ff);
    // LM0 moves to Linux's staging, primary 2 and cursor 3; LM1 is left alone
    CHECK_EQ(fake_reg(panel, CTL0), 0x01000002);
    CHECK_EQ(fake_reg(panel, LM0), 0x6);
    CHECK_EQ(fake_reg(panel, LM0 + 0x20), 0x100);
    CHECK_EQ(fake_reg(panel, LM0 + 0x38), 0x600);
    CHECK_EQ(fake_reg(panel, CTL0 + 0x70), 3);
    CHECK_EQ(fake_reg(panel, CTL0 + 0x74), 0);
    CHECK_EQ(fake_reg(panel, LM1), 0);
    CHECK_EQ(fake_reg(panel, LM1 + 0x38), 0);
    CHECK_EQ(fake_reg(panel, CTL0 + 0xfc) & 4, 4);
    CHECK_EQ(fake_reg(panel, FLUSH), REQUEST | CURSOR_FLUSH);
    unsigned slot = (base - address[3]) / CURSOR_SLOT_BYTES;
    CHECK_EQ(cursor.cpu[slot * CURSOR_DIM * CURSOR_DIM + 1 * CURSOR_DIM + 2], image[1 * 32 + 2]);
    // a flip while the cursor is staged flushes both pipes
    u64 seq, ns;
    CHECK_EQ(sc8280xp_dpu_flip(0, &seq, &ns), 0);
    CHECK_EQ(flush_bits(), REQUEST | CURSOR_FLUSH);
    // left and top: a shifted copy in a free slot, at the panel's corner
    CHECK_EQ(sc8280xp_dpu_cursor_move(-5, -3), 0);
    vblank();
    u32 shifted = fake_reg(panel, CURSOR_PIPE + 0x14);
    CHECK(shifted != base);
    CHECK_EQ(fake_reg(panel, CURSOR_PIPE + 0x10), 0);
    CHECK_EQ(fake_reg(panel, CURSOR_PIPE + 0x08), 0);
    CHECK_EQ(fake_reg(panel, CURSOR_PIPE + 0x00), 29 << 16 | 27);
    slot = (shifted - address[3]) / CURSOR_SLOT_BYTES;
    CHECK_EQ(cursor.cpu[slot * CURSOR_DIM * CURSOR_DIM], image[3 * 32 + 5]);
    // right and bottom: a smaller size from the unshifted slot, which is reused
    CHECK_EQ(sc8280xp_dpu_cursor_move(1910, 1190), 0);
    vblank();
    CHECK_EQ(fake_reg(panel, CURSOR_PIPE + 0x14), base);
    CHECK_EQ(fake_reg(panel, CURSOR_PIPE + 0x00), 10 << 16 | 10);
    CHECK_EQ(fake_reg(panel, CURSOR_PIPE + 0x10), 1190 << 16 | 1910);
    // only the last of several moves in a frame reaches the hardware
    CHECK_EQ(sc8280xp_dpu_cursor_move(10, 10), 0);
    CHECK_EQ(sc8280xp_dpu_cursor_move(20, 30), 0);
    vblank();
    CHECK_EQ(fake_reg(panel, CURSOR_PIPE + 0x10), 30 << 16 | 20);
    // entirely off the panel: unstaged, and flushes drop the cursor's bit
    CHECK_EQ(sc8280xp_dpu_cursor_move(1920, 0), 0);
    vblank();
    CHECK_EQ(fake_reg(panel, LM0), 0x2);
    CHECK_EQ(fake_reg(panel, CTL0), 0x01000002);
    CHECK_EQ(fake_reg(panel, CTL0 + 0x70), 0);
    CHECK_EQ(fake_reg(panel, CTL0 + 0xfc) & 4, 0);
    CHECK_EQ(fake_reg(panel, FLUSH), REQUEST);
    CHECK_EQ(flush_bits(), REQUEST);
    // back on, then removed by an empty image
    CHECK_EQ(sc8280xp_dpu_cursor_move(50, 50), 0);
    vblank();
    CHECK_EQ(fake_reg(panel, CTL0 + 0x70), 3);
    CHECK_EQ(sc8280xp_dpu_cursor_image(NULL, 0, 0), 0);
    vblank();
    CHECK_EQ(fake_reg(panel, CTL0 + 0x70), 0);
    CHECK_EQ(sc8280xp_dpu_cursor_image(image, CURSOR_DIM + 1, 1), -EINVAL);
    // stop unstages a shown cursor in the console's transaction and frees its slots
    CHECK_EQ(sc8280xp_dpu_cursor_image(image, 32, 32), 0);
    vblank();
    CHECK_EQ(fake_reg(panel, CTL0 + 0x70), 3);
    CHECK_EQ(sc8280xp_dpu_stop(), 0);
    CHECK_EQ(fake_reg(panel, CTL0 + 0x70), 0);
    // the firmware's staging is back for the console
    CHECK_EQ(fake_reg(panel, CTL0), 0x01000005);
    CHECK_EQ(fake_reg(panel, LM0), 0);
    CHECK_EQ(fake_reg(panel, LM0 + 0x20), 0x400);
    CHECK_EQ(fake_reg(panel, LM0 + 0x38), 0x400);
    CHECK_EQ(fake_reg(panel, SOURCE), panel_config.console_phys);
    CHECK_EQ(fake_live.dma, 0);
    CHECK_EQ(sc8280xp_dpu_cursor_move(0, 0), -ENODEV);
}

TEST_MAIN("display", T(vblank_timestamp_uses_mode_timing), T(reject_invalid_modes), T(page_tables_cover_only_pixels), T(handoff_and_restore),
    T(retire_only_after_matching_callback), T(cursor_shows_clips_and_hides))
