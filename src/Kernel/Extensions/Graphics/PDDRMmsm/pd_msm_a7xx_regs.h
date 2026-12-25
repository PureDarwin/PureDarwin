// pd_msm_a7xx_regs.h - the registers the x1e80100 gmu bring-up uses, by mesa's a6xx.xml and
// a6xx_gmu.xml (A7XX variants) where they have a name, else by the spec section that shows them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#ifndef PD_MSM_A7XX_REGS_H
#define PD_MSM_A7XX_REGS_H

// gpu words (a6xx.xml)
#define A7XX_RBBM_GBIF_HALT                     0x00016
#define A7XX_RBBM_GBIF_HALT_ACK                 0x00017
#define A7XX_RBBM_SW_RESET_CMD                  0x00043
#define A7XX_RBBM_STATUS                        0x00210
#define A7XX_GBIF_SCACHE_CNTL0                  0x03c01
#define A7XX_GBIF_SCACHE_CNTL1                  0x03c02
#define A7XX_GBIF_QSB_SIDE0                     0x03c03     // to SIDE3 at 0x03c06
#define A7XX_GBIF_HALT                          0x03c45
#define A7XX_GBIF_HALT_ACK                      0x03c46

// gmu words, in the gpu word space (a6xx_gmu.xml, spec 3 and 5.7)
#define A7XX_GMU_WINDOW_WORD                    0x1a800
#define A7XX_GMU_CM3_ITCM_START                 0x1b400
#define A7XX_GMU_CM3_DTCM_START                 0x1c400
#define A7XX_GMU_CORE_FW_VERSION                0x1d3f8
#define A7XX_GMU_ICACHE_CONFIG                  0x1f400
#define A7XX_GMU_DCACHE_CONFIG                  0x1f401
#define A7XX_GMU_SYS_BUS_CONFIG                 0x1f40f
#define A7XX_GMU_CM3_SYSRESET                   0x1f800
#define A7XX_GMU_CM3_BOOT_CONFIG                0x1f801
#define A7XX_GMU_CM3_FW_INIT_RESULT             0x1f81c
#define A7XX_GMU_CM3_CFG                        0x1f82d
#define A7XX_GMU_CX_GMU_POWER_COUNTER_ENABLE    0x1f840
#define A7XX_GMU_GMU_PWR_COL_KEEPALIVE          0x1f8c3
#define A7XX_GMU_SPTPRAC_PWR_CLK_STATUS         0x1f8d0     // bit 0 gx gdsc off, bit 1 gx clock off
#define A7XX_GPU_GMU_CX_GMU_RPMH_POWER_STATE    0x1f8ec
#define A7XX_GPU_GMU_CX_GMU_CX_FAL_INTF         0x1f8f0
#define A7XX_GPU_GMU_CX_GMU_CX_FALNEXT_INTF     0x1f8f1
#define A7XX_GMU_HFI_CTRL_STATUS                0x1f980
#define A7XX_GMU_HFI_QTBL_INFO                  0x1f984
#define A7XX_GMU_HFI_QTBL_ADDR                  0x1f985
#define A7XX_GMU_HFI_CTRL_INIT                  0x1f986
#define A7XX_GMU_GMU2HOST_INTR_CLR              0x1f991
#define A7XX_GMU_GMU2HOST_INTR_INFO             0x1f992
#define A7XX_GMU_GMU2HOST_INTR_MASK             0x1f993
#define A7XX_GMU_HOST2GMU_INTR_SET              0x1f994
#define A7XX_GMU_GENERAL_8                      0x1f9cd
#define A7XX_GMU_GENERAL_9                      0x1f9ce
#define A7XX_GMU_GENERAL_10                     0x1f9cf
#define A7XX_GMU_AO_HOST_INTERRUPT_CLR          0x23b04
#define A7XX_GMU_AO_HOST_INTERRUPT_MASK         0x23b06
#define A7XX_GMU_RSCC_CONTROL_REQ               0x23b07
#define A7XX_GPU_GMU_AO_GPU_CX_BUSY_STATUS      0x23b0c
#define A7XX_GMU_AO_AHB_FENCE_CTRL              0x23b10
#define A7XX_GMU_AHB_FENCE_RANGE_0              0x23b11
#define A7XX_GMU_AHB_FENCE_STATUS_CLR           0x23b14

// rscc and pdc, by byte offset (spec 5.2, 4.5)
#define A7XX_RSCC_RSC_STATUS0_DRV0              0x0010
#define A7XX_RSCC_SEQ_MEM_0_DRV0                0x0550
#define A7XX_PDC_GPU_ENABLE_PDC                 0x4500
#define A7XX_PDC_GPU_SEQ_START_ADDR             0x4520

// cx_mem, by byte offset (spec 5.2 step 2, no name in the allowed sources)
#define A7XX_CX_MEM_0E4                         0x00e4

// gpucc, by byte offset (spec 4)
#define X1E_GPUCC_GX_GDSCR                      0x905c
#define X1E_GPUCC_CX_GDSCR                      0x9108
#define X1E_GPUCC_GX_0X9060                     0x9060
#define X1E_GPUCC_GX_0X9504                     0x9504
#define X1E_GDSC_PWR_ON                         (1u << 31)
#define X1E_GDSC_COLLAPSE                       (1u << 0)

#endif
