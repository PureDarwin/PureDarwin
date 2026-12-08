// pronto_scm_log.c - record secure monitor calls while probing WCNSS startup
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <common/runtime_svc.h>
#include <lib/mmio.h>
#include <stdint.h>

#define LOG_QUERY 0xc200ff20u
#define LOG_READ 0xc200ff21u
#define LOG_CLEAR 0xc200ff22u
#define SVC_AVAILABLE 0x02000601u
#define PAS_SUPPORTED 0x02000207u
#define PAS_INIT_IMAGE 0x02000201u
#define PAS_MEM_SETUP 0x02000202u
#define PAS_AUTH_RESET 0x02000205u
#define LOG_CAPACITY 128u

struct scm_call {
    uint32_t fid;
    uint32_t arg1;
    uint32_t arg2;
    uint32_t arg3;
    uint32_t arg4;
};

static struct scm_call calls[LOG_CAPACITY];
static uint32_t call_count;
static uint32_t fw_base = 0x8e200000u;

static void
pronto_start(void)
{
    uint32_t value;

    // source: xnu-port/wifi-observations/prontoboot-pmu-power and pronto-order-live.
    mmio_write_32(0x01811000, 0);
    value = mmio_read_32(0x01847004);
    mmio_write_32(0x01847004, (value & 0x80000000u) | 1);
    value = mmio_read_32(0x01848004);
    mmio_write_32(0x01848004, (value & 0x80000000u) | 1);

    mmio_write_32(0x0a21b00c, 1);
    mmio_write_32(0x0a21b030, 0x00000ff1);
    mmio_write_32(0x0a21b034, 0x00000ff1);
    mmio_write_32(0x0a21c040, 1);
    mmio_write_32(0x0a21b024, 0x00222000);

    // source: xnu-port/wifi-observations/wcnss-mmio.txt and pronto-order-live.
    mmio_write_32(0x0a21c088, 0x02000000);
    mmio_write_32(0x0a21c004, 0);
    mmio_write_32(0x0a21c004, 0x30);
    mmio_write_32(0x0a21c004, 0x30);
    mmio_write_32(0x0a21c004, 0xb0);
    mmio_write_32(0x0a21c004, 0x30);
    mmio_write_32(0x0a21c004, 0x38);
    mmio_write_32(0x0a21c004, 0x10);
    mmio_write_32(0x0a21d000, 0x15);
    // the boot address is the load base in 64 KB units, 0x8bd0 under stock and 0x8e20 here
    // source: xnu-port/wifi-observations/pronto-stock-native and pronto-boot-sync.bin
    mmio_write_32(0x0a21d004, fw_base >> 16);
    mmio_write_32(0x0a21c040, 1);
    mmio_write_32(0x0a21d000, 5);
    value = mmio_read_32(0x0a21c04c);
    mmio_write_32(0x0a21c04c, value & ~0x400u);
}

static uintptr_t
pronto_scm_log_handler(uint32_t fid, u_register_t x1, u_register_t x2,
                       u_register_t x3, u_register_t x4, void *cookie,
                       void *handle, u_register_t flags)
{
    (void)cookie;
    (void)flags;

    if (fid == LOG_QUERY) SMC_RET1(handle, call_count);

    if (fid == LOG_READ) {
        if (x1 >= call_count || x1 >= LOG_CAPACITY) SMC_RET1(handle, SMC_UNK);
        SMC_RET5(handle, calls[x1].fid, calls[x1].arg1, calls[x1].arg2,
                 calls[x1].arg3, calls[x1].arg4);
    }

    if (fid == LOG_CLEAR) {
        call_count = 0;
        SMC_RET1(handle, 0);
    }

    if (call_count < LOG_CAPACITY) {
        calls[call_count].fid = fid;
        calls[call_count].arg1 = x1;
        calls[call_count].arg2 = x2;
        calls[call_count].arg3 = x3;
        calls[call_count].arg4 = x4;
        call_count++;
    }

    // source: BSD TF-A plat/qti/common/src/qti_syscall.c and the saved SCM trace.
    if ((fid & 0x3fffffffu) == SVC_AVAILABLE && x1 == 1) {
        if (x2 == SVC_AVAILABLE || x2 == PAS_SUPPORTED) SMC_RET2(handle, 0, 1);
        SMC_RET2(handle, 0, 0);
    }

    // source: xnu-port/wifi-observations/pronto-scm-log2/dmesg.txt.
    if ((fid & 0x3fffffffu) == PAS_SUPPORTED && x1 == 1 && x2 == 6)
        SMC_RET2(handle, 0, 1);

    // source: xnu-port/wifi-observations/pronto-scm-log3 and pronto-scm-log4.
    if ((fid & 0x3fffffffu) == PAS_INIT_IMAGE && x1 == 0x82 && x2 == 6 && x3)
        SMC_RET2(handle, 0, 0);

    // source: xnu-port/wifi-observations/pronto-scm-log5/dmesg.txt.
    // any 1 MB aligned carve-out of at most 6 MB, linux sent 0x8e200000 and 0x580000
    if ((fid & 0x3fffffffu) == PAS_MEM_SETUP && x1 == 3 && x2 == 6 &&
        (x3 & 0xfffffu) == 0 && x3 >= 0x80000000u && x3 < 0xa0000000u &&
        x4 != 0 && x4 <= 0x600000u) {
        fw_base = (uint32_t)x3;
        SMC_RET2(handle, 0, 0);
    }

    // source: xnu-port/wifi-observations/pronto-scm-log6/dmesg.txt.
    if ((fid & 0x3fffffffu) == PAS_AUTH_RESET && x1 == 1 && x2 == 6) {
        pronto_start();
        SMC_RET2(handle, 0, 0);
    }

    SMC_RET1(handle, SMC_UNK);
}

DECLARE_RT_SVC(pronto_scm_log_fast, OEN_SIP_START, OEN_SIP_END,
               SMC_TYPE_FAST, NULL, pronto_scm_log_handler);
DECLARE_RT_SVC(pronto_scm_log_yield, OEN_SIP_START, OEN_SIP_END,
               SMC_TYPE_YIELD, NULL, pronto_scm_log_handler);
