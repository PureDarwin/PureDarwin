// pd_msm_a7xx_regs.h - the registers the x1e80100 gpu bring-up uses, by mesa's a6xx.xml and
// a6xx_gmu.xml (A7XX variants) where they have a name, else by the spec section that shows them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#ifndef PD_MSM_A7XX_REGS_H
#define PD_MSM_A7XX_REGS_H

// gpu words (a6xx.xml). the 64-bit ones take the low word here and the high word after it
#define A7XX_RBBM_GBIF_CLIENT_QOS_CNTL          0x00011
#define A7XX_RBBM_GBIF_HALT                     0x00016
#define A7XX_RBBM_GBIF_HALT_ACK                 0x00017
#define A7XX_RBBM_INTERFACE_HANG_INT_CNTL       0x0001f
#define A7XX_RBBM_INT_CLEAR_CMD                 0x00037
#define A7XX_RBBM_INT_0_MASK                    0x00038
#define A7XX_RBBM_SP_HYST_CNT                   0x00042
#define A7XX_RBBM_SW_RESET_CMD                  0x00043
#define A7XX_RBBM_RAC_THRESHOLD_CNT             0x00044
#define A7XX_RBBM_CLOCK_CNTL                    0x000ae
#define A7XX_RBBM_CLOCK_CNTL_SP0                0x000b0
#define A7XX_RBBM_CLOCK_CNTL2_SP0               0x000b4
#define A7XX_RBBM_CLOCK_DELAY_SP0               0x000b8
#define A7XX_RBBM_CLOCK_HYST_SP0                0x000bc
#define A7XX_RBBM_CLOCK_CNTL_TP0                0x000c0
#define A7XX_RBBM_CLOCK_CNTL2_TP0               0x000c4
#define A7XX_RBBM_CLOCK_CNTL3_TP0               0x000c8
#define A7XX_RBBM_CLOCK_CNTL4_TP0               0x000cc
#define A7XX_RBBM_CLOCK_DELAY_TP0               0x000d0
#define A7XX_RBBM_CLOCK_DELAY2_TP0              0x000d4
#define A7XX_RBBM_CLOCK_DELAY3_TP0              0x000d8
#define A7XX_RBBM_CLOCK_DELAY4_TP0              0x000dc
#define A7XX_RBBM_CLOCK_HYST_TP0                0x000e0
#define A7XX_RBBM_CLOCK_HYST2_TP0               0x000e4
#define A7XX_RBBM_CLOCK_HYST3_TP0               0x000e8
#define A7XX_RBBM_CLOCK_HYST4_TP0               0x000ec
#define A7XX_RBBM_CLOCK_CNTL_RB0                0x000f0
#define A7XX_RBBM_CLOCK_CNTL2_RB0               0x000f4
#define A7XX_RBBM_CLOCK_CNTL_CCU0               0x000f8
#define A7XX_RBBM_CLOCK_HYST_RB_CCU0            0x00100
#define A7XX_RBBM_CLOCK_CNTL_RAC                0x00104
#define A7XX_RBBM_CLOCK_CNTL2_RAC               0x00105
#define A7XX_RBBM_CLOCK_DELAY_RAC               0x00106
#define A7XX_RBBM_CLOCK_HYST_RAC                0x00107
#define A7XX_RBBM_CLOCK_CNTL_TSE_RAS_RBBM       0x00108
#define A7XX_RBBM_CLOCK_DELAY_TSE_RAS_RBBM      0x00109
#define A7XX_RBBM_CLOCK_HYST_TSE_RAS_RBBM       0x0010a
#define A7XX_RBBM_CLOCK_CNTL_UCHE               0x0010b
#define A7XX_RBBM_CLOCK_CNTL2_UCHE              0x0010c
#define A7XX_RBBM_CLOCK_DELAY_UCHE              0x0010f
#define A7XX_RBBM_CLOCK_HYST_UCHE               0x00110
#define A7XX_RBBM_CLOCK_MODE_VFD                0x00111
#define A7XX_RBBM_CLOCK_DELAY_VFD               0x00112
#define A7XX_RBBM_CLOCK_HYST_VFD                0x00113
#define A7XX_RBBM_CLOCK_MODE_GPC                0x00114
#define A7XX_RBBM_CLOCK_DELAY_GPC               0x00115
#define A7XX_RBBM_CLOCK_HYST_GPC                0x00116
#define A7XX_RBBM_CLOCK_CNTL_GMU_GX             0x00118
#define A7XX_RBBM_CLOCK_DELAY_GMU_GX            0x00119
#define A7XX_RBBM_CLOCK_HYST_GMU_GX             0x0011a
#define A7XX_RBBM_CLOCK_MODE_HLSQ               0x0011b
#define A7XX_RBBM_CLOCK_DELAY_HLSQ              0x0011c
#define A7XX_RBBM_CLOCK_HYST_HLSQ               0x0011d
#define A7XX_RBBM_CLOCK_HYST2_VFD               0x0012f
#define A7XX_RBBM_INT_0_STATUS                  0x00201
#define A7XX_RBBM_STATUS                        0x00210
#define A7XX_RBBM_STATUS3                       0x00213
#define A7XX_RBBM_CLOCK_MODE_CP                 0x00260
#define A7XX_RBBM_CLOCK_MODE_BV_LRZ             0x00284
#define A7XX_RBBM_CLOCK_MODE_BV_GRAS            0x00285
#define A7XX_RBBM_CLOCK_MODE2_GRAS              0x00286
#define A7XX_RBBM_CLOCK_MODE_BV_VFD             0x00287
#define A7XX_RBBM_CLOCK_MODE_BV_GPC             0x00288
#define A7XX_RBBM_PERFCTR_CNTL                  0x00500
#define A7XX_RBBM_PERFCTR_GPU_BUSY_MASKED       0x0050b
#define A7XX_RBBM_PERFCTR_SRAM_INIT_CMD         0x0050e
#define A7XX_RBBM_PERFCTR_SRAM_INIT_STATUS      0x0050f
#define A7XX_RBBM_ISDB_CNT                      0x00533
#define A7XX_RBBM_NC_MODE_CNTL                  0x00534
#define A7XX_CP_RB_BASE                         0x00800     // 64-bit
#define A7XX_CP_RB_CNTL                         0x00802
#define A7XX_CP_RB_RPTR_ADDR                    0x00804     // 64-bit
#define A7XX_CP_RB_RPTR                         0x00806
#define A7XX_CP_RB_WPTR                         0x00807
#define A7XX_CP_SQE_CNTL                        0x00808
#define A7XX_CP_HW_FAULT                        0x00821
#define A7XX_CP_INTERRUPT_STATUS                0x00823
#define A7XX_CP_PROTECT_STATUS                  0x00824
#define A7XX_CP_SQE_INSTR_BASE                  0x00830     // 64-bit
#define A7XX_CP_DBG_ECO_CNTL                    0x00843
#define A7XX_CP_APRIV_CNTL                      0x00844
#define A7XX_CP_PROTECT_CNTL                    0x0084f
#define A7XX_CP_PROTECT                         0x00850     // 32 words, more at 0x870 (spec 7.6)
#define A7XX_CP_SCRATCH_2                       0x00885     // CP_SCRATCH[2]
#define A7XX_CP_PERFCTR_CP_SEL                  0x008d0
#define A7XX_CP_IB1_BASE                        0x00928     // 64-bit
#define A7XX_CP_IB1_REM_SIZE                    0x0092a
#define A7XX_CP_IB2_BASE                        0x0092b     // 64-bit
#define A7XX_CP_IB2_REM_SIZE                    0x0092d
#define A7XX_CP_AHB_CNTL                        0x0098d
#define A7XX_CP_APERTURE_CNTL_HOST              0x00a00
#define A7XX_CP_BV_RB_RPTR_ADDR                 0x00a98     // 64-bit
#define A7XX_CP_BV_APRIV_CNTL                   0x00ad0
#define A7XX_CP_LPAC_APRIV_CNTL                 0x00b31
#define A7XX_UCHE_MODE_CNTL                     0x00e01
#define A7XX_UCHE_WRITE_THRU_BASE               0x00e07     // 64-bit
#define A7XX_UCHE_TRAP_BASE                     0x00e09     // 64-bit
#define A7XX_UCHE_GMEM_RANGE_MIN                0x00e0b     // 64-bit
#define A7XX_UCHE_GMEM_RANGE_MAX                0x00e0d     // 64-bit
#define A7XX_UCHE_CACHE_WAYS                    0x00e17
#define A7XX_UCHE_CLIENT_PF                     0x00e19
#define A7XX_UCHE_GBIF_GX_CONFIG                0x00e3a
#define A7XX_UCHE_CMDQ_CONFIG                   0x00e3c
#define A7XX_GBIF_SCACHE_CNTL0                  0x03c01
#define A7XX_GBIF_SCACHE_CNTL1                  0x03c02
#define A7XX_GBIF_QSB_SIDE0                     0x03c03     // to SIDE3 at 0x03c06
#define A7XX_GBIF_HALT                          0x03c45
#define A7XX_GBIF_HALT_ACK                      0x03c46
#define A7XX_GRAS_NC_MODE_CNTL                  0x08602
#define A7XX_RB_NC_MODE_CNTL                    0x08e08
#define A7XX_RB_CMP_DBG_ECO_CNTL                0x08e28
#define A7XX_RB_CONTEXT_SWITCH_GMEM_SAVE_RESTORE_ENABLE 0x08e50
#define A7XX_SP_NC_MODE_CNTL                    0x0ae02
#define A7XX_TPL1_DBG_ECO_CNTL1                 0x0b602
#define A7XX_TPL1_NC_MODE_CNTL                  0x0b604
#define A7XX_TPL1_BICUBIC_WEIGHTS_TABLE         0x0b608     // 5 words
#define A7XX_RBBM_SECVID_TSB_TRUSTED_BASE       0x0f800     // 64-bit
#define A7XX_RBBM_SECVID_TSB_TRUSTED_SIZE       0x0f802
#define A7XX_RBBM_SECVID_TSB_CNTL               0x0f803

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
#define A7XX_GMU_CX_GMU_POWER_COUNTER_SELECT_0  0x1f841
#define A7XX_GMU_CX_GMU_POWER_COUNTER_SELECT_1  0x1f842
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
#define A7XX_GPU_GMU_AO_GMU_CGC_MODE_CNTL       0x23b09
#define A7XX_GPU_GMU_AO_GMU_CGC_DELAY_CNTL      0x23b0a
#define A7XX_GPU_GMU_AO_GMU_CGC_HYST_CNTL       0x23b0b
#define A7XX_GPU_GMU_AO_GPU_CX_BUSY_STATUS      0x23b0c     // bit 23 GPUBUSYIGNAHB
#define A7XX_GPU_GMU_AO_GPU_CX_BUSY_MASK        0x23b0e
#define A7XX_GMU_AO_AHB_FENCE_CTRL              0x23b10
#define A7XX_GMU_AHB_FENCE_RANGE_0              0x23b11
#define A7XX_GMU_AHB_FENCE_STATUS               0x23b13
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
