// pd_msm_disp7180.c - sc7180: lights the internal dsi panel (boe,tv110c9m-ll3), under pddisp7180=1
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
//
// The firmware stops the display before the kernel but leaves the power domain, the display clocks
// and the dsi pll and phy running at the panel's own rate. So this only powers the panel, sends its
// start-up commands, points one dma pipe at a buffer, starts the timing engine and gives the kernel
// text console the picture. With pdmsmfb=1 it is also the display a compositor flips on: the panel
// is mounted on its side, so a flip turns the upright frame into one of two scanouts of its own,
// and the console's picture stays as it was for the way back. Register values and their order are
// those recorded while the panel was brought up on the same board.

#include <linux/kernel.h>
#include <linux/io.h>
#include <linux/delay.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/workqueue.h>
#include <linux/completion.h>
#include <linux/ktime.h>

#include "pd_msm.h"
#include "pd_msm_panel7180.h"
#include "pd_msm_turn.h"

extern int pdos_bootarg_int(const char *name, int def);
// pd_msm_bootfb.cpp
extern void pd_msm_sideways_console(void *base, uint32_t width, uint32_t height, uint32_t pitch);
extern void pd_msm_panel_ready(void);

#define WIDTH           1200
#define HEIGHT          2000
#define PITCH           (WIDTH * 4)

// The display takes 32-bit addresses, and the loader gives the kernel only the board's memory above
// 4 GB, so no allocation can serve it. This memory below is in no reservation and nothing uses it
// after the loader: the console's picture, the page panel commands are read from, and the two
// scanouts flips alternate between
#define PICTURE_PHYS    0xc0000000ull
#define COMMAND_PHYS    0xc1000000ull
#define FLIP_PHYS       0xc2000000ull
#define FLIP_STRIDE     0x01000000ull

// the upright frame a compositor draws, 64 byte rows as the gpu wants them
#define FRAME_WIDTH     HEIGHT
#define FRAME_HEIGHT    WIDTH
#define FRAME_PITCH     (FRAME_WIDTH * 4)
#define TURN_ROTATION   T_ROTATE_270
#define BAND            16              // rows turned at once: 16 pixels fill a 64 byte write

#define DISPCC_PHYS     0x0af00000ull
#define DISPCC_GDSC     0x3000          // bit 31: powered
#define MDP_PHYS        0x0ae01000ull
#define MDP_SIZE        0x74000
#define DSI_PHYS        0x0ae94000ull
#define SMMU_PHYS       0x15000000ull
#define TLMM_PHYS       0x03500000ull

// tlmm offsets: configuration at +0, output at +4
#define PIN_PP3300      0x055000        // gpio 85
#define PIN_PP1800      0x456000        // 86
#define PIN_ENABLE      0x457000        // 87
#define PIN_AVDD        0x458000        // 88
#define PIN_AVEE        0x415000        // 21
#define PIN_BACKLIGHT   0x80c000        // 12
// the embedded controller's spi bus
#define PIN_EC_MISO     0x43b000        // 59
#define PIN_EC_MOSI     0x43c000        // 60
#define PIN_EC_CLOCK    0x43d000        // 61
#define PIN_EC_SELECT   0x43e000        // 62
#define PIN_OUTPUT      0x200           // plain gpio, output, lowest drive, no pull

// embedded controller commands: a pwm's duty out of 65535
#define EC_PWM_SET      0x25
#define EC_PWM_GET      0x26
#define EC_PWM_TYPE     0
#define EC_PWM_INDEX    0
#define BRIGHTNESS      0x8000

// dsi host
#define DSI_CTRL        0x004
#define DSI_CTRL_ON     0x1f3
#define DSI_CTRL_CMD    0x004           // command engine
#define DSI_DMA_ADDR    0x048
#define DSI_DMA_LEN     0x04c
#define DSI_DMA_GO      0x090
#define DSI_INTR        0x110
#define DSI_INTR_BASE   0x02000000
#define DSI_CMD_DONE    1u

// display controller blocks
#define CTL             0x01000
#define CTL_FLUSH       0x018
#define FLUSH_PIPE      0x800
#define PIPE            0x24000
#define PIPE_ADDRESS    0x014
#define MIXER           0x44000
#define INTF            0x6a800
#define INTF_FRAME      0x0ac
#define INTF_LINE       0x0b0

static char *mdp, *dsi, *tlmm;
static u8 *sCmd;
static struct work_struct sLight;
static struct delayed_work sReport;
static char sResult[96] = "not started";
static struct completion sLit;          // light() has ended, well or not
static bool sRunning;                   // and the panel shows a picture
static u32 *sPixels;                    // the console's picture
static u32 *sFlip[2];                   // the flip scanouts
static struct pd_msm_bo *sFrame[2];     // the compositor's upright frames
static unsigned sNext;                  // the flip scanout not on screen
static struct pd_msm_bo *sTarget[2];    // the flip scanouts, for the gpu
static struct pd_msm_bo *sCommands;     // what turns each frame into each scanout, 1 KB apart
static u32 sLength;
static u64 sFlips, sTurnNs;
static unsigned sTurnedByCpu;

static void
pin(u32 which, int high)
{
    u32 was = readl(tlmm + which);
    writel(high ? 2 : 0, tlmm + which + 4);
    if (was != PIN_OUTPUT) {
        printf("pd disp7180: pin %06x configuration was %08x\n", which, was);
        writel(PIN_OUTPUT, tlmm + which);
    }
}

// dma to memory goes through the application smmu. The stream must reach physical addresses:
// a matching entry is switched to bypass, and one is added only if unmatched streams fault
static int
smmu_open(void)
{
    struct device_node *mdss = of_find_compatible_node(NULL, NULL, "qcom,sc7180-mdss");
    struct of_phandle_args args;
    if (mdss == NULL || of_parse_phandle_with_args(mdss, "iommus", "#iommu-cells", 0, &args) != 0 ||
        args.args_count < 1)
        return -1;
    u32 sid = args.args[0], mask = args.args_count > 1 ? args.args[1] : 0;
    char *smmu = (char *)ioremap(SMMU_PHYS, 0x2000);
    if (smmu == NULL)
        return -1;
    u32 cr0 = readl(smmu), count = readl(smmu + 0x20) & 0xff;
    int match = -1, spare = -1;
    for (u32 i = 0; i < count; i++) {
        u32 smr = readl(smmu + 0x800 + 4 * i);
        if (!(smr & (1u << 31)))
            spare = i;
        else if (((smr ^ sid) & 0x7fff & ~(smr >> 16)) == 0)
            match = i;
    }
    printf("pd disp7180: smmu cr0 %08x, stream %x mask %x, entry %d of %u, s2cr %08x\n", cr0, sid, mask,
        match, count, match >= 0 ? readl(smmu + 0xc00 + 4 * match) : 0);
    int err = 0;
    if (cr0 & 1)
        ;                               // translation off altogether
    else if (match >= 0) {
        if (((readl(smmu + 0xc00 + 4 * match) >> 16) & 3) != 1)
            writel(1u << 16, smmu + 0xc00 + 4 * match);
    } else if (cr0 & (1u << 10)) {
        if (spare < 0)
            err = -1;
        else {
            writel(1u << 16, smmu + 0xc00 + 4 * spare);
            writel((1u << 31) | (mask << 16) | sid, smmu + 0x800 + 4 * spare);
        }
    }
    iounmap(smmu);
    return err;
}

static int
dcs(const u8 *data, u32 len)
{
    u8 packet[64] __aligned(4);
    u32 total = 4;
    if (len > sizeof(packet) - 4)
        return -1;
    if (len <= 2) {
        packet[0] = data[0];
        packet[1] = len == 2 ? data[1] : 0;
        packet[2] = len == 2 ? 0x15 : 0x05;
        packet[3] = 0x80;
    } else {
        packet[0] = len;
        packet[1] = 0;
        packet[2] = 0x39;
        packet[3] = 0xc0;
        total = (4 + len + 3) & ~3u;
        for (u32 i = 0; i < total - 4; i++)
            packet[4 + i] = i < len ? data[i] : 0xff;
    }
    for (u32 i = 0; i < total; i += 4)
        writel(*(u32 *)(packet + i), sCmd + i);
    wmb();
    writel(DSI_CTRL_ON | DSI_CTRL_CMD, dsi + DSI_CTRL);
    writel(DSI_INTR_BASE | DSI_CMD_DONE, dsi + DSI_INTR);
    writel((u32)COMMAND_PHYS, dsi + DSI_DMA_ADDR);
    writel(total, dsi + DSI_DMA_LEN);
    writel(1, dsi + DSI_DMA_GO);
    int left = 2000;
    while (!(readl(dsi + DSI_INTR) & DSI_CMD_DONE) && --left)
        udelay(10);
    u32 status = readl(dsi + 0x8);
    writel(DSI_INTR_BASE | DSI_CMD_DONE, dsi + DSI_INTR);
    writel(DSI_CTRL_ON, dsi + DSI_CTRL);
    if (left == 0) {
        snprintf(sResult, sizeof(sResult), "command %02x never finished, dsi status %08x", data[0], status);
        return -1;
    }
    return 0;
}

// The backlight's brightness is a pwm of the embedded controller. Its host command protocol, version 3:
// an 8 byte header and the arguments, all bytes summing to zero, answered after a 0xec byte. The bus is
// driven by hand here, since nothing else in the kernel uses it, and its pins are given back after
static u8
ec_byte(u8 out)
{
    u8 in = 0;
    for (int bit = 7; bit >= 0; bit--) {
        writel((out >> bit) & 1 ? 2 : 0, tlmm + PIN_EC_MOSI + 4);
        udelay(1);
        writel(2, tlmm + PIN_EC_CLOCK + 4);
        in = (in << 1) | (readl(tlmm + PIN_EC_MISO + 4) & 1);
        udelay(1);
        writel(0, tlmm + PIN_EC_CLOCK + 4);
    }
    return in;
}

// returns the controller's result, 0 for success, or -1 without an answer
static int
ec_command(u16 command, const u8 *args, unsigned len, u8 *answer, unsigned want)
{
    static const u32 pins[] = {PIN_EC_MISO, PIN_EC_MOSI, PIN_EC_CLOCK, PIN_EC_SELECT};
    u32 was[nitems(pins)];
    u8 request[16] = {3, 0, command & 0xff, command >> 8, 0, 0, len, 0}, header[8], sum = 0;
    int result = -1;

    if (len > sizeof(request) - 8)
        return -1;
    memcpy(request + 8, args, len);
    for (unsigned i = 0; i < 8 + len; i++)
        sum += request[i];
    request[1] = -sum;

    writel(2, tlmm + PIN_EC_SELECT + 4);
    writel(0, tlmm + PIN_EC_CLOCK + 4);
    for (unsigned i = 0; i < nitems(pins); i++) {
        was[i] = readl(tlmm + pins[i]);
        // plain gpio, keeping the pull and drive strength
        writel((was[i] & ~0x23cu) | (i == 0 ? 0 : PIN_OUTPUT), tlmm + pins[i]);
    }
    udelay(200);
    writel(0, tlmm + PIN_EC_SELECT + 4);
    udelay(100);
    for (unsigned i = 0; i < 8 + len; i++)
        ec_byte(request[i]);
    u8 last = 0;
    for (int tries = 0; tries < 4000; tries++)
        if ((last = ec_byte(0)) == 0xec)
            break;
    if (last == 0xec) {
        for (unsigned i = 0; i < sizeof(header); i++)
            header[i] = ec_byte(0);
        for (unsigned i = 0; i < (unsigned)(header[4] | header[5] << 8) && i < 64; i++) {
            u8 b = ec_byte(0);
            if (i < want)
                answer[i] = b;
        }
        result = header[2] | header[3] << 8;
    }
    udelay(100);
    writel(2, tlmm + PIN_EC_SELECT + 4);
    udelay(200);
    for (unsigned i = 0; i < nitems(pins); i++)
        writel(was[i], tlmm + pins[i]);
    printf("pd disp7180: ec command %02x: result %d, last byte %02x\n", command, result, last);
    return result;
}

static void
backlight(void)
{
    u8 which[2] = {EC_PWM_TYPE, EC_PWM_INDEX}, duty[2] = {0};
    int got = ec_command(EC_PWM_GET, which, sizeof(which), duty, sizeof(duty));
    u32 before = duty[0] | duty[1] << 8;
    u8 set[4] = {BRIGHTNESS & 0xff, BRIGHTNESS >> 8, EC_PWM_TYPE, EC_PWM_INDEX};
    int put = ec_command(EC_PWM_SET, set, sizeof(set), NULL, 0);
    duty[0] = duty[1] = 0;
    ec_command(EC_PWM_GET, which, sizeof(which), duty, sizeof(duty));
    pin(PIN_BACKLIGHT, 1);
    snprintf(sResult, sizeof(sResult), "started, backlight %u to %u (%d, %d)", before,
        duty[0] | duty[1] << 8, got, put);
}

static void
host_setup(void)
{
    static const u32 timing[][2] = {
        {0x024, 0x04d40024}, {0x028, 0x08660096}, {0x02c, 0x087f04fb}, {0x030, 0x00080000},
        {0x034, 0}, {0x038, 0x00020000}, {0x11c, 0x0000023f}, {0x118, 1},
    }, link[][2] = {
        {0x118, 0}, {0x010, 0x10009230}, {0x020, 0}, {0x03c, 0x14000000}, {0x084, 0x80001004},
        {0x0c4, 0x00000e37}, {0x0cc, 1}, {0x10c, 0x13ff3fe0}, {0x110, 0x02000000}, {0x11c, 0x0000023f},
        {0x0b0, 0}, {0x004, 0x1f1}, {0x004, DSI_CTRL_ON},
    };
    for (unsigned i = 0; i < nitems(timing); i++)
        writel(timing[i][1], dsi + timing[i][0]);
    msleep(20);
    for (unsigned i = 0; i < nitems(link); i++)
        writel(link[i][1], dsi + link[i][0]);
}

static void
panel_power(void)
{
    pin(PIN_ENABLE, 0);
    pin(PIN_PP3300, 1);
    pin(PIN_PP1800, 1);
    msleep(6);
    pin(PIN_AVDD, 1);
    pin(PIN_AVEE, 1);
    msleep(12);
    pin(PIN_ENABLE, 1);
    msleep(2);
    pin(PIN_ENABLE, 0);
    msleep(2);
    pin(PIN_ENABLE, 1);
    msleep(8);
}

static int
panel_start(void)
{
    unsigned count = 0;
    for (u32 at = 0; at < sizeof(sPanelInit); at += 1 + sPanelInit[at], count++)
        if (dcs(&sPanelInit[at + 1], sPanelInit[at]) != 0)
            return -1;
    printf("pd disp7180: %u panel commands sent\n", count);
    msleep(110);
    if (dcs((const u8 *)"\x11", 1) != 0)        // exit sleep
        return -1;
    msleep(210);
    if (dcs((const u8 *)"\x29", 1) != 0)        // display on
        return -1;
    msleep(105);
    return 0;
}

static void
scanout_start(u32 address)
{
    const u32 size = (HEIGHT << 16) | WIDTH;
    const u32 setup[][2] = {
        // no stage on the control path yet
        {CTL + 0x00, 0}, {CTL + 0x40, 0}, {CTL + 0x70, 0}, {CTL + 0xa0, 0}, {CTL + 0x04, 0},
        {CTL + 0x44, 0}, {CTL + 0x74, 0}, {CTL + 0xa4, 0}, {CTL + 0xfc, 0},
        {MIXER + 0x24, 0x00ff0000}, {MIXER + 0x20, 0x100}, {MIXER + 0x04, size}, {MIXER + 0x00, 2},
        {CTL + 0x00, 0x01080000},
        {PIPE + 0x14, address}, {PIPE + 0x18, 0}, {PIPE + 0x1c, 0}, {PIPE + 0x20, 0},
        {PIPE + 0x24, PITCH}, {PIPE + 0x28, 0}, {PIPE + 0x00, size}, {PIPE + 0x08, 0},
        {PIPE + 0x0c, size}, {PIPE + 0x10, 0},
        {PIPE + 0x100, 0}, {PIPE + 0x104, 0}, {PIPE + 0x108, size}, {PIPE + 0x110, 0},
        {PIPE + 0x114, 0}, {PIPE + 0x118, size}, {PIPE + 0x120, 0}, {PIPE + 0x124, 0},
        {PIPE + 0x128, size}, {PIPE + 0x30, 0x000236ff}, {PIPE + 0x34, 0x03020001},
        {PIPE + 0x38, 0x80000000}, {PIPE + 0x138, 0x80000000}, {PIPE + 0x134, 9},
        {PIPE + 0x60, 0xff}, {PIPE + 0x64, 0xfff0}, {PIPE + 0x74, 0x22335777},
        {PIPE + 0x78, 0x00112222}, {PIPE + 0x6c, 1},
        // timing engine
        {INTF + 0x08, 0x04fc0008}, {INTF + 0x0c, 0x002a5e00}, {INTF + 0x14, 0x000009f8},
        {INTF + 0x3c, 0x04d30024}, {INTF + 0x1c, 0x0002eba8}, {INTF + 0x24, 0x0029dc67},
        {INTF + 0x40, 0}, {INTF + 0x2c, 0}, {INTF + 0x34, 0}, {INTF + 0x44, 0}, {INTF + 0x48, 0xff},
        {INTF + 0x4c, 0}, {INTF + 0x50, 0}, {INTF + 0xa8, 3}, {INTF + 0x04, 0x00800000},
        {INTF + 0x90, 0x213f}, {INTF + 0x60, 0x10}, {INTF + 0x64, 0x04d30024}, {INTF + 0x68, 0},
        {CTL + 0x14, 0}, {CTL + 0xf4, 2}, {CTL + 0xec, 0}, {CTL + 0xf0, 0}, {CTL + 0xe8, 0},
        {CTL + 0xe4, 0}, {INTF + 0x25c, 0x000f0000}, {INTF + 0x04, 0x00800000}, {0x730e0, 0},
        // take it all, then run
        {CTL + 0x110, 2}, {CTL + 0x18, 0x80020840}, {INTF + 0x00, 1},
    };
    for (unsigned i = 0; i < nitems(setup); i++)
        writel(setup[i][1], mdp + setup[i][0]);
    readl(mdp + INTF);
}

static void
light_panel(void)
{
    char *cc = (char *)ioremap(DISPCC_PHYS, 0x4000);
    if (cc == NULL)
        return;
    // power, then the controller, bus, dsi byte, interface, pixel and escape clocks, as left running
    static const u32 running[] = {0x2004, 0x200c, 0x2028, 0x202c, 0x2038, 0x2080};
    bool up = (readl(cc + DISPCC_GDSC) & (1u << 31)) != 0;
    for (unsigned i = 0; i < nitems(running); i++) {
        u32 v = readl(cc + running[i]);
        up = up && (v & 1) && !(v & (1u << 31));
    }
    iounmap(cc);
    if (!up) {
        snprintf(sResult, sizeof(sResult), "firmware did not leave the display running");
        return;
    }
    mdp = (char *)ioremap(MDP_PHYS, MDP_SIZE);
    dsi = (char *)ioremap(DSI_PHYS, 0x400);
    tlmm = (char *)ioremap(TLMM_PHYS, 0x810000);
    u32 *pixels = sPixels = (u32 *)ioremap_wc(PICTURE_PHYS, PITCH * HEIGHT);
    sCmd = (u8 *)ioremap(COMMAND_PHYS, 4096);
    if (!mdp || !dsi || !tlmm || !pixels || !sCmd) {
        snprintf(sResult, sizeof(sResult), "no mapping: %d %d %d, %d %d", mdp != NULL, dsi != NULL,
            tlmm != NULL, pixels != NULL, sCmd != NULL);
        return;
    }
    for (u32 i = 0; i < WIDTH * HEIGHT; i++)
        writel(0, pixels + i);
    if (smmu_open() != 0) {
        snprintf(sResult, sizeof(sResult), "no smmu stream");
        return;
    }
    host_setup();
    panel_power();
    if (panel_start() != 0)
        return;
    scanout_start((u32)PICTURE_PHYS);
    pd_msm_sideways_console(pixels, HEIGHT, WIDTH, PITCH);
    backlight();
    sRunning = true;
    pd_msm_panel_ready();
}

static void
light(struct work_struct *work)
{
    light_panel();
    complete_all(&sLit);
}

// waits until the controller has taken the last address, which it does at a vblank
static int
flip_taken(void)
{
    for (int i = 0; i < 200; i++) {
        if (!(readl(mdp + CTL + CTL_FLUSH) & FLUSH_PIPE))
            return 0;
        usleep_range(250, 500);
    }
    return -ETIMEDOUT;
}

static int
show(u64 address, u64 *sequence, u64 *ns)
{
    wmb();
    writel((u32)address, mdp + PIPE + PIPE_ADDRESS);
    writel(FLUSH_PIPE, mdp + CTL + CTL_FLUSH);
    *sequence = readl(mdp + INTF + INTF_FRAME);
    *ns = ktime_get_ns();
    return 0;
}

// turns an upright frame a quarter: its pixel (X, Y) goes to pixel Y of line HEIGHT - 1 - X. The gpu
// writes memory behind the cpu's caches, so each band's lines are dropped before they are read
static void
turn(u32 *to, const u32 *from)
{
    for (u32 band = 0; band < FRAME_HEIGHT; band += BAND) {
        const u32 *rows = from + band * FRAME_WIDTH;
        for (const char *p = (const char *)rows, *end = p + BAND * FRAME_PITCH; p < end; p += 64)
            __asm__ volatile("dc civac, %0" : : "r"(p) : "memory");
        __asm__ volatile("dsb sy" : : : "memory");
        for (u32 x = 0; x < FRAME_WIDTH; x++) {
            u64 *out = (u64 *)(to + (HEIGHT - 1 - x) * WIDTH + band);
            const u32 *in = rows + x;
            for (u32 i = 0; i < BAND; i += 2, in += 2 * FRAME_WIDTH)
                *out++ = in[0] | (u64)in[FRAME_WIDTH] << 32;
        }
    }
}

#define TURN_AT(frame, target)  (((frame) * 2 + (target)) * 1024)
#define TURN_STAMP              4096

// the commands that turn either frame into either scanout. Without them the cpu does it
static void
turn_setup(struct pd_msm_dev *mdev)
{
    sLength = 0;
    if (sCommands == NULL) {
        struct pd_msm_bo *bo = pd_msm_bo_new(&mdev->drm, 2 * 4096, PD_MSM_BO_KERNEL);
        if (IS_ERR(bo))
            return;
        sCommands = bo;
    }
    if (pd_msm_bo_iova(mdev, sCommands) != 0)
        return;
    for (unsigned i = 0; i < 2; i++) {
        if (sTarget[i] == NULL) {
            struct pd_msm_bo *bo = pd_msm_bo_wrap(&mdev->drm, FLIP_PHYS + i * FLIP_STRIDE,
                round_up(PITCH * HEIGHT, 4096));
            if (IS_ERR(bo))
                return;
            sTarget[i] = bo;
        }
        if (pd_msm_bo_iova(mdev, sTarget[i]) != 0 || pd_msm_bo_iova(mdev, sFrame[i]) != 0)
            return;
    }
    u32 length = 0;
    for (unsigned frame = 0; frame < 2; frame++)
        for (unsigned target = 0; target < 2; target++)
            length = turn_ib((u32 *)((char *)sCommands->cpu + TURN_AT(frame, target)),
                sTarget[target]->iova, sFrame[frame]->iova, FRAME_WIDTH, FRAME_HEIGHT, TURN_ROTATION,
                sCommands->iova + TURN_STAMP);
    wmb();
    sLength = length;
}

// the gpu's turn of a frame into the scanout not on screen, done when it returns 0
static int
turn_by_gpu(unsigned frame)
{
    struct pd_msm_dev *mdev = to_pd_msm(sFrame[frame]->base.dev);
    struct pd_msm_bo *used[] = {sFrame[frame], sTarget[sNext], sCommands};
    if (sLength == 0)
        return -ENODEV;
    u64 at = sCommands->iova + TURN_AT(frame, sNext);
    u32 seqno;
    int err = pd_msm_gpu_submit(mdev, NULL, &at, &sLength, 1, used, nitems(used), NULL, &seqno);
    return err != 0 ? err : pd_msm_gpu_wait(mdev, seqno, 1000000000ll);
}

static int
display_start(struct pd_msm_bo *const pair[2])
{
    // the panel takes about a second to come up, on another thread
    if (wait_for_completion_timeout(&sLit, 20 * HZ) == 0 || !sRunning) {
        printf("pd disp7180: no panel to flip on: %s\n", sResult);
        return -ENODEV;
    }
    for (unsigned i = 0; i < 2; i++) {
        if (pair[i]->nchunks != 1 || pair[i]->base.size < (size_t)FRAME_PITCH * FRAME_HEIGHT)
            return -EINVAL;
        if (sFlip[i] == NULL)
            sFlip[i] = (u32 *)ioremap_wc(FLIP_PHYS + i * FLIP_STRIDE, PITCH * HEIGHT);
        if (sFlip[i] == NULL)
            return -ENOMEM;
        sFrame[i] = pair[i];
    }
    turn_setup(to_pd_msm(pair[0]->base.dev));
    printf("pd disp7180: flipping %ux%u frames, turned by the %s\n", FRAME_WIDTH, FRAME_HEIGHT,
        sLength != 0 ? "gpu" : "cpu");
    return 0;
}

// slot 2 is the console's picture, as for the other displays
static int
display_flip(unsigned slot, uint64_t *sequence, uint64_t *ns)
{
    u64 seq, when;
    int err = flip_taken();
    if (err != 0)
        return err;
    if (slot > 1) {
        err = show(PICTURE_PHYS, &seq, &when);
        pd_msm_sideways_console(sPixels, HEIGHT, WIDTH, PITCH);
    } else {
        u64 before = ktime_get_ns();
        if (turn_by_gpu(slot) != 0) {
            sTurnedByCpu++;
            turn(sFlip[sNext], sFrame[slot]->chunks[0].alloc);
        }
        sTurnNs += ktime_get_ns() - before;
        if (++sFlips % 1000 == 0 || sFlips == 10) {
            u64 n = sFlips == 10 ? 10 : 1000;
            printf("pd disp7180: %llu flips, %llu us to turn a frame, %u turned by the cpu\n",
                (unsigned long long)sFlips, (unsigned long long)(sTurnNs / n / 1000), sTurnedByCpu);
            sTurnNs = 0;
        }
        err = show(FLIP_PHYS + sNext * FLIP_STRIDE, &seq, &when);
        sNext ^= 1;
    }
    *sequence = seq;
    *ns = when;
    return err;
}

static int
display_stop(void)
{
    u64 seq, ns;
    int err = display_flip(2, &seq, &ns);
    return err != 0 ? err : flip_taken();
}

static const struct pd_msm_display_device sDisplay = {
    .board_compatible = "google,wormdingler",
    .controller_compatible = "qcom,sc7180-mdss",
    .width = FRAME_WIDTH, .height = FRAME_HEIGHT, .refresh = 60,
    .start = display_start,
    .stop = display_stop,
    .flip = display_flip,
};

const struct pd_msm_display_device *
pd_msm_disp7180_display(void)
{
    if (!pdos_bootarg_int("pddisp7180", 0) ||
        of_find_compatible_node(NULL, NULL, "boe,tv110c9m-ll3") == NULL)
        return NULL;
    return &sDisplay;
}

// late enough to stay in the console ring a Chromebook keeps across a reset
static void
report(struct work_struct *work)
{
    printf("pd disp7180: result: %s\n", sResult);
    if (mdp == NULL || dsi == NULL)
        return;
    for (int i = 0; i < 3; i++) {
        printf("pd disp7180: frame %u line %u, pipe %08x, flush %08x, dsi %08x %08x\n",
            readl(mdp + INTF + INTF_FRAME), readl(mdp + INTF + INTF_LINE), readl(mdp + PIPE + 0x14),
            readl(mdp + CTL + 0x18), readl(dsi + 0x8), readl(dsi + 0xc));
        msleep(500);
    }
    char *smmu = (char *)ioremap(SMMU_PHYS, 0x1000);
    if (smmu != NULL) {
        printf("pd disp7180: smmu fault %08x at %08x, syndrome %08x %08x\n", readl(smmu + 0x48),
            readl(smmu + 0x40), readl(smmu + 0x50), readl(smmu + 0x54));
        iounmap(smmu);
    }
}

void
pd_msm_disp7180_start(void)
{
    if (pd_msm_disp7180_display() == NULL)
        return;
    init_completion(&sLit);
    INIT_WORK(&sLight, light);
    schedule_work(&sLight);
    INIT_DELAYED_WORK(&sReport, report);
    schedule_delayed_work(&sReport, 30 * HZ);
}
