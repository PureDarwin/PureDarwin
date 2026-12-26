// x1e-capture.c - on linux, reads the registers the linux msm driver programs for the
// x1e80100 adreno (gpucc, gcc gpu branches, gpu smmu, rscc, pdc, gmu, gpu), so a later
// PureDarwin dump can be diffed against it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
//
// build on the machine: cc -O2 -o x1e-capture x1e-capture.c
// run: echo on > /sys/bus/platform/devices/3d00000.gpu/power/control, start a gl or vulkan
// program, then: sudo ./x1e-capture [--gx] > linux.txt, and put the control back to auto
//
// it reads only, through /dev/mem, so the kernel must allow device memory there (boot with
// iomem=relaxed when CONFIG_IO_STRICT_DEVMEM is set). the windows come from the live device
// tree by compatible. a read of a powered-down window can hang the bus, so the power state is
// checked again before each window: the cx side (gmu, rscc, pdc, smmu) needs runtime power held
// on and the cx gdsc on, and --gx adds the gpu window only while the gx gdsc and the gmu both
// report gx on. never point it at qfprom or other secure fuse space
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <libgen.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define DT_ROOT "/sys/firmware/devicetree/base"

enum { W_GPU, W_GMU, W_RSCC, W_PDC, W_SMMU, W_GPUCC, W_GCC, W_COUNT };
static const char *const sNames[] = { "gpu", "gmu", "rscc", "pdc", "smmu", "gpucc", "gcc" };

// cx gdsc status register in gpucc and its power-on bit
#define GPUCC_CX_GDSC        0x9108
#define GPUCC_CX_GDSC_PWR_ON (1u << 31)
#define GPUCC_GX_GDSC        0x905c
// GMU_SPTPRAC_PWR_CLK_STATUS: bit 0 gx gdsc off, bit 1 gx clock off
#define GMU_GX_STATUS        0x14340
#define GMU_GX_OFF_BITS      0x3

// REG(window, byte offset from the window's start, name)
#define X1E_REGS(REG) \
    REG(W_GCC, 0x52000, "gcc_0x52000") \
    REG(W_GCC, 0x71010, "gcc_0x71010") \
    REG(W_GCC, 0x71018, "gcc_0x71018") \
    REG(W_GCC, 0x7115c, "gcc_0x7115c") \
    REG(W_GMU, 0x13000, "gmu_icache_config") \
    REG(W_GMU, 0x13004, "gmu_dcache_config") \
    REG(W_GMU, 0x1303c, "gmu_sys_bus_config") \
    REG(W_GMU, 0x14000, "gmu_cm3_sysreset") \
    REG(W_GMU, 0x14004, "gmu_cm3_boot_config") \
    REG(W_GMU, 0x14070, "gmu_cm3_fw_init_result") \
    REG(W_GMU, 0x140b4, "gmu_cm3_cfg") \
    REG(W_GMU, 0x14100, "gmu_cx_gmu_power_counter_enable") \
    REG(W_GMU, 0x14104, "gmu_cx_gmu_power_counter_select_0") \
    REG(W_GMU, 0x14108, "gmu_cx_gmu_power_counter_select_1") \
    REG(W_GMU, 0x1430c, "gmu_gmu_pwr_col_keepalive") \
    REG(W_GMU, 0x14310, "gmu_pwr_col_preempt_keepalive") \
    REG(W_GMU, 0x143c0, "gpu_gmu_cx_gmu_cx_fal_intf") \
    REG(W_GMU, 0x143c4, "gpu_gmu_cx_gmu_cx_falnext_intf") \
    REG(W_GMU, 0x14610, "gmu_hfi_qtbl_info") \
    REG(W_GMU, 0x14614, "gmu_hfi_qtbl_addr") \
    REG(W_GMU, 0x14618, "gmu_hfi_ctrl_init") \
    REG(W_GMU, 0x14644, "gmu_gmu2host_intr_clr") \
    REG(W_GMU, 0x1464c, "gmu_gmu2host_intr_mask") \
    REG(W_GMU, 0x14650, "gmu_host2gmu_intr_set") \
    REG(W_GMU, 0x14734, "gmu_general_8") \
    REG(W_GMU, 0x14738, "gmu_general_9") \
    REG(W_GMU, 0x1473c, "gmu_general_10") \
    REG(W_GMU, 0x24c10, "gmu_ao_host_interrupt_clr") \
    REG(W_GMU, 0x24c18, "gmu_ao_host_interrupt_mask") \
    REG(W_GMU, 0x24c1c, "gmu_rscc_control_req") \
    REG(W_GMU, 0x24c24, "gpu_gmu_ao_gmu_cgc_mode_cntl") \
    REG(W_GMU, 0x24c28, "gpu_gmu_ao_gmu_cgc_delay_cntl") \
    REG(W_GMU, 0x24c2c, "gpu_gmu_ao_gmu_cgc_hyst_cntl") \
    REG(W_GMU, 0x24c38, "gpu_gmu_ao_gpu_cx_busy_mask") \
    REG(W_GMU, 0x24c40, "gmu_ao_ahb_fence_ctrl") \
    REG(W_GMU, 0x24c44, "gmu_ahb_fence_range_0") \
    REG(W_GMU, 0x24c50, "gmu_ahb_fence_status_clr") \
    REG(W_GPU, 0x00044, "rbbm_gbif_client_qos_cntl") \
    REG(W_GPU, 0x00058, "rbbm_gbif_halt") \
    REG(W_GPU, 0x0007c, "rbbm_interface_hang_int_cntl") \
    REG(W_GPU, 0x000dc, "rbbm_int_clear_cmd") \
    REG(W_GPU, 0x000e0, "rbbm_int_0_mask") \
    REG(W_GPU, 0x00108, "rbbm_sp_hyst_cnt") \
    REG(W_GPU, 0x00110, "rbbm_rac_threshold_cnt") \
    REG(W_GPU, 0x002b8, "rbbm_clock_cntl") \
    REG(W_GPU, 0x002c0, "rbbm_clock_cntl_sp0") \
    REG(W_GPU, 0x002d0, "rbbm_clock_cntl2_sp0") \
    REG(W_GPU, 0x002e0, "rbbm_clock_delay_sp0") \
    REG(W_GPU, 0x002f0, "rbbm_clock_hyst_sp0") \
    REG(W_GPU, 0x00300, "rbbm_clock_cntl_tp0") \
    REG(W_GPU, 0x00310, "rbbm_clock_cntl2_tp0") \
    REG(W_GPU, 0x00320, "rbbm_clock_cntl3_tp0") \
    REG(W_GPU, 0x00330, "rbbm_clock_cntl4_tp0") \
    REG(W_GPU, 0x00340, "rbbm_clock_delay_tp0") \
    REG(W_GPU, 0x00350, "rbbm_clock_delay2_tp0") \
    REG(W_GPU, 0x00360, "rbbm_clock_delay3_tp0") \
    REG(W_GPU, 0x00370, "rbbm_clock_delay4_tp0") \
    REG(W_GPU, 0x00380, "rbbm_clock_hyst_tp0") \
    REG(W_GPU, 0x00390, "rbbm_clock_hyst2_tp0") \
    REG(W_GPU, 0x003a0, "rbbm_clock_hyst3_tp0") \
    REG(W_GPU, 0x003b0, "rbbm_clock_hyst4_tp0") \
    REG(W_GPU, 0x003c0, "rbbm_clock_cntl_rb0") \
    REG(W_GPU, 0x003d0, "rbbm_clock_cntl2_rb0") \
    REG(W_GPU, 0x003e0, "rbbm_clock_cntl_ccu0") \
    REG(W_GPU, 0x00400, "rbbm_clock_hyst_rb_ccu0") \
    REG(W_GPU, 0x00410, "rbbm_clock_cntl_rac") \
    REG(W_GPU, 0x00414, "rbbm_clock_cntl2_rac") \
    REG(W_GPU, 0x00418, "rbbm_clock_delay_rac") \
    REG(W_GPU, 0x0041c, "rbbm_clock_hyst_rac") \
    REG(W_GPU, 0x00420, "rbbm_clock_cntl_tse_ras_rbbm") \
    REG(W_GPU, 0x00424, "rbbm_clock_delay_tse_ras_rbbm") \
    REG(W_GPU, 0x00428, "rbbm_clock_hyst_tse_ras_rbbm") \
    REG(W_GPU, 0x0042c, "rbbm_clock_cntl_uche") \
    REG(W_GPU, 0x00430, "rbbm_clock_cntl2_uche") \
    REG(W_GPU, 0x0043c, "rbbm_clock_delay_uche") \
    REG(W_GPU, 0x00440, "rbbm_clock_hyst_uche") \
    REG(W_GPU, 0x00444, "rbbm_clock_mode_vfd") \
    REG(W_GPU, 0x00448, "rbbm_clock_delay_vfd") \
    REG(W_GPU, 0x0044c, "rbbm_clock_hyst_vfd") \
    REG(W_GPU, 0x00450, "rbbm_clock_mode_gpc") \
    REG(W_GPU, 0x00454, "rbbm_clock_delay_gpc") \
    REG(W_GPU, 0x00458, "rbbm_clock_hyst_gpc") \
    REG(W_GPU, 0x00460, "rbbm_clock_cntl_gmu_gx") \
    REG(W_GPU, 0x00464, "rbbm_clock_delay_gmu_gx") \
    REG(W_GPU, 0x00468, "rbbm_clock_hyst_gmu_gx") \
    REG(W_GPU, 0x0046c, "rbbm_clock_mode_hlsq") \
    REG(W_GPU, 0x00470, "rbbm_clock_delay_hlsq") \
    REG(W_GPU, 0x00474, "rbbm_clock_hyst_hlsq") \
    REG(W_GPU, 0x004bc, "rbbm_clock_hyst2_vfd") \
    REG(W_GPU, 0x00804, "rbbm_int_0_status") \
    REG(W_GPU, 0x00840, "rbbm_status") \
    REG(W_GPU, 0x00980, "rbbm_clock_mode_cp") \
    REG(W_GPU, 0x00a10, "rbbm_clock_mode_bv_lrz") \
    REG(W_GPU, 0x00a14, "rbbm_clock_mode_bv_gras") \
    REG(W_GPU, 0x00a18, "rbbm_clock_mode2_gras") \
    REG(W_GPU, 0x00a1c, "rbbm_clock_mode_bv_vfd") \
    REG(W_GPU, 0x00a20, "rbbm_clock_mode_bv_gpc") \
    REG(W_GPU, 0x01400, "rbbm_perfctr_cntl") \
    REG(W_GPU, 0x0142c, "rbbm_perfctr_gpu_busy_masked") \
    REG(W_GPU, 0x014cc, "rbbm_isdb_cnt") \
    REG(W_GPU, 0x014d0, "rbbm_nc_mode_cntl") \
    REG(W_GPU, 0x02000, "cp_rb_base") \
    REG(W_GPU, 0x02004, "cp_rb_base_hi") \
    REG(W_GPU, 0x02008, "cp_rb_cntl") \
    REG(W_GPU, 0x02010, "cp_rb_rptr_addr") \
    REG(W_GPU, 0x02014, "cp_rb_rptr_addr_hi") \
    REG(W_GPU, 0x02018, "cp_rb_rptr") \
    REG(W_GPU, 0x0201c, "cp_rb_wptr") \
    REG(W_GPU, 0x02020, "cp_sqe_cntl") \
    REG(W_GPU, 0x020c0, "cp_sqe_instr_base") \
    REG(W_GPU, 0x020c4, "cp_sqe_instr_base_hi") \
    REG(W_GPU, 0x02110, "cp_apriv_cntl") \
    REG(W_GPU, 0x0213c, "cp_protect_cntl") \
    REG(W_GPU, 0x02140, "cp_protect[0]") \
    REG(W_GPU, 0x02144, "cp_protect[1]") \
    REG(W_GPU, 0x02148, "cp_protect[2]") \
    REG(W_GPU, 0x0214c, "cp_protect[3]") \
    REG(W_GPU, 0x02150, "cp_protect[4]") \
    REG(W_GPU, 0x02154, "cp_protect[5]") \
    REG(W_GPU, 0x02158, "cp_protect[6]") \
    REG(W_GPU, 0x0215c, "cp_protect[7]") \
    REG(W_GPU, 0x02160, "cp_protect[8]") \
    REG(W_GPU, 0x02164, "cp_protect[9]") \
    REG(W_GPU, 0x02168, "cp_protect[10]") \
    REG(W_GPU, 0x0216c, "cp_protect[11]") \
    REG(W_GPU, 0x02170, "cp_protect[12]") \
    REG(W_GPU, 0x02174, "cp_protect[13]") \
    REG(W_GPU, 0x02178, "cp_protect[14]") \
    REG(W_GPU, 0x0217c, "cp_protect[15]") \
    REG(W_GPU, 0x02180, "cp_protect[16]") \
    REG(W_GPU, 0x02184, "cp_protect[17]") \
    REG(W_GPU, 0x02188, "cp_protect[18]") \
    REG(W_GPU, 0x0218c, "cp_protect[19]") \
    REG(W_GPU, 0x02190, "cp_protect[20]") \
    REG(W_GPU, 0x02194, "cp_protect[21]") \
    REG(W_GPU, 0x02198, "cp_protect[22]") \
    REG(W_GPU, 0x0219c, "cp_protect[23]") \
    REG(W_GPU, 0x021a0, "cp_protect[24]") \
    REG(W_GPU, 0x021a4, "cp_protect[25]") \
    REG(W_GPU, 0x021a8, "cp_protect[26]") \
    REG(W_GPU, 0x021ac, "cp_protect[27]") \
    REG(W_GPU, 0x021b0, "cp_protect[28]") \
    REG(W_GPU, 0x021b4, "cp_protect[29]") \
    REG(W_GPU, 0x021b8, "cp_protect[30]") \
    REG(W_GPU, 0x021bc, "cp_protect[31]") \
    REG(W_GPU, 0x021c0, "unnamed") \
    REG(W_GPU, 0x021c4, "unnamed") \
    REG(W_GPU, 0x021c8, "unnamed") \
    REG(W_GPU, 0x021cc, "unnamed") \
    REG(W_GPU, 0x021d0, "unnamed") \
    REG(W_GPU, 0x021d4, "unnamed") \
    REG(W_GPU, 0x021d8, "unnamed") \
    REG(W_GPU, 0x021dc, "unnamed") \
    REG(W_GPU, 0x021e0, "unnamed") \
    REG(W_GPU, 0x021e4, "unnamed") \
    REG(W_GPU, 0x021e8, "unnamed") \
    REG(W_GPU, 0x021ec, "unnamed") \
    REG(W_GPU, 0x021f0, "unnamed") \
    REG(W_GPU, 0x021fc, "unnamed") \
    REG(W_GPU, 0x02280, "cp_context_switch_cntl") \
    REG(W_GPU, 0x02284, "cp_context_switch_smmu_info") \
    REG(W_GPU, 0x02288, "cp_context_switch_smmu_info_hi") \
    REG(W_GPU, 0x0228c, "cp_context_switch_priv_non_secure_restore_addr") \
    REG(W_GPU, 0x02290, "cp_context_switch_priv_non_secure_restore_addr_hi") \
    REG(W_GPU, 0x02340, "cp_perfctr_cp_sel[0]") \
    REG(W_GPU, 0x02634, "cp_ahb_cntl") \
    REG(W_GPU, 0x02800, "cp_aperture_cntl_host") \
    REG(W_GPU, 0x02a60, "cp_bv_rb_rptr_addr") \
    REG(W_GPU, 0x02a64, "cp_bv_rb_rptr_addr_hi") \
    REG(W_GPU, 0x02b40, "cp_bv_apriv_cntl") \
    REG(W_GPU, 0x02cc4, "cp_lpac_apriv_cntl") \
    REG(W_GPU, 0x03804, "uche_mode_cntl") \
    REG(W_GPU, 0x0381c, "uche_write_thru_base") \
    REG(W_GPU, 0x03820, "uche_write_thru_base_hi") \
    REG(W_GPU, 0x03824, "uche_trap_base") \
    REG(W_GPU, 0x03828, "uche_trap_base_hi") \
    REG(W_GPU, 0x0382c, "uche_gmem_range_min") \
    REG(W_GPU, 0x03830, "uche_gmem_range_min_hi") \
    REG(W_GPU, 0x03834, "uche_gmem_range_max") \
    REG(W_GPU, 0x03838, "uche_gmem_range_max_hi") \
    REG(W_GPU, 0x0385c, "uche_cache_ways") \
    REG(W_GPU, 0x03864, "uche_client_pf") \
    REG(W_GPU, 0x038e8, "uche_gbif_gx_config") \
    REG(W_GPU, 0x038f0, "uche_cmdq_config") \
    REG(W_GPU, 0x0f004, "gbif_scache_cntl0") \
    REG(W_GPU, 0x0f008, "gbif_scache_cntl1") \
    REG(W_GPU, 0x0f00c, "gbif_qsb_side0") \
    REG(W_GPU, 0x0f010, "gbif_qsb_side1") \
    REG(W_GPU, 0x0f014, "gbif_qsb_side2") \
    REG(W_GPU, 0x0f018, "gbif_qsb_side3") \
    REG(W_GPU, 0x0f114, "gbif_halt") \
    REG(W_GPU, 0x21808, "gras_nc_mode_cntl") \
    REG(W_GPU, 0x23820, "rb_nc_mode_cntl") \
    REG(W_GPU, 0x238a0, "rb_cmp_dbg_eco_cntl") \
    REG(W_GPU, 0x23940, "rb_context_switch_gmem_save_restore_enable") \
    REG(W_GPU, 0x2b808, "sp_nc_mode_cntl") \
    REG(W_GPU, 0x2d810, "tpl1_nc_mode_cntl") \
    REG(W_GPU, 0x2d820, "tpl1_bicubic_weights_table[0]") \
    REG(W_GPU, 0x2d824, "tpl1_bicubic_weights_table[1]") \
    REG(W_GPU, 0x2d828, "tpl1_bicubic_weights_table[2]") \
    REG(W_GPU, 0x2d82c, "tpl1_bicubic_weights_table[3]") \
    REG(W_GPU, 0x2d830, "tpl1_bicubic_weights_table[4]") \
    REG(W_GPU, 0x3e000, "rbbm_secvid_tsb_trusted_base") \
    REG(W_GPU, 0x3e004, "rbbm_secvid_tsb_trusted_base_hi") \
    REG(W_GPU, 0x3e008, "rbbm_secvid_tsb_trusted_size") \
    REG(W_GPU, 0x3e00c, "rbbm_secvid_tsb_cntl") \
    REG(W_GPUCC, 0x01000, "gpucc_0x1000") \
    REG(W_GPUCC, 0x01004, "gpucc_0x1004") \
    REG(W_GPUCC, 0x01014, "gpucc_0x1014") \
    REG(W_GPUCC, 0x01018, "gpucc_0x1018") \
    REG(W_GPUCC, 0x07000, "gpucc_0x7000") \
    REG(W_GPUCC, 0x0905c, "gpucc_0x905c") \
    REG(W_GPUCC, 0x09108, "gpucc_0x9108") \
    REG(W_GPUCC, 0x0911c, "gpucc_0x911c") \
    REG(W_GPUCC, 0x09144, "gpucc_0x9144") \
    REG(W_GPUCC, 0x09318, "gpucc_0x9318") \
    REG(W_GPUCC, 0x0931c, "gpucc_0x931c") \
    REG(W_GPUCC, 0x093ec, "gpucc_0x93ec") \
    REG(W_GPUCC, 0x093f0, "gpucc_0x93f0") \
    REG(W_GPUCC, 0x09504, "gpucc_0x9504") \
    REG(W_GPUCC, 0x00000, "gpucc_0x0000") \
    REG(W_GPUCC, 0x00004, "gpucc_0x0004") \
    REG(W_GPUCC, 0x00008, "gpucc_0x0008") \
    REG(W_GPUCC, 0x00010, "gpucc_0x0010") \
    REG(W_GPUCC, 0x00014, "gpucc_0x0014") \
    REG(W_GPUCC, 0x00018, "gpucc_0x0018") \
    REG(W_GPUCC, 0x00030, "gpucc_0x0030") \
    REG(W_GPUCC, 0x01010, "gpucc_0x1010") \
    REG(W_GPUCC, 0x01020, "gpucc_0x1020") \
    REG(W_GPUCC, 0x01024, "gpucc_0x1024") \
    REG(W_GPUCC, 0x01028, "gpucc_0x1028") \
    REG(W_GPUCC, 0x0101c, "gpucc_0x101c") \
    REG(W_GPUCC, 0x01030, "gpucc_0x1030") \
    REG(W_GPUCC, 0x01034, "gpucc_0x1034") \
    REG(W_GPUCC, 0x01038, "gpucc_0x1038") \
    REG(W_GPUCC, 0x0900c, "gpucc_0x900c") \
    REG(W_GPUCC, 0x09060, "gpucc_0x9060") \
    REG(W_GPUCC, 0x0913c, "gpucc_0x913c") \
    REG(W_GPUCC, 0x09148, "gpucc_0x9148") \
    REG(W_GPUCC, 0x0953c, "gpucc_0x953c") \
    REG(W_PDC, 0x04500, "gpu_enable_pdc") \
    REG(W_PDC, 0x04520, "gpu_seq_start_addr") \
    REG(W_RSCC, 0x00010, "gpu_rscc_rsc_status0_drv0") \
    REG(W_RSCC, 0x00020, "rscc_pdc_seq_start_addr") \
    REG(W_RSCC, 0x00024, "rscc_pdc_match_value_lo") \
    REG(W_RSCC, 0x00028, "rscc_pdc_match_value_hi") \
    REG(W_RSCC, 0x0002c, "rscc_pdc_slave_id_drv0") \
    REG(W_RSCC, 0x00034, "rscc_hidden_tcs_cmd0_addr") \
    REG(W_RSCC, 0x00038, "rscc_hidden_tcs_cmd0_data") \
    REG(W_RSCC, 0x0003c, "rscc_0x003c") \
    REG(W_RSCC, 0x00040, "rscc_0x0040") \
    REG(W_RSCC, 0x00044, "rscc_0x0044") \
    REG(W_RSCC, 0x00048, "rscc_0x0048") \
    REG(W_RSCC, 0x00400, "rscc_override_start_addr") \
    REG(W_RSCC, 0x00550, "rscc_seq_mem_0_drv0_a740") \
    REG(W_RSCC, 0x00554, "rscc_0x0554") \
    REG(W_RSCC, 0x00558, "rscc_0x0558") \
    REG(W_RSCC, 0x0055c, "rscc_0x055c") \
    REG(W_RSCC, 0x00560, "rscc_0x0560") \
    REG(W_SMMU, 0x00000, "scr0") \
    REG(W_SMMU, 0x00010, "sacr") \
    REG(W_SMMU, 0x00020, "idr0") \
    REG(W_SMMU, 0x00024, "idr1") \
    REG(W_SMMU, 0x00028, "idr2") \
    REG(W_SMMU, 0x0003c, "idr7") \
    REG(W_SMMU, 0x00048, "sgfsr") \
    REG(W_SMMU, 0x00800, "smr0") \
    REG(W_SMMU, 0x00804, "smr1") \
    REG(W_SMMU, 0x00808, "smr2") \
    REG(W_SMMU, 0x0080c, "smr3") \
    REG(W_SMMU, 0x00c00, "s2cr0") \
    REG(W_SMMU, 0x00c04, "s2cr1") \
    REG(W_SMMU, 0x00c08, "s2cr2") \
    REG(W_SMMU, 0x00c0c, "s2cr3") \
    REG(W_SMMU, 0x01000, "cbar0") \
    REG(W_SMMU, 0x01004, "cbar1") \
    REG(W_SMMU, 0x01800, "cba2r0") \
    REG(W_SMMU, 0x01804, "cba2r1") \
    REG(W_SMMU, 0x20000, "cb0_sctlr") \
    REG(W_SMMU, 0x20004, "cb0_actlr") \
    REG(W_SMMU, 0x20010, "cb0_tcr2") \
    REG(W_SMMU, 0x20020, "cb0_ttbr0") \
    REG(W_SMMU, 0x20024, "cb0_ttbr0_hi") \
    REG(W_SMMU, 0x20028, "cb0_ttbr1") \
    REG(W_SMMU, 0x2002c, "cb0_ttbr1_hi") \
    REG(W_SMMU, 0x20030, "cb0_tcr") \
    REG(W_SMMU, 0x20038, "cb0_mair0") \
    REG(W_SMMU, 0x2003c, "cb0_mair1") \
    REG(W_SMMU, 0x20058, "cb0_fsr") \
    REG(W_SMMU, 0x20060, "cb0_far") \
    REG(W_SMMU, 0x20064, "cb0_far_hi") \
    REG(W_SMMU, 0x21000, "cb1_sctlr") \
    REG(W_SMMU, 0x21004, "cb1_actlr") \
    REG(W_SMMU, 0x21010, "cb1_tcr2") \
    REG(W_SMMU, 0x21020, "cb1_ttbr0") \
    REG(W_SMMU, 0x21024, "cb1_ttbr0_hi") \
    REG(W_SMMU, 0x21028, "cb1_ttbr1") \
    REG(W_SMMU, 0x2102c, "cb1_ttbr1_hi") \
    REG(W_SMMU, 0x21030, "cb1_tcr") \
    REG(W_SMMU, 0x21038, "cb1_mair0") \
    REG(W_SMMU, 0x2103c, "cb1_mair1") \
    REG(W_SMMU, 0x21058, "cb1_fsr") \
    /* end */

// the nodes and the reg entries each window comes from
static const struct {
    const char *compatible;
    int index;
    int window;
} sSources[] = {
    { "qcom,adreno-43050c01", 0, W_GPU },
    { "qcom,adreno-gmu-x185.1", 0, W_GMU },
    { "qcom,adreno-gmu-x185.1", 1, W_RSCC },
    { "qcom,adreno-gmu-x185.1", 2, W_PDC },
    { "qcom,adreno-smmu", 0, W_SMMU },
    { "qcom,x1e80100-gpucc", 0, W_GPUCC },
    { "qcom,x1e80100-gcc", 0, W_GCC },
};

struct window {
    uint64_t phys, size;
    volatile uint8_t *va;
    bool found;
    const char *skip;   // why it is not read, NULL to read it
};
static struct window sWin[W_COUNT];
static int sMem = -1;

static int
read_file(const char *path, void *buf, size_t max)
{
    int fd = open(path, O_RDONLY);
    ssize_t n;

    if (fd < 0)
        return (-1);
    n = read(fd, buf, max);
    close(fd);
    return ((int)n);
}

static uint32_t
be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]);
}

static int
parent_cells(const char *node, const char *prop, int def)
{
    char path[4096], copy[4096];
    uint8_t v[4];

    snprintf(copy, sizeof(copy), "%s", node);
    snprintf(path, sizeof(path), "%s/%s", dirname(copy), prop);
    return (read_file(path, v, 4) == 4 ? (int)be32(v) : def);
}

static bool
compatible_with(const char *node, const char *want)
{
    char path[4096], buf[1024];
    int n;

    snprintf(path, sizeof(path), "%s/compatible", node);
    if ((n = read_file(path, buf, sizeof(buf) - 1)) <= 0)
        return (false);
    buf[n] = 0;
    for (char *s = buf; s < buf + n; s += strlen(s) + 1)
        if (strcmp(s, want) == 0)
            return (true);
    return (false);
}

static void
take_reg(const char *node, int index, int window)
{
    char path[4096];
    uint8_t reg[256];
    int ac = parent_cells(node, "#address-cells", 2), sc = parent_cells(node, "#size-cells", 1);
    int n, stride = (ac + sc) * 4;
    uint64_t addr = 0, size = 0;

    snprintf(path, sizeof(path), "%s/reg", node);
    n = read_file(path, reg, sizeof(reg));
    if (n < (index + 1) * stride)
        return;
    for (int i = 0; i < ac; i++)
        addr = addr << 32 | be32(reg + index * stride + i * 4);
    for (int i = 0; i < sc; i++)
        size = size << 32 | be32(reg + index * stride + ac * 4 + i * 4);
    if (sWin[window].found) {
        fprintf(stderr, "x1e-capture: a second %s node at %s, the first one is used\n",
            sNames[window], node);
        return;
    }
    sWin[window].phys = addr;
    sWin[window].size = size;
    sWin[window].found = true;
}

static int
visit(const char *path, const struct stat *st, int type, struct FTW *ftw)
{
    (void)st;
    (void)ftw;
    if (type != FTW_D)
        return (0);
    for (size_t i = 0; i < sizeof(sSources) / sizeof(sSources[0]); i++)
        if (compatible_with(path, sSources[i].compatible))
            take_reg(path, sSources[i].index, sSources[i].window);
    return (0);
}

static volatile uint8_t *
map(uint64_t phys, uint64_t size)
{
    long pg = sysconf(_SC_PAGESIZE);
    uint64_t base = phys & ~(uint64_t)(pg - 1);
    size_t len = (size_t)(phys - base + size + pg - 1) & ~(size_t)(pg - 1);
    void *p = mmap(NULL, len, PROT_READ, MAP_SHARED, sMem, (off_t)base);

    if (p == MAP_FAILED) {
        fprintf(stderr, "x1e-capture: mmap 0x%llx: %s\n", (unsigned long long)phys, strerror(errno));
        return (NULL);
    }
    return ((volatile uint8_t *)p + (phys - base));
}

static uint32_t
rd(int w, uint32_t off)
{
    return (*(volatile uint32_t *)(sWin[w].va + off));
}

static bool
runtime_held_on(void)
{
    char path[256], buf[16] = { 0 };

    snprintf(path, sizeof(path), "/sys/bus/platform/devices/%llx.gpu/power/control",
        (unsigned long long)sWin[W_GPU].phys);
    return (read_file(path, buf, sizeof(buf) - 1) >= 2 && strncmp(buf, "on", 2) == 0);
}

// why window w must not be read now, or NULL when it is safe
static const char *
power_check(int w, bool gx)
{
    if (w == W_GPUCC || w == W_GCC)
        return (NULL);
    if (w == W_GPU && !gx)
        return ("gx not asked for");
    if (!runtime_held_on())
        return ("gpu power/control is not on");
    if (sWin[W_GPUCC].va == NULL || (rd(W_GPUCC, GPUCC_CX_GDSC) & GPUCC_CX_GDSC_PWR_ON) == 0)
        return ("cx gdsc off");
    if (w != W_GPU)
        return (NULL);
    if ((rd(W_GPUCC, GPUCC_GX_GDSC) & GPUCC_CX_GDSC_PWR_ON) == 0)
        return ("gx gdsc off");
    if (sWin[W_GMU].va == NULL || (rd(W_GMU, GMU_GX_STATUS) & GMU_GX_OFF_BITS) != 0)
        return ("gmu reports gx off");
    return (NULL);
}

int
main(int argc, char **argv)
{
    bool gx = false;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--gx") == 0)
            gx = true;
        else {
            fprintf(stderr, "usage: x1e-capture [--gx]\n");
            return (2);
        }
    }

    if (nftw(DT_ROOT, visit, 32, FTW_PHYS) != 0) {
        fprintf(stderr, "x1e-capture: cannot walk %s\n", DT_ROOT);
        return (1);
    }
    if ((sMem = open("/dev/mem", O_RDONLY | O_SYNC)) < 0) {
        fprintf(stderr, "x1e-capture: /dev/mem: %s (root, and device memory allowed?)\n",
            strerror(errno));
        return (1);
    }
    for (int w = 0; w < W_COUNT; w++) {
        if (!sWin[w].found) {
            sWin[w].skip = "no node";
            continue;
        }
        if ((sWin[w].va = map(sWin[w].phys, sWin[w].size)) == NULL)
            sWin[w].skip = "not mapped";
        fprintf(stderr, "x1e-capture: %s at 0x%llx +0x%llx\n", sNames[w],
            (unsigned long long)sWin[w].phys, (unsigned long long)sWin[w].size);
    }

    int last = -1;
    const char *why = NULL, *told = NULL;

    // the power state is checked again before every read, the gx side can collapse at any time
#define CAPTURE(w, off, name) \
    why = sWin[w].skip != NULL ? sWin[w].skip : power_check(w, gx); \
    if ((w) != last || why != told) { \
        if (why != NULL) \
            fprintf(stderr, "x1e-capture: %s skipped from 0x%05x: %s\n", sNames[w], \
                (unsigned)(off), why); \
        last = (w); \
        told = why; \
    } \
    if (why != NULL || (off) + 4 > sWin[w].size) \
        printf("%s 0x%05x skipped %s (%s)\n", sNames[w], (unsigned)(off), name, \
            why != NULL ? why : "outside the node's reg"); \
    else \
        printf("%s 0x%05x 0x%08x %s\n", sNames[w], (unsigned)(off), rd(w, off), name);
    X1E_REGS(CAPTURE)
#undef CAPTURE
    return (0);
}
