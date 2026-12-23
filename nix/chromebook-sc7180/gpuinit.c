// gpuinit.c - a bring-up /sbin/launchd for a ramdisk with no libSystem: opens the GPU's render node,
// which starts it (and runs the driver's self-test when pdmsmtest is set), prints what the msm
// interface reports to the console, waits for the kernel log to settle, then reboots.
// A static Mach-O that talks to the kernel by trap only.
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#include <stdint.h>

typedef unsigned long ulong;

static long
sys(long n, long a, long b, long c)
{
    register long x16 __asm__("x16") = n;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    long err;

    __asm__ volatile("svc #0x80\n\tcset %1, cs" : "+r"(x0), "=r"(err) : "r"(x16), "r"(x1), "r"(x2)
                     : "memory", "cc");
    return (err ? -x0 : x0);
}

#define SYS_exit    1
#define SYS_write   4
#define SYS_open    5
#define SYS_sync    36
#define SYS_ioctl   54
#define SYS_reboot  55
#define SYS_select  93

#define O_WRONLY    1
#define O_RDWR      2

static int sCons = -1;

static ulong
slen(const char *s)
{
    ulong n = 0;

    while (s[n] != '\0')
        n++;
    return (n);
}

static void
put(const char *s)
{
    if (sCons >= 0)
        sys(SYS_write, sCons, (long)s, (long)slen(s));
}

static void
puthex(uint64_t v)
{
    char b[19];
    int i;

    b[0] = '0';
    b[1] = 'x';
    for (i = 0; i < 16; i++)
        b[2 + i] = "0123456789abcdef"[(v >> (60 - 4 * i)) & 0xf];
    b[18] = '\0';
    put(b);
}

static void
putdec(long v)
{
    char b[24];
    int i = 23;

    b[i] = '\0';
    if (v < 0) {
        put("-");
        v = -v;
    }
    do {
        b[--i] = (char)('0' + v % 10);
        v /= 10;
    } while (v != 0);
    put(&b[i]);
}

static void
pause_s(long s)
{
    struct { long sec; int usec; } tv = { s, 0 };

    // select(0, NULL, NULL, NULL, &tv): nothing to wait on, only the timeout
    {
        register long x16 __asm__("x16") = SYS_select;
        register long x0 __asm__("x0") = 0;
        register long x1 __asm__("x1") = 0;
        register long x2 __asm__("x2") = 0;
        register long x3 __asm__("x3") = 0;
        register long x4 __asm__("x4") = (long)&tv;

        __asm__ volatile("svc #0x80" : "+r"(x0) : "r"(x16), "r"(x1), "r"(x2), "r"(x3), "r"(x4)
                         : "memory", "cc");
    }
}

// the msm uapi's GET_PARAM: _IOWR('d', 0x40, struct { u32 pipe, param; u64 value; u32 len, pad; })
struct msm_param {
    uint32_t pipe, param;
    uint64_t value;
    uint32_t len, pad;
};
#define IOWR(g, n, sz)  (0xc0000000UL | ((ulong)(sz) & 0x1fff) << 16 | (ulong)(g) << 8 | (n))
#define MSM_GET_PARAM   IOWR('d', 0x40, sizeof(struct msm_param))
// the 3D pipe, the only one GET_PARAM answers for
#define MSM_PIPE_3D0    0x10

static const struct { uint32_t id; const char *name; } sParams[] = {
    { 1, "gpu id" }, { 2, "gmem size" }, { 3, "chip id" }, { 4, "max freq" }, { 5, "timestamp" },
    { 6, "gmem base" }, { 7, "priorities" }, { 9, "faults" }, { 14, "va start" },
};

void
_start(void)
{
    int fd, tries;

    sCons = (int)sys(SYS_open, (long)"/dev/console", O_WRONLY, 0);
    put("\npdinit: up, opening /dev/dri/renderD128\n");
    // the driver probes in parallel with root mounting: give it a few seconds to publish the node
    for (tries = 0; (fd = (int)sys(SYS_open, (long)"/dev/dri/renderD128", O_RDWR, 0)) < 0 && tries < 20; tries++)
        pause_s(1);
    if (fd < 0) {
        put("pdinit: no render node, error ");
        putdec(-fd);
        put("\n");
    } else {
        put("pdinit: render node open (gpu started)\n");
        for (unsigned i = 0; i < sizeof(sParams) / sizeof(sParams[0]); i++) {
            struct msm_param p = { MSM_PIPE_3D0, sParams[i].id, 0, 0, 0 };
            long r = sys(SYS_ioctl, fd, (long)MSM_GET_PARAM, (long)&p);

            put("pdinit: ");
            put(sParams[i].name);
            put(" = ");
            if (r < 0) {
                put("error ");
                putdec(-r);
            } else {
                puthex(p.value);
            }
            put("\n");
        }
    }
    put("pdinit: waiting 10 s, then rebooting\n");
    pause_s(10);
    sys(SYS_sync, 0, 0, 0);
    put("pdinit: reboot\n");
    sys(SYS_reboot, 0, 0, 0);
    for (;;)
        pause_s(60);
}
