// pd_msm_turn.h - an adreno 618 command buffer that copies a picture turned a quarter, with the 2d engine
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#ifndef PD_MSM_TURN_H
#define PD_MSM_TURN_H

#define TURN_IB_DWORDS  80

// registers, in dwords
#define T_GRAS_A2D_BLT_CNTL     0x8400  // then the source's x min, x max, y min, y max, dest tl and br
#define T_RB_WINDOW_OFFSET      0x8890
#define T_RB_RESOLVE_OFFSET     0x88d4
#define T_RB_A2D_BLT_CNTL       0x8c00  // then the pixel control
#define T_RB_A2D_DEST_INFO      0x8c17  // then a 64 bit base and the pitch
#define T_RB_CCU_CNTL           0x8e07
#define T_SP_A2D_OUTPUT_INFO    0xacc0
#define T_TPL1_WINDOW_OFFSET    0xb307
#define T_TPL1_A2D_SRC_INFO     0xb4c0  // then the size, a 64 bit base and the pitch
#define T_SP_WINDOW_OFFSET      0xb4d1

#define T_FMT_8888              0x30u
#define T_ROTATE_90             1u
#define T_ROTATE_270            3u
// a cache of 64 KB for depth comes first in the gpu's own memory, the one for color after it
#define T_CCU_BYPASS            ((0x10000u >> 12) << 23)

static inline u32
turn_odd(u32 v)
{
    return !(__builtin_popcount(v) & 1);
}

static inline u32
turn_pkt4(u32 reg, u32 count)
{
    return 4u << 28 | turn_odd(reg) << 27 | reg << 8 | turn_odd(count) << 7 | count;
}

static inline u32
turn_pkt7(u32 op, u32 count)
{
    return 7u << 28 | turn_odd(op) << 23 | op << 16 | turn_odd(count) << 15 | count;
}

// from is width x height pixels of 32 bits, to is height x width, both linear with rows of 64 byte
// multiples and no padding. stamp is a word the color flush overwrites. Returns the length in dwords
static inline u32
turn_ib(u32 *ib, u64 to, u64 from, u32 width, u32 height, u32 rotate, u64 stamp)
{
    const u32 control = rotate | T_FMT_8888 << 8 | 0xfu << 20;
    u32 n = 0;

    ib[n++] = turn_pkt7(0x46, 1);       // CP_EVENT_WRITE: textures are read anew
    ib[n++] = 0x31;                     // CACHE_INVALIDATE
    ib[n++] = turn_pkt7(0x26, 0);       // CP_WAIT_FOR_IDLE
    ib[n++] = turn_pkt4(T_RB_CCU_CNTL, 1);
    ib[n++] = T_CCU_BYPASS;
    // a tiled pass may have left these at its last tile
    ib[n++] = turn_pkt4(T_RB_WINDOW_OFFSET, 1);
    ib[n++] = 0;
    ib[n++] = turn_pkt4(T_RB_RESOLVE_OFFSET, 1);
    ib[n++] = 0;
    ib[n++] = turn_pkt4(T_SP_WINDOW_OFFSET, 1);
    ib[n++] = 0;
    ib[n++] = turn_pkt4(T_TPL1_WINDOW_OFFSET, 1);
    ib[n++] = 0;

    ib[n++] = turn_pkt4(T_RB_A2D_BLT_CNTL, 2);
    ib[n++] = control;
    ib[n++] = 0;
    ib[n++] = turn_pkt4(T_GRAS_A2D_BLT_CNTL, 7);
    ib[n++] = control;
    ib[n++] = 0;                        // coordinates have 8 bits of fraction
    ib[n++] = (width - 1) << 8;
    ib[n++] = 0;
    ib[n++] = (height - 1) << 8;
    ib[n++] = 0;
    ib[n++] = (width - 1) << 16 | (height - 1);
    ib[n++] = turn_pkt4(T_SP_A2D_OUTPUT_INFO, 1);
    ib[n++] = 0xfu << 12 | T_FMT_8888 << 3;

    ib[n++] = turn_pkt4(T_TPL1_A2D_SRC_INFO, 5);
    ib[n++] = T_FMT_8888 | 1u << 20 | 1u << 22;
    ib[n++] = height << 15 | width;
    ib[n++] = (u32)from;
    ib[n++] = (u32)(from >> 32);
    ib[n++] = (width * 4 >> 6) << 9;
    ib[n++] = turn_pkt4(T_RB_A2D_DEST_INFO, 4);
    ib[n++] = T_FMT_8888;
    ib[n++] = (u32)to;
    ib[n++] = (u32)(to >> 32);
    ib[n++] = height * 4 >> 6;

    ib[n++] = turn_pkt7(0x26, 0);
    ib[n++] = turn_pkt7(0x2c, 1);       // CP_BLIT
    ib[n++] = 3;                        // BLIT_OP_SCALE
    ib[n++] = turn_pkt7(0x26, 0);
    ib[n++] = turn_pkt7(0x46, 4);       // PC_CCU_FLUSH_COLOR_TS
    ib[n++] = 0x1d;
    ib[n++] = (u32)stamp;
    ib[n++] = (u32)(stamp >> 32);
    ib[n++] = 0;
    ib[n++] = turn_pkt7(0x46, 1);
    ib[n++] = 0x19;                     // PC_CCU_INVALIDATE_COLOR
    ib[n++] = turn_pkt7(0x26, 0);
    return n;
}

#endif
