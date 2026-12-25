Adreno X1-85 on X1E80100, bring-up spec, version 1


What this is

This spec describes what is known about taking the Adreno X1-85 in the Qualcomm Snapdragon X Elite (X1E80100, as in the Lenovo Yoga Slim 7x, model 83ED) from power off to executing command buffers, for the PDDRMmsm kernel extension. The GPU is an a7xx part (gen70500, chip id 0x43050c01).

Status on 23 December 2026, version 1 with fix round 1: written from black-box captures on one Yoga Slim 7x ("methuss") with the Linux msm driver used as test equipment, and from the allowed sources below. PDDRMmsm implements this spec on the Yoga in pd_msm_a7xx.c, pd_msm_a7xx_gmu.c, pd_msm_gpucc_x1e.c and pd_msm_smmu500.c: power, GMU boot and HFI, CP start, the zap shader, the power-up register list, submits, fences and interrupts. Argon composites on this GPU. The format follows a690-sc8280xp-bringup.md. Where the a7xx part differs from the a690, the text says so. Section 12 lists what is still open and the capture that would close each item.

This spec describes behaviour and values. It contains no driver code. It contains no microcode: every word that is part of a four-word run of the SQE, GMU or zap firmware was removed from the captures before they were read, and such places say "removed".

Every value cites its source with one of these tags:

- [OBS <run> <capture> <time>] is a black-box capture on methuss, described in section 11. <run> is stock, run1, run2, run3, run4, run5, run6, run7, run8, run9 or run10. <time> is the trace timestamp in seconds (trace_clock mono) of that boot. Register names come from the Mesa XML, applied by address. The Linux symbol names in the raw traces were removed on methuss before anything was copied or read.
- [DEV] is Mesa's src/freedreno/common/freedreno_devices.py (MIT).
- [XML a6xx.xml], [XML a6xx_gmu.xml] and [XML pm4] are the freedreno register database in Mesa's src/freedreno/registers/adreno/ (MIT), Mesa commit f725b21c8d5c. Names are those of the A7XX variant. [XML pm4] is adreno_pm4.xml.
- [CRASHDEC] is Mesa's src/freedreno/decode/crashdec*.c (MIT). crashdec-hfi.c holds the HFI table, queue and message layouts that Mesa knows.
- [UAPI] is Mesa's include/drm-uapi/msm_drm.h (MIT), as in msm-uapi.md.
- [DT] is the mainline device tree for the X1E80100 (hamoa.dtsi, first line "(GPL-2.0-only OR BSD-2-Clause)", checked before it was read) and the binding headers (BSD-3-Clause, checked). [DT live] was read from /proc/device-tree on methuss.
- [WHENCE] is linux-firmware's WHENCE file, for names and licences only.
- [ARM-SMMU] is the ARM System MMU architecture specification, version 2. The SMMU-500 implements it.
- [OBSD] is OpenBSD's sys/dev/fdt/qcscm.c and qcpas.c (ISC), for the secure call convention and PAS command numbers.
- [CALC] is arithmetic on cited values, done in this spec.


1. Identity [DEV, UAPI, OBS stock msmparams]

Mesa's device table entry [DEV]:

    GPUId(chip_id=0xffff43050c01, name="Adreno X1-85")
    generation        CHIP.A7XX, with the a7xx_base and a7xx_gen2 property sets
    gmem              3 MB (0x300000)
    num_ccu           6
    num_vsc_pipes     32
    highest_bank_bit  16
    tile_align_w/h    96 / 32
    tile_max_w/h      2016 / 2032

The kernel reports [OBS stock msmparams]:

    MSM_PARAM_GPU_ID          0
    MSM_PARAM_CHIP_ID         0x0000000743050c01
    MSM_PARAM_GMEM_SIZE       0x300000
    MSM_PARAM_GMEM_BASE       0
    MSM_PARAM_HIGHEST_BANK_BIT 17   (Mesa's table says 16, the kernel value wins for uapi)

GPU_ID 0 means "use CHIP_ID". Mesa matches the value 0xffff43050c01, where 0xffff is a wildcard for the upper bits [DEV]. The kernel reports 0x7 in bits 35:32 [OBS stock msmparams]. The meaning of that 0x7 is not in the allowed sources. This unit's speed bin allows the OPPs up to 1250 MHz (section 2), and MSM_PARAM_MAX_FREQ is 1250000000 [OBS stock msmparams].

The GMU firmware reports version 4.3.17 (GMU_CORE_FW_VERSION 0x40030011) [OBS run1 cold 102.4756, stock dmesg "Loaded GMU firmware v4.3.17"]. Mesa 26.3.1 drives it as "Adreno X1-85" [OBS run1 cold kmscube.txt].


2. Resources from the device tree [DT, DT live]

gpu@3d00000, compatible "qcom,adreno-43050c01", "qcom,adreno" [DT live]:

    reg "kgsl_3d0_reg_memory"   0x03d00000 size 0x40000
        "cx_mem"                0x03d9e000 size 0x1000
        "cx_dbgc"               0x03d61000 size 0x800
    interrupts                  SPI 300, level high
    iommus                      <&adreno_smmu 0 0>, <&adreno_smmu 1 0>
    interconnects               gem_noc MASTER_GFX3D (4) to mc_virt SLAVE_EBI1 (1), name "gfx-mem"
    nvmem-cells                 speed_bin: a cell of efuse@221c8000 with reg <0x119 0x2>
                                and bits <7 8> (8 bits, starting at bit 7 of byte 0x119)
    zap-shader                  memory-region gpu-microcode@8d9fe000 size 0x2000, no-map
                                firmware-name "qcom/x1e80100/LENOVO/83ED/qcdxkmsuc8380.mbn"

Do not read the speed bin fuse through the efuse window from a running system. On methuss a read of qfprom at the speed bin offset reset the machine [OBS stock]. On the 83ED, use supported-hw bit 2 (mask 0x04): it is the bin that Linux chose on this unit, and it gives the 11 levels of the PERF_TABLE in 5.6 [OBS run2 hfi-words.txt, CALC]. When the bin is not known, use bit 4 (mask 0x10): it allows only 300 to 687 MHz, the lowest top frequency of all the bits [CALC from the table]. Bits 0 and 1 allow 1375 and 1500 MHz, which this unit does not run.

GPU OPP table [DT live]. Frequency in Hz, RPMh level, peak bandwidth in kB/s, supported-hw mask, ACD level:

    300000000   0x038  0x209a8f  0x1f  0xc02b5ffd
    390000000   0x040  0x2dc6c0  0x1f  0xc0285ffd
    550000000   0x080  0x5caf6b  0x1f  0xc0285ffd
    687000000   0x0c0  0x7cb163  0x0f  0x882e5ffd
    687000000   0x0c0  0xfbc520  0x10  0x882e5ffd
    744000000   0x0e0  0xa3140c  0x0f  0x882e5ffd
    800000000   0x100  0xbdf5c3  0x0f  0xa82c5ffd
    925000000   0x140  0xdbb3e6  0x0f  0xa82b5ffd
    1000000000  0x180  0xdbb3e6  0x0f  0xa82b5ffd
    1100000000  0x1a0  0xdbb3e6  0x07  0xa82a5ffd
    1100000000  0x1a0  0xfbc520  0x08  0xa82a5ffd
    1175000000  0x1b0  0xdbb3e6  0x07  0xa82a5ffd
    1250000000  0x1c0  0xfbc520  0x07  0xa82a5ffd
    1375000000  0x1c4  0xfbc520  0x03  0xa82a5ffd
    1500000000  0x1c8  0xfbc520  0x03  0xa82a5ffd

The HFI performance table that Linux sent (5.6) has the 11 levels from 300 MHz to 1250 MHz. That selects supported-hw bit 2 (mask 0x04) [CALC from the table and 5.6].

gmu@3d6a000, compatible "qcom,adreno-gmu-x185.1", "qcom,adreno-gmu" [DT live]:

    reg "gmu"        0x03d6a000 size 0x35000
        "rscc"       0x03d50000 size 0x10000
        "gmu_pdc"    0x0b280000 size 0x10000
    interrupts       SPI 304 "hfi", SPI 305 "gmu"
    iommus           <&adreno_smmu 5 0>
    clocks           ahb = GPU_CC_AHB_CLK (0), gmu = GPU_CC_CX_GMU_CLK (4), cxo = GPU_CC_CXO_CLK (6),
                     axi = GCC_DDRSS_GPU_AXI_CLK (36), memnoc = GCC_GPU_MEMNOC_GFX_CLK (55),
                     hub = GPU_CC_HUB_CX_INT_CLK (17), demet = GPU_CC_DEMET_CLK (7)
    power-domains    cx = GPU_CX_GDSC (0), gx = GPU_GX_GDSC (1) of gpucc
    qcom,qmp         the AOSS QMP node (no AOSS message was captured, 12 item 14)
    operating points 220 MHz at RPMh level 64, 550 MHz at RPMh level 128

clock-controller@3d90000, compatible "qcom,x1e80100-gpucc", size 0xa000. Parents: bi_tcxo_div2, GCC_GPU_GPLL0_CPH_CLK_SRC (53), GCC_GPU_GPLL0_DIV_CPH_CLK_SRC (54) [DT live].

iommu@3da0000, compatible "qcom,x1e80100-smmu-500", "qcom,adreno-smmu", "qcom,smmu-500", "arm,mmu-500" [DT live]:

    reg                 0x03da0000 size 0x40000
    #global-interrupts  1 (SPI 674), then 24 context interrupts: SPI 678 to 688, 422, 476, 574 to 577,
                        660, 662, 665 to 667, 669, 670, 700
    clocks              hlos = GPU_CC_HLOS1_VOTE_GPU_SMMU_CLK (14), bus = GCC_GPU_MEMNOC_GFX_CLK (55),
                        iface = GCC_GPU_SNOC_DVM_GFX_CLK (56), ahb = GPU_CC_AHB_CLK (0)
    power-domains       gpucc GPU_CX_GDSC
    dma-coherent

Find the GPU SMMU by "qcom,adreno-smmu". The SoC also has an application SMMU at 0x15000000 that carries the same "qcom,x1e80100-smmu-500" string [OBS run2 regs-before.err].

The RPMh arc levels the platform lists for the GPU rails are 0, 16, 64, 128, 192, 224, 256, 320, 384, 416 [OBS stock dmesg].


3. Register address spaces [XML a6xx.xml, XML a6xx_gmu.xml, CALC, OBS]

    window      base        size      notes
    gpu         0x03d00000  0x40000   word N of a6xx.xml (A7XX) is at 0x03d00000 + 4N
    cx_dbgc     0x03d61000  0x800
    rscc        0x03d50000  0x10000   RSCC registers by byte offset (5.2)
    gmu         0x03d6a000  0x35000   word N of a6xx_gmu.xml is at 0x03d00000 + 4N, the same base as the
                                      gpu window. The gmu window starts at word 0x1a800
    gpucc       0x03d90000  0xa000    clock controller, by byte offset (section 4)
    cx_mem      0x03d9e000  0x1000
    smmu        0x03da0000  0x40000   SMMU-500, GR0 at +0, GR1 at +0x1000, context banks at +0x20000
    gmu_pdc     0x0b280000  0x10000   PDC, by byte offset (5.2)
    gcc         0x00100000  0x200000  only the GPU branch registers in section 4

The "GMU word, CPU address" rule was confirmed for every GMU register in the traces: for example GMU_CM3_SYSRESET is word 0x1f800 and was written at 0x03d7e000 [OBS run1 cold 102.4757], GMU_AO_HOST_INTERRUPT_MASK is word 0x23b06 at 0x03d8ec18 [OBS run1 cold 102.4756].


4. Clocks and power domains [OBS run1 cold, OBS run1 attempt1-gpucc, OBS run2, DT]

4.1 Ownership

Linux programs gpucc itself (PLLs, RCGs, branches and the CX GDSC). The GX GDSC is owned by the GMU: Linux never writes it during a normal power-up or power-down. Linux writes it only on the forced shutdown path (4.6). The GPU core clock is set by the GMU through HFI (5.6), never by the host [OBS run1 cold, no gpucc write for a GX clock].

The registers below are named by gpucc offset. The clock name next to each access is the one the clock tracepoint printed [OBS run1 cold]. Where the binding header has the clock, its name is the upper-case form (gpu_cc_hlos1_vote_gpu_smmu_clk is GPU_CC_HLOS1_VOTE_GPU_SMMU_CLK, 14) [DT].

4.2 gpucc probe (once per boot) [OBS run1 attempt1-gpucc 54.611]

PLL0 (gpucc+0x0000) configuration:

    W +0x04 = 0x00000029
    W +0x08 = 0x0000a000
    W +0x14 = 0x08240800
    W +0x18 = 0x05008001
    W +0x10 = 0x02000000
    R +0x00
    W +0x30 = 0
    W +0x00 = 0x00000004

PLL1 (gpucc+0x1000) configuration:

    R +0x1000 = 0x100, R +0x1004 = 0
    W +0x1010 = 0x00440016
    W +0x1014 = 0x0000eaaa
    W +0x1020 = 0x20485699
    W +0x1024 = 0x00182261
    W +0x1028 = 0x82aa299c
    W +0x101c = 0x00000005
    W +0x1030 = 0x00000003
    W +0x1034 = 0x00009000
    W +0x1038 = 0x00000034
    W +0x1004 = 0
    W +0x1000 = 0x00000104

Reads at probe: +0x93a4 = 1, CX GDSC +0x9108 = 0x0022f801 (off), +0x953c, GX GDSC +0x905c = 0x0022f801, +0x9060 = 0x04088000. The gmu_clk_src RCG (CMD +0x9318, CFG +0x931c) is parked: W CMD 0x80000002, W CFG 0, W CMD 0x13 (update), then 0.

While the GPU ran, PLL0 read: +0x00 0xc0000007, +0x04 0x82, +0x08 0x3555, +0x14 0x08200920 [OBS run2 regs-cx-busy.txt]. Those differ from the probe writes, so something other than the host (the GMU or the hardware) changes PLL0 while the GPU runs. PLL0 feeds the GX side, which the GMU owns.

4.3 CX power on (each GPU resume) [OBS run1 cold 102.2255, OBS run1 cold 108.748947, OBS run2 612.854680, OBS run4 60.071948 to 60.073234]

    1. R gpucc+0x9108 = 0x0022f801. W gpucc+0x9108 = 0x0022f800 (bit 0 cleared: CX GDSC on request)
    2. poll gpucc+0x953c until bit 31 is set. Values seen: 0x00089ff6, 0x08889ffc, 0xb8889fe0 (about 10 us)
    3. R gpucc+0x9108 = 0xf822f800 (bit 31 set: CX GDSC on)
    4. gpu_cc_hlos1_vote_gpu_smmu_clk: W gpucc+0x7000 = 0x80000001, reads back 0x1
    5. gcc_gpu_memnoc_gfx_clk: W gcc+0x71010 = 0x3 (from 0x2)
    6. gcc_gpu_snoc_dvm_gfx_clk: W gcc+0x71018 = 0x82000001
    7. gpu_cc_ahb_clk: R gpucc+0x911c = 0, W gpucc+0x911c = 0x1, reads back 0

After step 7 the SMMU is reset (6.2). The CX GDSC check that x1e-capture uses is gpucc+0x9108 bit 31.

These steps run when the SMMU (3da0000.iommu) resumes, before the GPU device resumes [OBS run4 rpm events]. The GPLL0 vote at gcc+0x52000 is not part of this step. It is made later, in 4.4 step 2a. An earlier version of this list had it here.

gpucc+0x911c read 0 at every access in all runs: before and directly after the write of 1, while the GMU ran, and in the x1e-capture read with the GPU held on [OBS run1 cold 102.225564 to 102.225568, run4 59.604999 to 63.705919, run4 regs-cx.txt]. So 0 at this address is normal on Linux too. Make the write and do not wait for a read-back.

At this step gpu_cc_hub_clk_src still runs from the XO (19.2 MHz, CFG gpucc+0x93f0 reads 0), so gpu_cc_ahb_clk runs at 19.2 MHz until 4.4 step 3 moves it to 200 MHz [OBS run4 clk-before.txt, 60.073532].

4.4 Clocks before the GMU starts [OBS run1 cold 102.4751, OBS run2 612.856052, OBS run4 60.073375 to 60.073659]

    1. gpu_cc_pll1 set to 440000097 Hz: R +0x1010 = 0x00440016, W +0x1014 = 0x0000eaab,
       then +0x1000: W 0x4004 (from 0x4), reads 0x6004, W 0x2004, then 0x104 at the end
    2. gpu_cc_gmu_clk_src parent set to PLL1, rate 220 MHz (a clock framework event, the register
       writes for it are step 5)
    2a. gcc_gpu_gpll0_cph_clk_src on: R gcc+0x52000 = 0x00f0657b, W gcc+0x52000 = 0x00f0e57b (bit 15 only).
        A driver does not set bit 20 here, it sets bit 20 later in step 6a if it is clear.
        Then gpu_cc_hub_clk_src gets gcc_gpu_gpll0_cph_clk_src as its parent [OBS run4 60.073516 to
        60.073530, run1 cold 102.475270 to 102.475274]
    3. gpu_cc_hub_clk_src: W CFG gpucc+0x93f0 = 0x505, W CMD gpucc+0x93ec = 0x11, reads 0 (200 MHz)
    4. PLL1 enable: W +0x1004 = 1, wait for +0x1000 bits 0xc0000004, W +0x1018 = 7, W +0x1000 = 0xc0000005
       (reads back 0xe0000005 while running [OBS run2 regs-cx-busy.txt])
    5. gmu_clk_src RCG: W CFG gpucc+0x931c = 0x303, CMD update
    6. branches on: gpu_cc_cx_gmu_clk +0x913c (reads 0x2001), gpu_cc_cxo_clk +0x9144 (1),
       gcc_ddrss_gpu_axi_clk gcc+0x7115c (0x300003), gpu_cc_hub_cx_int_clk +0x9148 (1),
       gpu_cc_demet_clk +0x900c (1). Linux writes a branch only when its enable bit 0 is clear.
       After a normal power off (4.5) bits 0 are clear, and the resume writes
       W gpucc+0x9144 = 0x80000001 and W gcc+0x7115c = 0x00300003 [OBS run5 69.560966, 69.560972].
       At the first start after boot the boot firmware had left bit 0 set, so there was no write
    6a. gcc+0x52000 bit 20 set after all step 6 branches are on and before the first GMU window
        access. Under Linux it is already set from boot (step 2a, 4.10), so this writes nothing.
        A driver writes it only if it is clear, and never clears it to set it again
    7. interconnect vote on the "gfx-mem" path (GPU to DDR): avg 0, peak 16500000 kB/s on all four
       nodes of the path (qnm_gpu, qns_llcc, llcc_mc, ebi) [OBS run1 cold 102.475442 to 102.475455].
       16500000 kB/s is 0xfbc520, the top OPP peak bandwidth of section 2 [CALC]. At power off the
       vote goes back to avg 0, peak 0 [OBS run1 cold 102.604585 to 102.604598]. The aggregate on
       those nodes stayed at 2147483647 throughout, so another client (the display) held the bus at
       its maximum and this vote changed nothing that the trace can show [OBS run1 cold icc_set_bw
       agg_peak]. The GMU OPP vote (CX level 64 at 220 MHz) has no event in the trace. How it
       reaches RPMh is not observed (12, item 12)

Then the GMU boots (5.2).

gcc+0x52000 outside bit 15 [OBS run1 to run4]. In every traced read the register held 0x00f0657b with the GPU vote off and 0x00f0e57b with it on. That includes the first read after `modprobe msm` in each boot (run1 cold 102.475273, run3 60.620660, run4 60.073518) and the clock summary reads before the load (run3 64.292209, run4 63.700465). No traced write changed any bit other than bit 15. So bits 20 to 23 (0x00f00000) were set before the traces started, by the boot firmware or by a driver that probed before msm. No clock event in the traces names a clock for bit 20. Before the load, gcc_gpu_gpll0_cph_clk_src and gcc_gpu_gpll0_div_cph_clk_src both show hardware enable N in the clock summary while bit 20 was set [OBS run4 clk-before.txt]. So bit 20 is not the enable bit of either GPU GPLL0 clock, if that column reads this register [CALC]. Under Linux bit 20 is set from boot and no vote is written, so a driver finds it set. A driver sets bit 20 only if it is clear, after the GMU clocks are on (step 6a), and clears it at power off only if it set it (12, item 16). The freezes of runs 9 and 10 were the data abort of 5.1, so those runs do not show that bit 20 must go from 0 to 1 [PD hw].

Other state at the cold resume before 5.2 step 1, in order [OBS run4 60.071948 to 60.073771]:

    1. SMMU resume: 4.3 steps 1 to 7, then the SMMU reset (6.2)
    2. GPU resume, with the runtime resume of the interconnect providers and of the efuse
       (221c8000.efuse, runtime PM events only, no traced register access)
    3. GMU resume, with genpd:0 (gpu_cx_gdsc, already on) and genpd:1 (gpu_gx_gdsc). There is no
       write to the GX GDSC (gpucc+0x905c). It reads 0x00222801 (off) at the next power off
       [OBS run4 60.217177]. GX stays off until the GMU turns it on
    4. 4.4 steps 1 to 7
    5. 5.2 step 1, about 110 us after the interconnect vote

The CX rail (genpd "cx") showed performance state 256 with the GPU suspended, from other users. The gfx rail showed off [OBS run4 genpd-loaded.txt]. The runs did not arm rpmh, regulator or genpd performance events, so a GPU or GMU vote on CX (level 64 for the GMU OPP) is not visible (12, item 12). Because CX was already at 256, a 64 vote would not change the rail [CALC].

4.5 Normal power off [OBS run1 cold 102.6042, OBS run2 624.960379]

The GMU side first (5.8), then:

    1. W gmu GMU_RSCC_CONTROL_REQ (0x23b07) = 1, poll rscc+0x10 (RSC_STATUS0_DRV0) until bit 16
       is set (0x01000006 to 0x01010006, about 110 us), W GMU_RSCC_CONTROL_REQ = 0
    2. R gpucc+0x905c (GX GDSC) = 0x00222801 (already off), R +0x9060 = 0x04088000, R +0x9504 = 0x003c0011
    3. demet, hub_cx_int, ddrss_gpu_axi off, gpu_cc_cxo_clk: W +0x9144 = 0 (reads 0x80000000 after)
    4. gmu_clk_src parked: R CFG 0x303, W CMD 0x2, W CFG 0, W CMD 0x13, then 0
    5. PLL1 off: W +0x1000 = 0xe0000004, W +0x1018 = 0, W +0x1004 = 0
    6. gpu_cc_ahb_clk off (R +0x911c)
    7. hub_clk_src off, GPLL0 vote off: W gcc+0x52000 = 0x00f0657b
    8. gcc_gpu_snoc_dvm_gfx_clk: W gcc+0x71018 = 0 (reads 0x82000000)
    9. gcc_gpu_memnoc_gfx_clk: W gcc+0x71010 = 0x2
    10. hlos1_vote_gpu_smmu: W gpucc+0x7000 = 0
    11. CX GDSC off: R gpucc+0x9108 = 0xf822f800, W = 0xf822f801

4.6 Forced shutdown path [OBS run1 cold 108.748004, OBS run2 624.868004]

After a hang, and once in run1 after a long wait on GPU_GMU_CX_GMU_RPMH_POWER_STATE (12, item 6), Linux used a different power off:

    1. W GMU_GMU_PWR_COL_KEEPALIVE = 0
    2. W GMU_AO_HOST_INTERRUPT_MASK = 0xffffffff, GMU_GMU2HOST_INTR_MASK = 0xffffffff
    3. W GPU_GMU_CX_GMU_CX_FALNEXT_INTF = 1
    4. (run1 only) read rscc+0x0d28, +0x0fc8, +0x1268, +0x1508, +0x17a8, +0x1a48, +0x1ce8, +0x1f88,
       +0x2228, +0x24c8, all 1
    5. W GMU_AHB_FENCE_STATUS_CLR = 7, GMU_AO_AHB_FENCE_CTRL = 0
    6. W GMU_CM3_SYSRESET = 1
    7. W RBBM_GBIF_HALT = 1, R RBBM_GBIF_HALT_ACK = 1
    8. W GBIF_HALT = 1, R GBIF_HALT_ACK = 3, W GBIF_HALT = 2, R ACK = 3, W GBIF_HALT = 0
    9. W RBBM_SW_RESET_CMD = 1 (reads 0xdeafbead: GX is already unpowered)
    10. RSCC handshake as 4.5 step 1
    11. GX GDSC forced off: R gpucc+0x905c = 0xf8222800, W = 0xf8222801, then gpucc+0x9060 reads
        0x06060000, 0x060e0000, 0x04088000. R gpucc+0x9504 = 0x003c0000, W = 0x003c0001
    12. W gcc+0x7115c = 0x300002 (axi branch off), then 4.5 steps 3 to 11

4.7 Power domains [DT, OBS run1 cold genpd summaries]

The GMU node has two genpd domains: cx (GPU_CX_GDSC) and gx (GPU_GX_GDSC). Linux attaches both to the GMU device. Only cx is switched by the host as in 4.3. The SMMU and gpucc nodes take the CX domain as well. The RPMh votes for the CX and GX rails are made by the GMU through the RSCC (5.2 step 3) and the HFI tables (5.6). The host's only direct rail vote is the GMU OPP (CX level 64 at 220 MHz).


4.8 Clock, branch and RPMh state while the GMU runs [OBS run5, OBS run5b]

run5 read gcc, gpucc and the apps RSC through /dev/mem (x1e-regdump, 32-bit reads only) in four states: before `modprobe msm`, GPU runtime-suspended, power/control = on with the GPU idle (2 s after resume), and with kmscube running. run5b repeated the gpucc and RSC reads. The gpucc names below come from the order of the register reads that one clk_summary read makes, aligned with the order of the clocks it prints [OBS run5 trace, CALC]. Values read the same in idle and busy unless the text says otherwise.

gpucc words 0x4000 to 0x4ffc gave a bus error (SIGBUS) at every read, in all states. The SoC did not hang [OBS run5b gpucc2-*.txt]. Do not read that range. All other words 0x0000 to 0x9ffc read without error.

gpucc words that are on with the GMU running and are not set by 4.3 or 4.4. The host never writes them [OBS run5 named.txt, no write]:

    +0x9134  gpu_cc_sleep_clk       0x80000000 suspended, 0x00000000 on (clock on, enable bit 0 clear)
    +0x9150  gpu_cc_memnoc_gfx_clk  0x80000000 suspended, 0x00000000 on (clock on, enable bit 0 clear)
    +0x9140, +0x9154                0x02010000 suspended, 0x00010c00 on
    +0x9158                         0x00082020 suspended, 0x03c82020 on
    +0x915c                         0x02882020 suspended, 0x03c82020 on
    +0x910c (after the CX GDSC)     0x04088000 suspended, 0x04070000 on
    +0x953c                         0x0000dff4 suspended, 0xb8889fe0 on (the 4.3 step 2 status)
    +0x9550                         3 suspended, 0 on
    +0x9558                         0 suspended, 3 on
    +0x95d4                         0 suspended, 0x38 on
    +0x1008 (PLL1)                  0x100 suspended, 0x701 on
    +0x5000, +0x6000, +0x8000       0x80000000 suspended, 0 on. Each block of four words has the same
                                    pattern as the +0x7000 block of gpu_cc_hlos1_vote_gpu_smmu_clk, so
                                    these are most likely the other voters' views of the same clock [CALC]
    +0x93e8  gpu_cc_hub_aon_clk     1 in all states, also before the load

A change from bit 31 set to clear with enable bit 0 clear means that the hardware or another voter turned the clock on. Most likely these follow the CX GDSC, the hub clock or the GMU. The capture cannot tell which.

GX side, controlled by the GMU [OBS run5b]. In the idle sample, gpu_cc_pll0 (+0x0000) read 0xc0000007 (on), and +0x0004 to +0x0040, +0x9058, +0x9070, +0x9074 (0x103), +0x90a8, +0x90ac, +0x9358 to +0x9360, +0x9504, +0x952c, +0x958c, +0x9598, +0x95a4 and +0x9800 to +0x9958 changed. In the busy sample they read as when suspended, because the GMU had collapsed GX between frames (5.9). PLL0 configuration words read 0 while GX is off. gpu_cc_gx_gmu_clk (+0x90bc) read 0x80000000 in all samples. The GX GDSC (+0x905c) read 0x00222801 in all samples, also while the genpd summary showed gpu_gx_gdsc on. The host never wrote it.

gcc [OBS run5 gcc-*.txt]:

    +0x52000  0x00f0657b suspended, 0x00f0e57b on (bit 15 only, 4.4 step 2a)
    +0x52008  0x503c02ff in all states
    +0x52010  0x0c040109 in all states
    +0x52018  0x1ff40080 in all states
    +0x52020  0x8100c310 in all states
    +0x71004  1 in all states
    +0x71010  0x82000002 suspended, 0x00000003 on (gcc_gpu_memnoc_gfx_clk, 4.3)
    +0x71018  0x82000000 suspended, 0x00000001 on (gcc_gpu_snoc_dvm_gfx_clk, 4.3)
    +0x7101c  0x80000000 suspended, 0x00000000 on. Never accessed by the host. Its clock name is
              not in clk_summary
    +0x71020  0x00100501, +0x7103c to +0x71050 0x103, 0x303, 0x100, 0x500, 0x300, 0x400 in all states
    +0x71100  0x10, +0x71148 1, +0x71150 3 in all states
    +0x71154  0 before the first load, then 0x82000000 in all later states. Never accessed by the
              host [OBS run5 named.txt]
    +0x7115c  0x82300003 before the load, 0x82300002 suspended, 0x00300003 on
              (gcc_ddrss_gpu_axi_clk, 4.4 step 6)

In the 0x52000 to 0x52020 vote words, nothing changed with the GPU except bit 15 of +0x52000. gcc_gpu_gpll0_div_cph_clk_src stayed off (hardware enable N). gcc_qmip_gpu_ahb_clk stayed off. GCC_GPU_CFG_AHB_CLK (binding index 52) is not in clk_summary, so its state is not known [OBS run5 clksum-*.txt, DT qcom,x1e80100-gcc.h].

Clock framework counts with the GMU running, for the GPU clocks: gcc_gpu_gpll0_cph_clk_src 1, gpu_cc_hub_clk_src 2 (200 MHz), gpu_cc_hub_cx_int_clk 1, gpu_cc_ahb_clk 2 (hardware enable N), gpu_cc_hlos1_vote_gpu_smmu_clk 1, gcc_gpu_snoc_dvm_gfx_clk 1, gcc_gpu_memnoc_gfx_clk 2, gcc_ddrss_gpu_axi_clk 1, gpu_cc_xo_clk_src 2, gpu_cc_cxo_clk 1, gpu_cc_demet_clk 1, gpu_cc_pll1 1 (440000097 Hz), gpu_cc_gmu_clk_src 1 and gpu_cc_cx_gmu_clk 1 (220000048 Hz). No other GPU clock had a count [OBS run5 clksum-idle-on.txt, clksum-busy.txt]. That is the list of 4.3 and 4.4.

Power domains [OBS run5 genpd-*.txt]: with the GMU running, gpu_cx_gdsc and gpu_gx_gdsc were on and had no parent domain. The rails: cx on at performance state 256, mx on (0), mmcx on (320), gfx, mxc, gmxc, lcx, lmx and ebi off (0). The values were the same with the GPU suspended. The GPU did not change any rail vote from the host side.

RPMh votes from the host [OBS run5 rpmh_send_msg events, cmd-db.txt]. cmd-db gives cx.lvl 0x30000, mx.lvl 0x30010, gfx.lvl 0x30050, mxc.lvl 0x300a0, mmcx.lvl 0x30080, gmxc.lvl 0x300c0, and the BCMs MC0 0x50000, SH0 0x50004, SH1 0x50008, MM0 0x50024, MM1 0x50028, CN0 0x5002c, CN1 0x50030, CE0 0x50034, SN0 0x50010, SN3 0x5001c, ACV 0x50068 (full list in cmd-db.txt). The level tables: cx [0, 0x10, 0x40, 0x80, 0xc0, 0x100, 0x140, 0x180, 0x1a0], gfx [0, 0x38, 0x40, 0x80, 0xc0, 0xe0, 0x100, 0x140, 0x180, 0x1a0, 0x1b0, 0x1c0, 0x1c4, 0x1c8].

- At each GPU start and stop the host sent one active-only set: MC0 = 0x6fffffff, SH1 = 0x2fffffff, SH0 = 0x6fffffff, ACV = 0x60000008 [OBS run5 65.746744 to 65.746751, 65.872534 to 65.872543]. That is the gfx-mem interconnect vote (4.4 step 7) aggregated with the display, which holds those BCMs at their maximum. The GPU request in the interconnect summary was peak 2136719 kB/s with the GMU running, and 0 suspended [OBS run5 icc-*.txt].
- The host sent no vote to cx.lvl, mx.lvl, gfx.lvl or gmxc.lvl in the whole run. The only level votes were mxc.lvl = 9 and mmcx.lvl = 6, from clock controllers that the clk_summary reads resumed, and from the display [OBS run5 64.867889, 65.242515, 65.875627].
- The only sleep and wake votes in the run were CN0 = 0x6fffffff in both sets [OBS run5 rpmh_send_msg sleep, wake].

Apps RSC (drv-2 at 0x17520000, qcom,tcs-offset 0xd00) [OBS run5 trace, OBS run5b rsc-*.txt, DT]. The TCS layout seen in the host writes: TCS n at drv-2 + 0xd00 + n x 0x2a0, the command enable mask at TCS + 0x2c, and command m at TCS + 0x30 + m x 0x18 with the message id at +0x4, the address at +0x8 and the data at +0xc [CALC from the write addresses and the rpmh_send_msg events]. TCS 0 to 2 are active, 3 and 4 sleep, 5 and 6 wake [DT tcs-config order, OBS the sleep and wake writes]. The contents were the same in all four states: sleep TCS 3 and wake TCS 5 each held CN0 = 0x6fffffff with enable mask 1, and TCS 4 and 6 were empty. The active TCSes hold the last commands sent. TCS 0 also held commands from before the trace: SN0 = 0x60f08140, MM1 = 0x20000001, MM0 = 0x61f8109f, CN1 = 0, CN0 = 0x60000001, CE0 = 0x40000000, QUP2 = 0, QUP1 = 0x20004001, QUP0 = 0x40000000. TCS 2 held lmx.lvl (0x30040) = 4.

Before and after the first GMU boot [OBS run6 gpucc-preload.txt, gpucc-loaded-suspended.txt, gpucc-loaded-on.txt]. run6 read gpucc 0x5000 to 0x9ffc in a fresh boot before msm was ever loaded (after the gpucc probe), then after the first `modprobe msm` with the GPU suspended and again held on. The host made no access to gpucc+0x91a0 or +0x959c in the traced load [OBS run6 named.txt]. These words changed with the first GMU boot and kept the new value after it, also with the GPU suspended:

    word     before   after the first GMU boot (suspended)
    +0x91a0  0x80000000  0x00000000
    +0x959c  0x00000000  0x00002600
    +0x905c  0x0022f801  0x00222801  (GX GDSC, the host only reads it)
    +0x9058  0           1
    +0x9070  0x80000000  0x80000002
    +0x9358  0           1
    +0x935c, +0x9360  0x80400001  0x80400000
    +0x9504  0x003c0001  0x003c0011
    +0x952c  0           1
    +0x958c  0           1

The host wrote none of them, so the GMU firmware (or the hardware under it) sets them at its first boot. Their pre-boot values are the values that PureDarwin reads before its first GMU access [scratchpad diff22.txt]. Every other word in 0x5000 to 0x9ffc that kept its value from before the load to the held-on state also has the same value on PureDarwin. So gpucc before the first GMU boot shows no host state that PureDarwin lacks.

So the host-side state that Linux has while the GMU runs is the 4.3 and 4.4 list, plus the BCM set above. The CX, MX and GFX rail levels for the GPU are not voted by the host. The GMU votes them through the RSCC (5.2) after it boots.

4.9 The apps RSC and the host RPMh votes [DT, OBS run5, OBS run7]

DT (live DT and hamoa.dtsi agree) [DT, OBS run7 dt-rsc.txt]:

    apps_rsc: rsc@17500000, compatible "qcom,rpmh-rsc", label "apps_rsc"
    reg            drv-0 0x17500000, drv-1 0x17510000, drv-2 0x17520000, each 0x10000
    interrupts     SPI 3, SPI 4, SPI 5, level high (one per DRV, so drv-2 uses SPI 5)
    qcom,tcs-offset  0xd00
    qcom,drv-id      2
    qcom,tcs-config  <2 3> <0 2> <1 2> <3 0>: ACTIVE_TCS 3, SLEEP_TCS 2, WAKE_TCS 2, CONTROL_TCS 0
                     (type codes 2, 0, 1, 3 as in the binding header)
    children       bcm-voter, clock-controller (qcom,x1e80100-rpmh-clk), power-controller
                   (qcom,x1e80100-rpmhpd), seven regulators-N nodes
    cmd-db         reserved-memory aop-cmd-db@81c60000, size 0x20000, no-map, "qcom,cmd-db"

TCS numbering follows the tcs-config order: TCS 0 to 2 are active, 3 and 4 sleep, 5 and 6 wake [OBS run5 rpmh_send_msg tcs(m) values: active 0 to 2, sleep 3, wake 5].

Register map on drv-2, as the host used it [OBS run5 trace, OBS run5b and run7 rsc dumps]. Offsets are from drv-2 (0x17520000). TCS n starts at 0xd00 + n x 0x2a0.

    0xd00    IRQ enable, one bit per TCS. Reads 7 (the three active TCSes). Not written during the traces
    0xd04    IRQ status, bit n for TCS n. Read in the IRQ handler
    0xd08    IRQ clear, W bit n
    TCS+0x24 control. Bit 16 is set for an active-only request, bit 24 starts it
    TCS+0x28 reads 1 in every TCS when idle. Never accessed by the host
    TCS+0x2c command enable, bit m for command m
    TCS+0x30 + m x 0x18: command m. +0x4 message id, +0x8 resource address, +0xc data
    TCS 0 +0x1c reads 0xffff. drv-2 +0x00 reads 0x00030000, +0x0c 0x800c8104 [OBS run5b]. Never accessed

One active-only request with one command (mxc.lvl = 9 in TCS 0) [OBS run5 64.867885 to 64.867915]:

    1.  W TCS0+0x34 = 0x00010008 (message id), W TCS0+0x38 = 0x000300a0 (address),
        W TCS0+0x3c = 0x00000009 (data)
    2.  R TCS0+0x2c = 0, W TCS0+0x2c = 0x1 (enable command 0)
    3.  R TCS0+0x24 = 0, W 0
    4.  R TCS0+0x24 = 0, W 0
    5.  R TCS0+0x24 = 0, W 0x00010000
    6.  R TCS0+0x24 = 0x00010000, W 0x01010000 (start)
    7.  completion: SPI 5 fires about 14 us later. R 0xd04 = 0x1 (TCS 0 done)
    8.  R TCS0+0x24 = 0x01010000, W 0x00010000
    9.  R TCS0+0x24 = 0x00010000, W 0
    10. W TCS0+0x2c = 0
    11. W 0xd08 = 0x1

The host did not poll for completion. It used the interrupt and the status bit at 0xd04. A driver without the interrupt can poll bit n of 0xd04 [CALC, not tested]. When TCS 0 was still busy, the next request went to TCS 1 (0xfa0) with the same steps and status bit 1 [OBS run5 64.867904 to 64.867930]. Before it picked a TCS, the host read the command enable (TCS0+0x2c) and the command addresses (TCS0+0x38) of the busy TCS [OBS run5 64.867902, 64.867903].

Message id: 0x00010108 when the request waits for completion ("complete: 1" in the event), 0x00010008 when it does not, 0x00000108 for the VRM addresses 0x4xxxx [OBS run7 boot-rpmh.txt]. A request with several commands fills command 0, 1, ... and enables the same bits [OBS run5 65.746744 to 65.746751, four commands].

Sleep and wake sets, written from the CPU idle path [OBS run5 65.796274 to 65.796301]:

    1. W TCS3+0x2c = 0, TCS4+0x2c = 0, TCS5+0x2c = 0, TCS6+0x2c = 0, each read back (0)
    2. W TCS5 command 0: 0x00010108, 0x0005002c, 0x6fffffff, then R/W TCS5+0x2c = 0x1
    3. W TCS3 command 0: 0x00010008, 0x0005002c, 0x6fffffff, then R/W TCS3+0x2c = 0x1

There is no control write and no start for these. Most likely the RSC sends them by itself at the CPU subsystem power down and up [CALC].

Every host vote from boot [OBS run7 boot-rpmh.txt, votes.txt]. run7 enabled the rpmh events on the kernel command line, so the trace starts at 0.10 s. All rail votes were active-only. The rail level data is the index into the cmd-db level table of that resource.

    0.103414  cx.lvl   0x30000 = 8 (cx table index 8 = 0x1a0). The first vote. Sent 16 times to
              1.138916, always 8. No other cx value, no cx sleep or wake vote
    0.227355 to 0.230562  first BCM votes, all 0x6fffffff: QUP0, QUP1, QUP2, MC0 (with ACV =
              0x60000008), CN0 (0.227865), CN1 (0.228462, its only vote), SN2, SN3, SN4, SN0, PC0,
              CE0, MM1, MM0, SH1, SH0, CO0, LP0
    0.281781  xo.lvl   0x300e0 = 3, later 0 (0.908252) and 3 (1.136443)
    1.167024  mmcx.lvl 0x30080 = 6
    1.175844  mx.lvl   0x30010 = 9 (mx table index 9 = 0x1a0). Its only vote
    1.365701  first wake and sleep sets: CN0 = 0x6fffffff in both. They were rewritten 51 times
              with the same value
    5.340346  mxc.lvl  0x300a0 = 9
    5.466671  lcx.lvl  0x30030 = 7, lmx.lvl 0x30040 = 4

No vote went to gfx.lvl (0x30050) or gmxc.lvl (0x300c0). CN0 only ever received 0x6fffffff, active and in the sleep and wake sets. Later BCM votes changed SH1, SN2, SN3 and SN4 to 0x2fffffff. MC0, SH0 and ACV kept 0x6fffffff and 0x60000008 to the end of the trace (45 s). The VRM addresses 0x40000 to 0x41c08 received regulator votes from 0.159 s. The event shows the task, not the driver. Kernel workers sent most votes.

cmd-db [OBS run5 and run7 cmd-db.txt]. The debugfs dump gives each name and address. The level tables (16-bit levels, index 0 first): cx [0, 0x10, 0x40, 0x80, 0xc0, 0x100, 0x140, 0x180, 0x1a0], mx [0, 0x10, 0x40, 0x80, 0xc0, 0xe0, 0x100, 0x140, 0x180, 0x1a0], mxc as mx, mmcx [0, 0x40, 0x80, 0xc0, 0x100, 0x140, 0x180], gfx [0, 0x38, 0x40, 0x80, 0xc0, 0xe0, 0x100, 0x140, 0x180, 0x1a0, 0x1b0, 0x1c0, 0x1c4, 0x1c8]. The BCM list is in 4.8. The region starts with the words 0x00000001, 0x0c0330db, 0x00000003, then three 16-byte records (for example 0x001e02d0, 0x00001000, 0, 0x04b00003) [OBS run7 cmddb-hex.txt]. Their layout was not decoded. A driver can use the addresses above for this SoC.

PureDarwin has no host votes except those that UEFI left in TCS 0 (4.8 compares). Linux has cx at index 8 and mx at index 9 from early boot, and CN0 at 0x6fffffff in active, sleep and wake. The genpd summary reported cx at 256 later (4.8), but no vote with a lower index followed in this trace.

4.10 The PureDarwin GMU power up under Linux [OBS run8 run8.txt, pre.txt, after-clocks.txt]

run8 did the register writes of the PureDarwin driver from a /dev/mem tool, with msm blacklisted and the SMMU held on (power/control = on, so the kernel holds the CX GDSC, gpucc+0x7000 and gcc+0x71018). The order is that of the driver: the ahb branch with gcc+0x52000 bit 15, the memnoc branch, the RSCC and PDC words of 5.2, hub_clk_src 200 MHz, PLL1 440 MHz and on, gmu_clk_src 220 MHz, the step 6 branches, the votes, then 5.2 steps 1 and 2, one ITCM read, and the first ITCM block (0x1dc bytes) with 32-bit writes and then 64-bit stores. The 4.2 PLL settings were not written. The CM3 was not started.

Results [OBS run8 65.813199 to 125.000022]:

    1. Before the writes: gpucc+0x9108 = 0xf822f800, gcc+0x52000 = 0x00f0657b, gcc+0x52008 = 0x503c02ff.
       All step 6 branches had bit 0 set (gpucc+0x913c = 0x2001), so the tool wrote none of them.
       Bit 20 of gcc+0x52000 and bits 28 and 6 of gcc+0x52008 were set, so the votes wrote nothing
    2. PLL1: W +0x1000 = 0x4104, reads 0x6104. After W +0x1004 = 1 the lock bits came in 75 us.
       W +0x1000 = 0xc0000005 reads 0xe0000005
    3. The clocks were on at 65.813425. 5.2 step 1 began at 65.836736, 23 ms later
    4. cx_mem+0xe4 read 0. The first ITCM read gave 0x17266b28 (old contents)
    5. 119 ITCM words with 32-bit writes, each read back equal. Then 59 64-bit stores and one
       32-bit store, each read back equal
    6. ITCM and DTCM reads for 60 s: 762469 passes, the same sum at every pass. No freeze

So Linux did not freeze with this order and these values. The PureDarwin freeze has another cause, the Device memory abort of 5.1.

State after the clock writes, compared with the PureDarwin dump of pdmsmdiag 22, which was taken at the same point [OBS run8 after-clocks.txt, PD hw]. gpucc 0x0 to 0x3ffc and 0x5000 to 0x9ffc and gcc 0x171000 to 0x1711fc were equal. These words were different:

    address     PureDarwin  Linux
    gcc+0x52000 0x00e0e57b  0x00f0e57b   (bit 20)
    gcc+0x52008 0x407c02bf  0x503c02ff   (bits 28, 22 and 6)
    gcc+0x52010 0x0c04030f  0x0c040109
    gcc+0x52020 0x8102efd0  0x8100c310
    gcc+0x52028 0x00000000  0x00e61400

Before the clock writes, gcc+0x171154 read 0 on Linux. It read 0x82000000 after them, as in PureDarwin. The apps RSC TCS words were also different, because Linux holds host votes there (4.9).

5. GMU and HFI [XML a6xx_gmu.xml, CRASHDEC, OBS]

5.1 Firmware placement [OBS run1 cold gmumap.txt, OBS run1 gmuhdr, OBS run4 tcm.txt]

gen70500_gmu.bin (81312 bytes, sha256 5dfba247...37dd) uses the same block format as the a660 image in the a690 spec: 16-byte little-endian headers (GMU address, payload size, type, value), then the payload, padded to 4 bytes. The headers [OBS run1 gmuhdr]:

    file     GMU address  size     type  value     place
    0x0000   0x00000000   0        1     0x001dc   ITCM
    0x0010   0x00004000   0        1     0x13a94   bank-1 RAM
    0x0020   0x00000200   0        1     0x0393c   ITCM
    0x0030   0x00100000   0        1     0x1aa98   bank-1 RAM, no payload
    0x0040   0x00200000   0        1     0x12c80   bank-1 RAM, no payload
    0x0050   0x00300000   0        1     0x24bf8   bank-1 RAM, no payload
    0x0060   0x10004000   0        1     0x02920   DTCM
    0x0070   0x10007000   0        1     0x00f84   DTCM
    0x0080   0x10007fdc   0        1     0x00018   DTCM
    0x0090   0x60000000   0        7     0x1000    bank-1 RAM, one 4 KB page
    0x00a0   0x60001000   0        7     0x1000    bank-1 RAM, one 4 KB page
    0x00b0   0x00000000   0x001dc  payload        ITCM
    0x029c   0x00004000   0x13a94  payload        bank-1 RAM at GMU 0x4000
    0x13d40  0x10007f98   0x00028  payload        DTCM
    0x13d78  0x10007fdc   0x00018  payload        DTCM
    end      0x13da0

Payload data starts 16 bytes after its header. The 0x13a94-byte payload at GMU 0x4000 was compared page by page with the memory that the GMU context bank maps at 0x4000. All 20 pages are equal to the file [OBS run1 gmucmp, 15:20]. So that block goes into host RAM mapped at its own GMU address, as on the a690.

The CPU view of GMU memory (the HFI table, the queues and the image blocks) is Device memory. A driver writes it with aligned 32-bit stores only and zero pads a tail that is not a multiple of 4. A memcpy or memset uses unaligned and overlapping stores, which fault [PD hw].

On PureDarwin the first copy of the 0x13a94-byte block with memcpy panicked XNU: "Unaligned kernel data abort", esr 0x96000061 (write, alignment fault), far at the block destination + 0x13a74. Runs 9 and 10 do not prove a 0 to 1 need for bit 20, because the same panic can explain their freezes [PD hw]. With aligned 32-bit stores and bit 20 set from boot the power up reached the end of the GX step: gmu firmware 4.3.17 (0x40030011), general_9 0x00000005, HFI messages 4, 3, 11, 7, 11, 14 and 10 acknowledged after about 10 to 40 us with error 0, HFI 30 after about 4700 us, the GPU OOB granted after about 10 us, GX status 0x00000000, GX GDSC 0xf8222800 and RBBM_STATUS 0x00000001. The slumber did not finish and the driver forced the GMU off [PD hw].

The ITCM and DTCM blocks go into the TCM windows by the a690 rule [OBS run4 tcm.txt, XML a6xx_gmu.xml]. The ITCM window GMU_CM3_ITCM_START (word 0x1b400, phys 0x03d6d000) shows GMU address 0x0 at its first byte. The DTCM window GMU_CM3_DTCM_START (word 0x1c400, phys 0x03d71000) shows GMU address 0x10004000 at its first byte. In run4, with power/control = on and the CX GDSC on, each window was read with 32-bit reads only, one word first and then the block, and compared with the file. The same results came with kmscube running and with the GPU idle:

    GMU address  window address  size   result
    0x00000000   0x03d6d000      0x1dc  equal to the file (476 of 476 bytes)
    0x10007f98   0x03d74f98      0x28   equal to the file. The file block is all zero, so this only
                                        shows that the window holds zero there
    0x10007fdc   0x03d74fdc      0x18   20 of 24 bytes equal. The first word differs (live data).
                                        GMU_CORE_FW_VERSION at 0x03d74fe0 (GMU 0x10007fe0) reads
                                        0x40030011 [OBS run4 60.073863]

The reads did not hang or reset the SoC. They came after Linux had started the GMU (5.2). On PureDarwin, the SoC froze at the first host write to GMU_CM3_ITCM_START, which came before 5.2 steps 1 and 2 (12, item 2). Linux makes no TCM access before step 2. The only TCM-window access in the traces is the read of GMU_CORE_FW_VERSION (0x03d74fe0, DTCM). At a cold start it comes after the copy (5.2 step 3). At a warm start it is the step 11 read, without a new copy. There is no traced read or write of the ITCM window (0x03d6d000 to 0x03d70fff) in any run [OBS run1 cold, run2, run3, run4 named.txt].

The TCM copy is not in the trace. Linux copies with accessors that the rwmmio tracepoints do not see. The filter removed some groups of four write lines. Each group is four ordinary register values that matched a firmware run by chance (for example, the display writes at run4 59.6 to 59.9). No group is in the TCM windows, and a group is too short for the 0x1dc-byte copy [OBS run1 cold, run3, run4 named.txt].

5.2 GMU boot sequence [OBS run1 cold 102.3407 to 102.4993, OBS run2 624.8734 to 624.8791]

RSCC and PDC, once per boot, before the first GMU start [OBS run1 cold 102.3407]:

    rscc+0x0010 = 0x01000000
    rscc+0x002c = 0x00000001   (RSCC_PDC_SLAVE_ID_DRV0)
    rscc+0x0038 = 0, +0x0034 = 0, +0x0040 = 0, +0x003c = 0
    rscc+0x0048 = 0x80000021   (the a690 wrote 0x80000000)
    rscc+0x0044 = 0
    rscc+0x0400 = 0
    rscc+0x0020 = 0x00004520   (RSCC_PDC_SEQ_START_ADDR)
    rscc+0x0024 = 0x00004510   (RSCC_PDC_MATCH_VALUE_LO)
    rscc+0x0028 = 0x00004514   (RSCC_PDC_MATCH_VALUE_HI)
    rscc+0x0550 = 0xeaaae5a0, +0x0554 = 0xe1a1ebab, +0x0558 = 0xa2e0a581, +0x055c = 0xecac82e2,
    +0x0560 = 0x0020edad       (RSCC_SEQ_MEM_0_DRV0_A740, five words)
    pdc+0x4520 = 0             (GPU_SEQ_START_ADDR, reads 0x21 later)
    pdc+0x4500 = 0x80000001    (GPU_ENABLE_PDC)

While the GPU runs, rscc+0x0034 reads 0x82204514, +0x003c 0x82204510, +0x0044 0x82204520 [OBS run2 regs-cx-busy.txt]. The GMU fills these.

The GMU start, at each resume [OBS run1 cold 102.47558]:

    1.  W GMU_AO_HOST_INTERRUPT_CLR = 0xffffffff
        W GMU_AO_HOST_INTERRUPT_MASK = 0xffffffd6   (unmasks WDOG_BITE 0, FENCE_ERR 3, HOST_AHB_BUS_ERROR 5)
    2.  R cx_mem+0xe4 = 0, W cx_mem+0xe4 = 1, with GPU_GMU_CX_GMU_CX_FALNEXT_INTF (0x1f8f1) = 1
        and GPU_GMU_CX_GMU_CX_FAL_INTF (0x1f8f0) = 1
    2a. cold start only: the TCM copy (5.1), not traced. There is a gap of 64 to 72 us with no
        traced access between the cx_mem+0xe4 write and the step 3 read [OBS run1 cold 102.475619
        to 102.475691, run3 60.620937 to 60.621007, run4 60.073799 to 60.073863]
    3.  R GMU_CORE_FW_VERSION = 0x40030011 (cold start only. This address is in the DTCM window and
        in the copied block at 0x10007fdc)
    4.  W GMU_CM3_FW_INIT_RESULT = 0
    5.  W GMU_CM3_BOOT_CONFIG = 2
    6.  W GMU_HFI_QTBL_ADDR = 0x60008000, GMU_HFI_QTBL_INFO = 1
    7.  W GMU_AHB_FENCE_RANGE_0 = 0x80c808a0, GMU_CM3_CFG = 0x4052
    8.  W GMU_GENERAL_10 (0x1f9cf) = 0x07050001   (chip id in a packed form)
        W GMU_GENERAL_8 (0x1f9cd) = 0x60004003   (GMU log address 0x60004000, low bits 3)
    9.  W GBIF_QSB_SIDE0 to GBIF_QSB_SIDE3 = 0x00071620
    10. W GMU_SYS_BUS_CONFIG = 1, GMU_ICACHE_CONFIG = 1, GMU_DCACHE_CONFIG = 1
    11. R GMU_CORE_FW_VERSION
    12. W GMU_CM3_SYSRESET = 1, GMU_GENERAL_9 (0x1f9ce) = 0, GMU_CM3_SYSRESET = 0
    13. poll GMU_CM3_FW_INIT_RESULT until 0x100 (about 4.5 ms cold, 4.3 ms warm)
    14. W GMU_HFI_CTRL_INIT = 1, R GMU_HFI_CTRL_STATUS = 1
    15. seven HFI messages (5.6), each about 105 us
    16. W GMU_GMU2HOST_INTR_CLR = 0xffffffff, GMU_GMU2HOST_INTR_MASK = 0xff7fffff (unmasks CM3_FAULT 23)
    17. one GX_BW_PERF_VOTE (5.6). The first one after load took 17 ms (102.481248 to 102.498361),
        later ones about 0.3 ms
    18. R GMU_CX_GMU_POWER_COUNTER_XOCLK_0_L and _H
    19. W GBIF_SCACHE_CNTL1 = 0x1294a529, GBIF_SCACHE_CNTL0 = 0x2500
    20. OOB request (5.5), then the GPU hardware init (7.6)

After the start GMU_GENERAL_9 reads 0x42 and GMU_CM3_CFG reads 0x4012 [OBS run2 regs-cx-busy.txt].

Order of the first accesses at a cold start [OBS run1 cold, run3 60.620902 to 60.621007, run4 60.073770 to 60.073863]. Before step 1, Linux had made the RSCC and PDC writes above, the SMMU setup (6.2, 6.4), the CX GDSC and the clocks (4.3, 4.4), and the interconnect vote. The first accesses to the GMU window are the step 1 writes to GMU_AO_HOST_INTERRUPT_CLR and _MASK (phys 0x03d8ec10, 0x03d8ec18). Then step 2: the read of cx_mem+0xe4 (phys 0x03d9e0e4, 0), the writes of FALNEXT_INTF and FAL_INTF (phys 0x03d7e3c4, 0x03d7e3c0), and the write of cx_mem+0xe4 = 1. Only after these does the TCM copy come (step 2a). Linux writes GMU_CM3_SYSRESET only at step 12 and at the power off (5.8 step 8). It does not write it before the copy, so the CM3 reset state during the copy is the state that the last power off (SYSRESET = 1) or the boot firmware left.

At a warm start (each later resume) there is no TCM copy and no step 3 read. After step 2 the host writes GMU_RSCC_CONTROL_REQ = 2 within 2 or 3 us, polls GMU_RSCC_CONTROL_ACK until 3, reads RSCC_SEQ_BUSY_DRV0 (0), writes GMU_RSCC_CONTROL_REQ = 0, and then continues with step 4 [OBS run3 64.395782 to 64.395915, run4 63.803425]. The GMU started without a new copy at each of these warm starts [OBS run3, five warm starts]. Whether the TCMs keep their contents across a GPU power off was not read.

The a690 needed an AO spare bit and a bypass write in this sequence. This GPU had neither [OBS run1 cold].

5.3 GMU address space [OBS run1 cold gmumap.txt]

The GMU context bank (6.4) maps, after a cold start (VA, size, page attributes):

    0x00004000  0xffc000   read-write, the code block at 0x4000 and the 0x100000, 0x200000, 0x300000
                           regions. Up to 0x01000000. Small pages to 0x70000, then 0x22000 and
                           0xf6e000 contiguous runs
    0x60000000  0x4000     read-write, the two type 7 pages and two more
    0x60004000  0x8000     read-write, AP[1] set: GMU log (16 KB at 0x60004000) and
                           HFI (16 KB at 0x60008000)
    0x60400000  0x7000     read-write, GMU debug area (28 KB)

The log, HFI and debug addresses agree with the devcoredump [OBS run2 devcore.txt gmu-log, gmu-hfi, gmu-debug]. All entries use MAIR index 0 and are not global (nG) [OBS run1 cold gmumap.txt attrs 0xe00 and 0xe40].

5.4 HFI queue table [OBS run2 devcore.txt gmu-hfi, CRASHDEC]

At GMU 0x60008000. Six header words: version 0, size 168, qhdr0_offset 6, qhdr_size 12, num_queues 3, active_queues 3. Size 168 is in bytes here (6 + 3 x 12 words = 42 words = 168 bytes) [CALC]. crashdec calls it words. The a690 table had two queues. This one has three:

    queue 0  host to GMU   iova 0x60009000, type 0xa00, size 1024 words
    queue 1  GMU to host   iova 0x6000a000, type 0xa01, size 1024 words
    queue 2  debug         iova 0x6000b000, type 0xa02, size 1024 words, empty

Each header: status 1, msg_size 0, dropped 0, rx_watermark 1, tx_watermark 1, rx_request 1, tx_request 0, read_index, write_index. Indexes count words. At the dump, queue 0 had read_index = write_index = 292 and queue 1 had 44 [OBS run2 devcore.txt].

Each message starts on a 4-word boundary. The words after a short message up to the boundary are 0xfafafafa in queue 0 and 0 in queue 1 [OBS run2 hfi-words.txt].

5.5 Doorbells, acknowledgements and the OOB [OBS run1 cold 102.4756 to 102.5229, OBS run2 624.877777 to 624.879278]

The same as the a690:

    message      write it into queue 0, W GMU_HOST2GMU_INTR_SET = 1, poll GMU_GMU2HOST_INTR_INFO
                 until bit 0 (MSGQ) is 1 (about 105 us), W GMU_GMU2HOST_INTR_CLR = 1, read the
                 acknowledgement from queue 1
    OOB request  W GMU_HOST2GMU_INTR_SET = 0x40000000 (bit 30)
    OOB grant    GMU_GMU2HOST_INTR_INFO reads 0x80000000 (bit 31), about 105 us later
    OOB ack      W GMU_GMU2HOST_INTR_CLR = 0x80000000
    OOB release  W GMU_HOST2GMU_INTR_SET = 0x80000000 (bit 31)

The A6XX_GMU_OOB bitset in a6xx_gmu.xml does not match these bits. Use bits 30 and 31.

The request is made after the boot messages and before the first GX register access. The release is made after the ring start packets are written and the GPU is idle (102.522879 cold, 624.879278 warm). The same request and release bracket the hardware init at every resume [OBS run2 612.862919, 624.878998]. Submissions made while the GPU was resumed used no OOB [OBS run2 612.863207, 616.649428].

GMU_GMU_PWR_COL_KEEPALIVE (0x1f8c3) and GMU_PWR_COL_PREEMPT_KEEPALIVE (0x1f8c4) are set to 1 around a preemption request and cleared in the interrupt handler (7.5) [OBS run2 612.863207, 612.863388 to 612.863406].

5.6 HFI messages [OBS run2 devcore.txt gmu-hfi, hfi-words.txt, CRASHDEC]

The header: id in bits 7:0, size in words with the header in bits 15:8, type in bits 19:16 (0 command, 1 acknowledgement), sequence number in bits 31:20 [CRASHDEC]. The host sequence number keeps counting across GMU starts (0x47 to 0x51 in the dumped start). The acknowledgement sequence number starts at 0 at each GMU start. An acknowledgement is 3 words: its own header (id of the command, size 3, type 1), the header of the command, and an error word (0) [OBS run2 hfi-words.txt 0x2000].

Messages at a GMU start, in order [OBS run2 hfi-words.txt 0x1000 to 0x1490]:

    seq   id    size  name                  [CRASHDEC] where Mesa names it
    0x47  4     59    PERF_TABLE
    0x48  3     160   BW_TABLE
    0x49  11    4     (no name in Mesa)     payload 0x0000000c, 1, 0
    0x4a  7     37    (no name in Mesa)     ACD table, below
    0x4b  11    4     (no name in Mesa)     payload 0x00000009, 1, 0x00001680
    0x4c  14    2     CORE_FW_START         handle 0
    0x4d  10    1     START                 no payload
    0x4e  30    4     GX_BW_PERF_VOTE       ack_type 1, freq 11, bw 8   (5.2 step 17)
    0x4f  30    4     GX_BW_PERF_VOTE       ack_type 1, freq 1, bw 1
    0x50  30    4     GX_BW_PERF_VOTE       ack_type 1, freq 4, bw 4
    0x51  30    4     GX_BW_PERF_VOTE       ack_type 1, freq 11, bw 8

The first seven are 5.2 step 15. The GX_BW_PERF_VOTE messages after the first one follow devfreq (300 MHz is level 1, 687 MHz is level 4, 1250 MHz is level 11) [OBS run2 devfreq events, CALC from the table below]. freq and bw are indexes into the PERF_TABLE GX entries and the BW_TABLE levels.

At power off the host sends PREPARE_SLUMBER (id 33, size 3), payload bw 0, freq 0 [OBS run2 hfi-words.txt 0x1490, the slot after the start messages, seq 0x46 from the session before, CRASHDEC].

PERF_TABLE (id 4), the a7xx layout with an ACD word per GX level [CRASHDEC a6xx_hfi_msg_perf_table]:

    word 1   num_gpu_levels  12
    word 2   num_gmu_levels  3
    gx_votes[16] of (vote, acd, freq_khz), 12 used:
        0   0x00000000  0xffffffff  0
        1   0x00380201  0xffffffff  300000
        2   0x00400202  0xffffffff  390000
        3   0x00800303  0xffffffff  550000
        4   0x00c00404  0xffffffff  687000
        5   0x00e00505  0xffffffff  744000
        6   0x01000606  0xffffffff  800000
        7   0x01400707  0xffffffff  925000
        8   0x01800808  0xffffffff  1000000
        9   0x01a00909  0xffffffff  1100000
        10  0x01b00a0a  0xffffffff  1175000
        11  0x01c00b0b  0xffffffff  1250000
    cx_votes[4] of (vote, freq_khz), 3 used:
        0   0x00000000  0
        1   0x00400202  220000
        2   0x00800303  550000

The vote word holds the OPP's RPMh level in bits 31:16 (0x38, 0x40, ... 0x1c0, the DT levels) and two small indexes in bits 15:8 and 7:0 [OBS, CALC against section 2]. How the two indexes are made is open (12, item 3). They grow by one per level here. The a690 table had no ACD word, so the a7xx message is 59 words (1 + 2 + 16 x 3 + 4 x 2) [CALC].

BW_TABLE (id 3) [CRASHDEC a6xx_hfi_msg_bw_table]:

    bw_level_num       9
    cnoc_cmds_num      1
    ddr_cmds_num       3
    cnoc_wait_bitmask  0x1
    ddr_wait_bitmask   0x7
    cnoc_cmds_addrs    0x0005002c, 0, 0, 0, 0, 0
    cnoc_cmds_data[0]  0x40000000, 0 ...
    cnoc_cmds_data[1]  0x60000001, 0 ...
    ddr_cmds_addrs     0x00050004, 0x00050000, 0x00050068, 0 ...
    ddr_cmds_data, three words per level:
        0  0x40000000  0x40000000  0x40000000
        1  0x61fc87f2  0x61fc87f2  0x60000000
        2  0x62ca4b29  0x62ca4b29  0x60000000
        3  0x65a61698  0x65a61698  0x60000000
        4  0x67999e66  0x67999e66  0x60000000
        5  0x69f0a7c2  0x69f0a7c2  0x60000000
        6  0x6b942e50  0x6b942e50  0x60000000
        7  0x6d643590  0x6d643590  0x60000000
        8  0x6f58bd62  0x6f58bd62  0x60000008

The addresses are RPMh resource addresses for the bus clock managers that serve the GPU. They come from the platform's command database, and the data words are BCM votes made from the OPP bandwidths. How to build them from first principles is open (12, item 4). Until then, a driver can send this table as recorded for this SoC.

ACD table (id 7, 37 words) [OBS run2 hfi-words.txt 0x1380]:

    word 1   0x00000001
    word 2   0x00000ffe   (bits 1 to 11: GX levels 1 to 11)
    word 3   0x00000001
    word 4   0x0000000b   (11 levels)
    words 5 to 15: 0xc02b5ffd, 0xc0285ffd, 0xc0285ffd, 0x882e5ffd, 0x882e5ffd, 0xa82c5ffd,
                   0xa82b5ffd, 0xa82b5ffd, 0xa82a5ffd, 0xa82a5ffd, 0xa82a5ffd
    words 16 to 36: 0

The 11 values are the DT qcom,opp-acd-level values of the 11 enabled OPPs, in order [CALC against section 2]. The field names of words 1 to 4 are not in the allowed sources (12, item 5).

Message 11 is sent twice with three payload words each. The meaning is not in the allowed sources (12, item 5). The value 0x1680 in the second one also shows in GMU word 0x1f824, which read 0x80001680 in the dump [OBS run2 trace 623.743631].

5.7 Registers named in a6xx_gmu.xml that this sequence uses

GMU_CM3_SYSRESET 0x1f800, GMU_CM3_BOOT_CONFIG 0x1f801, GMU_CM3_FW_INIT_RESULT 0x1f81c, GMU_CM3_CFG 0x1f82d, GMU_CX_GMU_POWER_COUNTER_ENABLE 0x1f840, SELECT_0 0x1f841, SELECT_1 0x1f842, XOCLK_0_L/H 0x1f844/0x1f845, GMU_ALWAYS_ON_COUNTER_L/H 0x1f888/0x1f889, GMU_GMU_PWR_COL_KEEPALIVE 0x1f8c3, GMU_PWR_COL_PREEMPT_KEEPALIVE 0x1f8c4, GMU_SPTPRAC_PWR_CLK_STATUS 0x1f8d0 (A7XX: bit 0 GX_HM_GDSC_POWER_OFF, bit 1 GX_HM_CLK_OFF), GPU_GMU_CX_GMU_RPMH_POWER_STATE 0x1f8ec, FAL_INTF 0x1f8f0, FALNEXT_INTF 0x1f8f1, GMU_HFI_CTRL_STATUS 0x1f980, GMU_HFI_QTBL_INFO 0x1f984, GMU_HFI_QTBL_ADDR 0x1f985, GMU_HFI_CTRL_INIT 0x1f986, GMU_GMU2HOST_INTR_CLR 0x1f991, INFO 0x1f992, MASK 0x1f993, GMU_HOST2GMU_INTR_SET 0x1f994, GMU_GENERAL_8/9/10 0x1f9cd to 0x1f9cf, GMU_ICACHE_CONFIG 0x1f400, GMU_DCACHE_CONFIG 0x1f401, GMU_SYS_BUS_CONFIG 0x1f40f, GMU_AO_HOST_INTERRUPT_CLR 0x23b04, MASK 0x23b06, GMU_RSCC_CONTROL_REQ 0x23b07, AO CGC MODE/DELAY/HYST 0x23b09 to 0x23b0b, GPU_GMU_AO_GPU_CX_BUSY_STATUS 0x23b0c, CX_BUSY_MASK 0x23b0e, GMU_AO_AHB_FENCE_CTRL 0x23b10, GMU_AHB_FENCE_RANGE_0 0x23b11, GMU_AHB_FENCE_STATUS 0x23b13, GMU_AHB_FENCE_STATUS_CLR 0x23b14 [XML a6xx_gmu.xml].

5.8 GMU power off [OBS run1 cold 102.6042, OBS run2 624.960379]

    1. R GPU_GMU_CX_GMU_RPMH_POWER_STATE (3), R GMU_SPTPRAC_PWR_CLK_STATUS (3: GX off, GX clock off).
       When the power state is not 3, Linux polled it. The longest observed wait was about 650 ms
       (run1 cold 108.097 to 108.748), after which Linux used the forced shutdown (4.6). Use that
       as the limit until open item 6 is closed
    2. W GBIF_HALT = 1, R GBIF_HALT_ACK = 7, W GBIF_HALT = 2, R ACK = 7, W GBIF_HALT = 0
    3. W GMU_CX_GMU_POWER_COUNTER_ENABLE = 0
    4. PREPARE_SLUMBER (5.6), acknowledged in about 220 us
    5. W GMU_AO_AHB_FENCE_CTRL = 0, GPU_GMU_CX_GMU_CX_FALNEXT_INTF = 1
    6. R GPU_GMU_AO_GPU_CX_BUSY_STATUS = 0x30000000
    7. W GMU_AO_HOST_INTERRUPT_MASK = 0xffffffff, GMU_GMU2HOST_INTR_MASK = 0xffffffff
    8. W GMU_CM3_SYSRESET = 1
    9. then 4.5

5.9 The AHB fence [OBS run2 612.863207 to 612.863220, 616.649417 to 616.649651]

While the GMU may collapse GX, host writes to GX registers go through the AHB fence (GMU_AHB_FENCE_RANGE_0 = 0x80c808a0). Linux checks GMU_AHB_FENCE_STATUS after each such write. A value other than 0 means the write was dropped. Linux then writes the register again, about every 12 us, until the status reads 0. The status counts up in bits 8 and above (0x102, 0x202, ... 0x1302) and has bit 1 set while writes are dropped. It took up to 20 tries (about 220 us) while GX powered up [OBS run2 616.649417 to 616.649638]. A driver must do the same for every GX write made while the GMU owns the power state.

Which status values mean "dropped" [OBS run2, OBS run3]: 0 and 0x10 were accepted with no second write (run3 64.412714, run2 612.862882). Values with bit 0 or bit 1 set were written again: 0x101, 0x201, ... with bit 0 for CP_RB_WPTR (run3 69.585408 onwards), and 0x102, 0x202, ... with bit 1 for CP_CONTEXT_SWITCH_SMMU_INFO (run2 616.649429). So retry while bits 1:0 of GMU_AHB_FENCE_STATUS are not 0. The count in bits 8 and up shows the number of dropped writes.

CP_RB_WPTR is in the fenced range. In run3 (one ring, 7.8) the CP_RB_WPTR write for a submission was dropped and written again 20 times, 12 us apart, until it was accepted [OBS run3 69.585406 to 69.585665]. A ring 0 driver must write CP_RB_WPTR with the retry above.

The range register: 0x80c808a0. Bits 17:0 are 0x008a0 and bits 30:18 are 0x032, if the register has the a690 layout start word plus word count [CALC]. That gives words 0x8a0 to 0x8d1, which does not contain CP_RB_WPTR (0x807). The run3 retries show that CP_RB_WPTR is fenced anyway. So this decode of the range register is wrong, or the range is not the only rule. Do not rely on it. Treat every GX register write made while the GMU may collapse GX as fenced (12, item 13).

How GX stays on for a write [OBS run2, OBS run3]. The GMU collapses GX by itself when the GPU is idle: GMU_PWR_COL_INTER_FRAME_CTRL read 0x09c40402 (IFPC_ENABLE 0, HM_POWER_COLLAPSE_ENABLE 1, SPTPRAC_POWER_CONTROL_ENABLE 0, NUM_PASS_SKIPS 1, MIN_PASS_LENGTH 0x2710) and GMU_PWR_COL_INTER_FRAME_HYST 0x000a2710 [OBS run2 623.743665, 623.743666, XML a6xx_gmu.xml]. The host never wrote these registers [OBS run1 cold, run2, run3, no writes]. Linux did not hold the OOB or a keepalive for a submission. It released the OOB after the ring start, and the next CP_RB_WPTR write found GX collapsed and was retried until GX came back [OBS run3 64.412747 OOB release, 69.585406 retries]. The keepalive (GMU_GMU_PWR_COL_KEEPALIVE = 1) is held only inside the interrupt handler, while it reads and clears RBBM_INT_0_STATUS [OBS run3 64.413035 to 64.413047]. So the tested method is: write CP_RB_WPTR through the fence retry, and set the keepalive around the interrupt handler's GX reads. Holding the OOB from the request until the fence is a second method, which is not tested on this GPU.


6. GPU SMMU [ARM-SMMU, DT, OBS]

6.1 Ownership

The host owns the SMMU-500 at 0x03da0000: Linux programs the stream match and context banks directly [OBS run1 cold]. The global control register reads back differently from what was written (6.2), which suggests a hypervisor between the host and the hardware (12, item 7).

6.2 Discovery and global setup [OBS run2 regs-cx-busy.txt, OBS run1 cold 102.2256, OBS run2 612.854745 to 612.855581]

ID registers: IDR0 0x4c017e18, IDR1 0x40000016, IDR2 0x00005522, IDR7 0x00000024. IDR1 PAGESIZE bit 31 is 0 (4 KB pages), NUMPAGENDXB bits 30:28 = 4, so 32 pages and the context banks start at 0x20000 [ARM-SMMU, CALC]. NUMCB is 22 (0x16) and IDR0 gives 24 stream match groups [CALC, OBS run1 cold, SMR0 to SMR23 written].

At each resume (after 4.3):

    1. R/W sGFSR = 0
    2. for n = 0 to 23: S2CRn, then SMRn
         first time:  S2CR0/1/2 = 0x00010000 (bypass), SMR0 = 0x80000000, SMR1 = 0x80000001,
                      SMR2 = 0x80000005
         later:       S2CR0 = 0, S2CR1 = 0, S2CR2 = 1 (translate through CB0, CB0, CB1)
         unused:      S2CR = 0x00020000 (fault), SMR = 0
    3. first time: CBn_SCTLR = 0, CBn_FSR = 0xc00001fe for n = 0 to 21.
       later: CB0 and CB1 as below, then the same SCTLR/FSR clear for CB2 to CB21
    4. W TLBIALLH = 0xffffffff, TLBIALLNSNH = 0xffffffff
    5. R sCR0 = 0x002b0406, R IDR7 = 0x24, R/W sACR = 0x51c (written back unchanged)
    6. for each CB: read, write and read CBn_ACTLR. CB0 and CB1 hold 0x303 at the first time,
       0x301 later. Other CBs read 1
    7. W sTLBGSYNC, poll sTLBGSTATUS until 0
    8. W sCR0 = 0x002b1c36

sCR0 read back 0x002b0406 afterwards [OBS run2 regs-cx-busy.txt].

6.3 Streams and the GPU context bank [OBS run1 cold, OBS run2 612.855308 to 612.855643, 612.864146]

Stream ids: 0 and 1 are the GPU (DT iommus 0 and 1), 5 is the GMU (DT iommus 5). SMR0 matches id 0, SMR1 id 1, SMR2 id 5, all with mask 0 and valid bit 31. S2CR0 and S2CR1 send both GPU streams to CB0, S2CR2 sends the GMU to CB1.

CB0, the GPU, with the kernel page table only:

    CBA2R0  = 1             (AArch64 descriptors)
    CBAR0   = 0x0001f300    (stage 1 with stage 2 bypass, IRPTNDX 0x1f)
    CB0_TCR2 = 0x00038012   (reads back 0x00038072)
    CB0_TCR  = 0xb5100080   (T0SZ 0 with EPD0 set: TTBR0 walks disabled, T1SZ 16)
    CB0_TTBR0 = 0
    CB0_TTBR1 = 0x000000094bd00000
    CB0_MAIR0 = 0xf404ff44, CB0_MAIR1 = 0xffffffff
    CB0_SCTLR = 0x1167 first time, 0x11e7 at later resumes, then CB0_FSR = 0xc00001fe
    CB0_ACTLR = 0x303 first time, then 0x301

GPU addresses with bit 48 set use TTBR1. All kernel buffers are at 0x0001_xxxx_xxxx_xxxx (7.2) [OBS run1 cold].

A process page table is installed when a process submits [OBS run2 612.855308]:

    CB0_TCR   = 0xb5103510   (TTBR0 walks on, T0SZ 16)
    CB0_TTBR0 = 0x00000008a9a0d000   (ASID 0)
    CB0_SCTLR = 0x11e7, CB0_FSR = 0xc00001fe
    W smmu+0x6008 = 0xc8b46000, smmu+0x600c = 0x8   (12, item 7)
    CB0_ACTLR = 0x321  (bit 5 set while a process table is in place)

When the process goes away the host writes CB0_TLBIASID = 0, CB0_TLBSYNC, polls CB0_TLBSTATUS, and puts back the kernel-only CB0 (TCR 0xb5100080, TTBR0 0) with ACTLR 0x301 [OBS run2 612.864088 to 612.864188]. Between processes the switch is done by the CP itself with CP_SMMU_TABLE_UPDATE in the ring (7.4).

6.4 The GMU context bank [OBS run1 cold, OBS run2 612.855344 to 612.855379]

    CBA2R1  = 1
    CBAR1   = 0x0001f300
    CB1_TCR2 = 0x00038012
    CB1_TCR  = 0x00803510   (T0SZ 16, TTBR1 walks disabled)
    CB1_TTBR0 = 0x00010008cf509000   (ASID 1)
    CB1_TTBR1 = 0x0001000000000000
    CB1_MAIR0 = 0xf404ff44, CB1_MAIR1 = 0xffffffff
    CB1_SCTLR = 0x1167, CB1_FSR = 0xc00001fe
    CB1_ACTLR = 0x303 first time, then 0x301

While running, CB0_FSR and CB1_FSR read 0x400 and CB0_FAR held a stale value [OBS run2 regs-cx-busy.txt]. No fault interrupt was seen in any run.

6.5 Page table entries [OBS run1 cold gmumap.txt, kernelmap.txt, ARM-SMMU]

Both tables are 4 KB granule, 4-level, 48-bit tables. Leaf attributes seen: 0xe00 (read-write), 0xe80 (AP[2]: read-only to the GPU), 0xe40 and 0xec0 (AP[1] set, with and without read-only). AttrIndx is 0 in all of them, which with MAIR0 0x44 is normal non-cacheable memory [ARM-SMMU, CALC]. The SQE copy and the GMU HFI and log pages use AP[1].


7. Command processor [XML a6xx.xml, XML pm4, CRASHDEC, OBS]

7.1 SQE placement [OBS run1 cold gpuwalk sqe, kernelmap.txt]

gen70500_sqe.fw (77332 bytes, sha256 05ae89e6...e527) is copied into a read-only GPU buffer at GPU address 0x0001000001088000 (0x13000 bytes, attrs 0xec0). The GPU copy equals the file from byte 4 to the end. The first word of the file is not copied. CP_SQE_INSTR_BASE = 0x0001000001088000 [OBS run1 cold 102.5222, run2 612.862866]. There is no separate BV or LPAC instruction base write. The SQE boots BV and LPAC itself.

The CP fetches the SQE as privileged instructions. With the SQE in a read-write page (AP 0b01, EL0 access), the first fetch at the SQE address made a permission fault on CB0 (FSR 0x408, FSYNR0 0x000f0063 with IND set), and CP_INTERRUPT_STATUS read 0x80 (CP_ILLEGAL_INSTR_ERROR). The read pointer stayed at 0 [PD hw]. A page that EL0 can write is never executable at a privileged level [ARM-SMMU]. So map the SQE read-only (AP 0b11) with XN and PXN clear, as the 0xec0 attrs do.

7.2 Kernel GPU address space [OBS run1 cold kernelmap.txt, OBS run2 devcore.txt, ramwords.txt]

TTBR1 window, offsets from 0x0001000000000000:

    0x0000000  0x3000    read-write   memptrs. BV ring read pointer at +0x8, fences at +0x1000 up
                                      (ring 2 fence at +0x1044, ring 2 BV fence at +0x104c),
                                      ring 2 per-process TTBR copy at +0x1850
    0x0003000  0x20000   read-only    four rings of 32 KB: ring 0 at 0x3000, 1 at 0xb000,
                                      2 at 0x13000, 3 at 0x1b000
    0x0023000  0x418000  read-write   ring 0 preemption record
    0x043b000  0x1000    read-only    ring 0 SMMU info record
    0x043c000  0x418000  read-write   ring 1 preemption record
    0x0854000  0x1000    read-only    ring 1 SMMU info record
    0x0855000  0x418000  read-write   ring 2 preemption record
    0x0c6d000  0x1000    read-only    ring 2 SMMU info record
    0x0c6e000  0x418000  read-write   ring 3 preemption record
    0x1086000  0x1000    read-only    ring 3 SMMU info record (starts 0x241350d5, then 0xdecafbad at +0x10)
    0x1087000  0x1000    read-only    the kernel amble buffer (7.3)
    0x1088000  0x13000   read-only    SQE (7.1)
    0x109b000  0x1000    read-write   CP_RB_RPTR_ADDR shadow, one word per ring (ring 2 at +0x8)
    0x109c000  0x2000    read-write   the power-up register list, the CP_ME_INIT bit 6 target (7.3.1)
    0x109e000            crash dump script (10.2), mapped later

Ring size 32 KB: CP_RB_CNTL = 0x20c [OBS run1 cold], and the devcoredump reports size 32768 for each ring [OBS run2 devcore.txt]. Fences start at 0xffffff00 and count up [OBS run2 devcore.txt, ramwords.txt memptrs].

7.3 Ring start packets [OBS run2 ramwords.txt ring0, OBS run1 cold 102.5228 to 102.5229, XML pm4]

Ring 0 after a start, 36 words, written in three steps (CP_RB_WPTR = 0xa, 0xc, 0x24):

    CP_THREAD_CONTROL       0x08000000   (CONCURRENT_BIN_DISABLE)
    CP_ME_INIT (7 words)    0x0000014b, 0x00000003, 0x20000000, 0x00000002, 0x0109c000,
                            0x00010000, 0x80000000
                            -- CP_RB_WPTR = 0xa, wait for idle, cold start only: zap (8.2)
    CP_SET_SECURE_MODE      0
                            -- CP_RB_WPTR = 0xc
    CP_SET_PROTECTED_MODE   0
    CP_SET_PSEUDO_REG       (SMMU_INFO, 0, 0), (NON_SECURE_SAVE_ADDR, 0x0001000000023000),
                            (NON_PRIV_SAVE_ADDR, 0), (COUNTER, 0) [OBS run9 ring0.txt]
    CP_SET_AMBLE            0x0001000001087000, 0x0030000b  (KMD_AMBLE_TYPE, 11 words)
    CP_CONTEXT_SWITCH_YIELD 0, 0, 1, 0
                            -- CP_RB_WPTR = 0x24

The ME_INIT mask is 0x14b (bits 0, 1, 3, 6, 8) and is followed by one word per set bit, with bit 6 taking a 64-bit address (0x000100000109c000 here, 0x000100000001d000 in run3). In both runs the address is 0x1000 bytes after the CP_RB_RPTR_ADDR shadow, in the same page table run [OBS run1 cold kernelmap.txt, OBS run3 kernelmap.txt]. The debugfs gem list shows two buffers there: "shadow" (4096 bytes at 0x000100000109b000) and "pwrup_reglist" (8192 bytes at 0x000100000109c000) [OBS run9 gem.txt]. The bit 6 target is a power-up register list, 0x2000 bytes, read-write. Its layout is in 7.3.1. The other ME_INIT words are not in the allowed sources (12, item 8).

The four pseudo register words that the old filter removed in run2 are (NON_PRIV_SAVE_ADDR, 0) and the COUNTER id, by the pseudo_reg enum [XML pm4, OBS run9 ring0.txt, ring2.txt]. The words are 3, 0, 0, 4. That run of four also occurs in a firmware file, so the old filter removed it. The allow-list filter kept it by shape (all four values are below 0x100), and the words were checked by hand. Ring 2 has the same CP_SET_PSEUDO_REG with NON_SECURE_SAVE_ADDR 0x0001000000855000 (the ring 2 preemption record) at each submission [OBS run9 ring2.txt].

The amble buffer holds [OBS run2 ramwords.txt amble]:

    CP_REG_RMW       RBBM_PERFCTR_SRAM_INIT_CMD (0x50e), and 0, or 1
    CP_WAIT_REG_MEM  0x3, RBBM_PERFCTR_SRAM_INIT_STATUS (0x50f), 0, 1, 1, 0

After CP_RB_WPTR = 0x24 the host reads GMU_AHB_FENCE_STATUS, GPU_GMU_AO_GPU_CX_BUSY_STATUS (0x71000000), RBBM_STATUS (1) and RBBM_INT_0_STATUS (0) after each step, then releases the OOB [OBS run2 612.862880 to 612.862919].

Rings 1 to 3 are not started with packets. The host reaches them by preemption (7.5).

With preemption off, the ring start is only CP_THREAD_CONTROL, CP_ME_INIT and CP_SET_SECURE_MODE (7.8). CP_SET_PROTECTED_MODE 0, CP_SET_PSEUDO_REG, CP_SET_AMBLE and CP_CONTEXT_SWITCH_YIELD belong to the preemption setup, and Linux left all four out in that mode [OBS run3 ringread.txt]. A first driver does not need the removed pseudo register words.

7.3.1 The power-up register list (CP_ME_INIT bit 6) [OBS run9 reglist-*.txt, gem.txt, devcore.txt, XML a6xx.xml, XML adreno_common.xml]

The CP_ME_INIT bit 6 address points to this list. run9 read the 0x2000 bytes six times through the TTBR1 walk: after boot with the GPU suspended, after a suspend and a resume by a submission, with the GPU held on, after GX collapsed and came back, at the end, and after a hang recovery. All six reads were the same. No word was in a firmware run (0 hits, 0 kept by shape). Only words 0 to 157 (0x278 bytes) are used. The rest is 0.

Layout, in 32-bit words:

    word 0       0
    word 1       0
    word 2       1
    word 3       0x0002103a: bits 7:0 = 58 (pairs in part A), bits 15:8 = 16 (pairs in part B),
                 bits 23:16 = 2 (triplets in part C) [CALC, the counts match the data]
    words 4..119    part A: 58 pairs (register word offset, value)
    words 120..151  part B: 16 pairs (register word offset, value)
    words 152..157  part C: 2 triplets (aperture, register word offset, value)

Part A:

    0xb608..0xb60c  TPL1_BICUBIC_WEIGHTS_TABLE[0..4]  0, 0x3fe05ff4, 0x3fa0ebee, 0x3f5193ed, 0x3f0243f0
    0x0500          RBBM_PERFCTR_CNTL                 0x00000001
    0xb604          TPL1_NC_MODE_CNTL                 0x00000010
    0xae02          SP_NC_MODE_CNTL                   0x00000420
    0x0843          CP_DBG_ECO_CNTL                   0x00000000
    0x084f          CP_PROTECT_CNTL                   0x0000000b
    0x0850..0x087f  CP_PROTECT[0..31] and words 0x870 to 0x87f, 48 pairs, the values of 7.6
                    (0x87d and 0x87e are in the list with value 0)

Part B:

    0x0e09, 0x0e0a  UCHE_TRAP_BASE, _HI               0xfffff000, 0x0001ffff
    0x0e07, 0x0e08  UCHE_WRITE_THRU_BASE, _HI         0xfffff000, 0x0001ffff
    0x0e0b, 0x0e0c  UCHE_GMEM_RANGE_MIN, _HI          0x01000000, 0
    0x0e0d, 0x0e0e  UCHE_GMEM_RANGE_MAX, _HI          0x012ff000, 0
    0x0e17          UCHE_CACHE_WAYS                   0x00800000
    0x0e01          UCHE_MODE_CNTL                    0x00000000
    0x8e08          RB_NC_MODE_CNTL                   0x00000c10
    0x8e28          RB_CMP_DBG_ECO_CNTL               0x00004800
    0x8e50          RB_CONTEXT_SWITCH_GMEM_SAVE_RESTORE_ENABLE  0x00000001
    0x0e3a          UCHE_GBIF_GX_CONFIG               0x010240e0
    0x0e19          UCHE_CLIENT_PF                    0x00000081
    0xb602          TPL1_DBG_ECO_CNTL1                0x00000000

Part C:

    0x00001000  0x8602 GRAS_NC_MODE_CNTL  0
    0x00002000  0x8602 GRAS_NC_MODE_CNTL  0

The first triplet word has the CP_APERTURE_CNTL_HOST layout: PIPE (bits 13:12) is 1 (PIPE_BR) and then 2 (PIPE_BV) [XML a6xx.xml a7xx_aperture_cntl, XML adreno_common.xml adreno_pipe]. These are the two GRAS writes of 7.6, made once per pipe.

The values are those of 7.6. UCHE_GMEM_RANGE_MAX holds 0x012ff000, the read-back value, and not the written 0x012fffff. So the values were read back from the registers after the init list [OBS run1 cold, CALC]. CP_DBG_ECO_CNTL and TPL1_DBG_ECO_CNTL1 are in the list with 0 but are not in the 7.6 write list. The HWCG table, RBBM_CLOCK_CNTL, UCHE_CMDQ_CONFIG, CP_APRIV_CNTL, RBBM_NC_MODE_CNTL, RBBM_INTERFACE_HANG_INT_CNTL and RBBM_INT_0_MASK are not in the list.

Use while GX collapses [OBS run9 gx.txt, b194059 devcore.txt]. With the GPU held on (power/control = on, runtime status active), the GX GDSC (gpucc+0x905c) read 0x00222801 (off) at each of three samples over 3 s. So the GMU had collapsed GX with no host resume. A submission then woke GX (0xf8222800 after it), and its devcoredump showed the registers of the list at their init values: RB_NC_MODE_CNTL 0xc10, SP_NC_MODE_CNTL 0x420, TPL1_NC_MODE_CNTL 0x10, UCHE_TRAP_BASE 0x0001fffffffff000, UCHE_GMEM_RANGE_MAX 0x012ff000, UCHE_CACHE_WAYS 0x00800000, UCHE_GBIF_GX_CONFIG 0x010240e0, CP_PROTECT[0] 0x13fc0000, CP_PROTECT_CNTL 0xb. Registers outside the list also held their init values: RBBM_CLOCK_CNTL 0x8aa8aa82, RBBM_CLOCK_CNTL_SP0 0x02222222, RBBM_CLOCK_CNTL_TP0 0x22222220, UCHE_CMDQ_CONFIG 0x6690e, CP_APRIV_CNTL 0x6f. What restores those after a GX collapse was not observed. The stock kernel has no rwmmio events, so run9 has no trace of host writes at the GX power up. The list did not change at any read, so the host does not rewrite it at a resume. At a runtime resume the host writes all of 7.6 again (7.6, OBS run2).

GX GDSC values for comparison: 0x0022f801 in a boot where msm never ran [OBS run8 pre.txt], 0x00222801 off and 0xf8222800 on after the GMU has run [OBS run9]. 4.3 shows no host write to gpucc+0x905c.

No ring packet other than CP_ME_INIT names this buffer. Ring 0 (256 words) holds the address once, in CP_ME_INIT. Ring 2 (1024 words) does not hold it [OBS run9 ring0.txt, ring2.txt].

The list a driver must give CP_ME_INIT bit 6, little-endian 32-bit words in a 0x2000-byte zeroed buffer mapped read-write in TTBR1:

    word 0  0
    word 1  0
    word 2  1
    word 3  (C << 16) | (B << 8) | A
    then A pairs (offset, value), then B pairs (offset, value), then C triplets
    (CP_APERTURE_CNTL_HOST value, offset, value). Offsets are register word offsets.

Make the values the register values after the 7.6 init list, read back. For this GPU, A = 58, B = 16, C = 2, with the registers and order above. Which registers must be in part A and which in part B is not in the allowed sources. Linux puts the TPL1, SP, CP_DBG_ECO and CP_PROTECT registers in A, and the UCHE, RB and TPL1_DBG_ECO registers in B. Copy the order and the split.

7.4 One submission [OBS run2 ramwords.txt ring2, rd, devcore.txt, msmsub.txt]

The test submission was one IB of 4 words, a CP_MEM_WRITE of 0x600dc0de to bo+0x800 (bo at user GPU address 0x100000000). It completed and the marker read back [OBS run2 msmsub.txt]. The ring words below are the later kmscube submission at fence 0xffffff07 in ring 2, which has the same kernel wrapper around a larger IB (1177 words, as in the rd capture):

    CP_THREAD_CONTROL       0x80000001  (SYNC_THREADS, BR)
    CP_WAIT_TIMESTAMP       0, 0x0001000000001044, 0xffffff06   (wait for the previous fence)
    CP_THREAD_CONTROL       0x80000003
    CP_RESET_CONTEXT_STATE  0x0000000f
    CP_THREAD_CONTROL       0x80000003
    CP_EVENT_WRITE7         0x26 (LRZ_CACHE_FLUSH)
    CP_THREAD_CONTROL       0x80000001
    pkt4 RBBM_PERFCTR_SRAM_INIT_CMD (0x50e) = 1
    CP_SMMU_TABLE_UPDATE    TTBR0 0x0000000961bda000, ASID 0, CONTEXTIDR 0, CONTEXTBANK 0
    CP_MEM_WRITE            0x0001000000001850: 0x61bda000, 0x9, 0x6
    CP_THREAD_CONTROL       0x80000001
    CP_EVENT_WRITE7         0x31 (CACHE_CLEAN)
    CP_WAIT_REG_MEM         0x3, 0x50f, 0, 1, 1, 0
    CP_SET_PSEUDO_REG       (SMMU_INFO, 0, 0), (NON_SECURE_SAVE_ADDR, 0x0001000000855000), removed words
    CP_SET_AMBLE            0x0001000001087000, 0x0030000b
    CP_REG_TO_MEM           0x40080300 (RBBM_PERFCTR_CP[0], 2 words, 64-bit) to 0x0001000000001130
    CP_REG_TO_MEM           0x40080982 (CP_ALWAYS_ON_CONTEXT, 64-bit) to 0x0001000000001140
    CP_THREAD_CONTROL       0x00000003
    CP_SET_MARKER           0x101
    CP_INDIRECT_BUFFER      0x000000010040a000, 0x499 words
    CP_REG_TO_MEM           RBBM_PERFCTR_CP[0] to 0x0001000000001138
    CP_REG_TO_MEM           CP_ALWAYS_ON_CONTEXT to 0x0001000000001148
    pkt4 CP_SCRATCH[2] (0x885) = 0xffffff07
    CP_THREAD_CONTROL       0x00000001
    CP_EVENT_WRITE7         0x18 (CCU_INVALIDATE_DEPTH)
    CP_EVENT_WRITE7         0x19 (CCU_INVALIDATE_COLOR)
    CP_THREAD_CONTROL       0x00000002  (BV)
    CP_EVENT_WRITE7         0x08000031 (CACHE_CLEAN, WRITE_ENABLED), 0x000100000000104c, 0xffffff07
    CP_THREAD_CONTROL       0x00000001  (BR)
    CP_WAIT_TIMESTAMP       0, 0x000100000000104c, 0xffffff07   (BR waits for BV)
    CP_EVENT_WRITE7         0x88000031 (CACHE_CLEAN, WRITE_ENABLED, IRQ), 0x0001000000001044, 0xffffff07
    CP_THREAD_CONTROL       0x00000003
    CP_SET_MARKER           0x100
    CP_CONTEXT_SWITCH_YIELD 0, 0, 1, 0

Opcode 0x53 is CP_SMMU_TABLE_UPDATE on a7xx [XML pm4 A5XX-].

Which packets are for preemption: comparing this wrapper with the one-ring wrapper of 7.8, the preemption mode adds CP_SET_PSEUDO_REG, CP_SET_AMBLE and the final CP_CONTEXT_SWITCH_YIELD. Every other packet, including the TTBR copy (CP_MEM_WRITE to the memptrs), CP_SET_MARKER, the BV and BR timestamps, CP_SCRATCH[2] and the CP_EVENT_WRITE7 with IRQ, is in both [OBS run2 ramwords.txt ring2, OBS run3 ringread.txt]. The fence write is the CP_EVENT_WRITE7 with IRQ bit 31: it writes the fence to the ring's fence word and raises CP_CACHE_FLUSH_TS (7.7).

7.5 How the host starts the ring: preemption [OBS run2 612.863207 to 612.863406, 616.649428 to 616.649651]

Linux did not write CP_RB_WPTR for any submission. It wrote CP_RB_WPTR only at the ring start (7.3). For each submission it wrote, through the AHB fence (5.9):

    W GMU_PWR_COL_PREEMPT_KEEPALIVE = 1
    W CP_CONTEXT_SWITCH_SMMU_INFO = 0x0001000000c6d000           (ring 2 SMMU info record)
    W CP_CONTEXT_SWITCH_PRIV_NON_SECURE_RESTORE_ADDR = 0x0001000000855000   (ring 2 preemption record)
    W CP_CONTEXT_SWITCH_CNTL = 0x341                               (bit 0 starts the switch)

The CP then raised CP_SW (bit 8 of RBBM_INT_0_STATUS). The handler read CP_CONTEXT_SWITCH_CNTL = 0x340 (bit 0 cleared), and cleared both keepalives. So the write pointer for rings 1 to 3 is passed in the preemption record in memory. The record layout is open (12, item 9). msmsub and kmscube both went to ring 2 [OBS run2 devcore.txt]. The kernel had CP_CONTEXT_SWITCH_SMMU_INFO = 0 and the record at 0x23000 for ring 0 at the start [OBS run1 cold].

7.6 GPU hardware init register list [OBS run1 cold 102.498505 to 102.522880, OBS run2 612.86 repeat]

In order, after the OOB grant:

    GBIF_HALT = 0, RBBM_GBIF_HALT = 0
    RBBM_SECVID_TSB_CNTL = 0, RBBM_SECVID_TSB_TRUSTED_BASE = 0, _HI = 0, RBBM_SECVID_TSB_TRUSTED_SIZE = 0
    GPU_GMU_AO_GMU_CGC_MODE_CNTL = 0x20202, DELAY_CNTL = 0x10111, HYST_CNTL = 0x5555
    R RBBM_CLOCK_CNTL = 0
    hardware clock gating table:
        RBBM_CLOCK_CNTL_SP0 = 0x02222222        RBBM_CLOCK_CNTL2_SP0 = 0x22022222
        RBBM_CLOCK_HYST_SP0 = 0x003cf3cf        RBBM_CLOCK_DELAY_SP0 = 0x00000080
        RBBM_CLOCK_CNTL_TP0 = 0x22222220        RBBM_CLOCK_CNTL2_TP0 = 0x22222222
        RBBM_CLOCK_CNTL3_TP0 = 0x22222222       RBBM_CLOCK_CNTL4_TP0 = 0x00222222
        RBBM_CLOCK_HYST_TP0 = 0x77777777        HYST2_TP0 = 0x77777777, HYST3_TP0 = 0x77777777
        RBBM_CLOCK_HYST4_TP0 = 0x00077777
        RBBM_CLOCK_DELAY_TP0 = 0x11111111       DELAY2_TP0 = 0x11111111, DELAY3_TP0 = 0x11111111
        RBBM_CLOCK_DELAY4_TP0 = 0x00011111
        RBBM_CLOCK_CNTL_UCHE = 0x22222222       RBBM_CLOCK_CNTL2_UCHE = 0x00222222
        RBBM_CLOCK_HYST_UCHE = 0x00000444       RBBM_CLOCK_DELAY_UCHE = 0x00000222
        RBBM_CLOCK_CNTL_RB0 = 0x22222222        RBBM_CLOCK_CNTL2_RB0 = 0x01002222
        RBBM_CLOCK_CNTL_CCU0 = 0x00002220       RBBM_CLOCK_HYST_RB_CCU0 = 0x44000f00
        RBBM_CLOCK_CNTL_RAC = 0x25222022        RBBM_CLOCK_CNTL2_RAC = 0x00555555
        RBBM_CLOCK_DELAY_RAC = 0x00000011       RBBM_CLOCK_HYST_RAC = 0x00440044
        RBBM_CLOCK_CNTL_TSE_RAS_RBBM = 0x04222222
        RBBM_CLOCK_MODE2_GRAS (word 0x286) = 0x00000222
        RBBM_CLOCK_MODE_BV_GRAS = 0x00222222    RBBM_CLOCK_MODE_GPC = 0x02222223
        RBBM_CLOCK_MODE_VFD = 0x00222222        RBBM_CLOCK_MODE_BV_GPC = 0x00222222
        RBBM_CLOCK_MODE_BV_VFD = 0x00002222
        RBBM_CLOCK_HYST_TSE_RAS_RBBM = 0        RBBM_CLOCK_HYST_GPC = 0x04104004
        RBBM_CLOCK_HYST_VFD = 0                 RBBM_CLOCK_DELAY_TSE_RAS_RBBM = 0
        RBBM_CLOCK_DELAY_GPC = 0x00000200       RBBM_CLOCK_DELAY_VFD = 0
        RBBM_CLOCK_MODE_HLSQ = 0x00002222       RBBM_CLOCK_DELAY_HLSQ = 0
        RBBM_CLOCK_HYST_HLSQ = 0                RBBM_CLOCK_MODE_BV_LRZ = 0x55555552
        RBBM_CLOCK_HYST2_VFD (word 0x12f) = 0   RBBM_CLOCK_MODE_CP (word 0x260) = 0x00000222
    RBBM_CLOCK_CNTL = 0x8aa8aa82
    RBBM_ISDB_CNT = 0x182, RBBM_RAC_THRESHOLD_CNT = 0, RBBM_SP_HYST_CNT = 0
    RBBM_CLOCK_CNTL_GMU_GX = 0x222, RBBM_CLOCK_DELAY_GMU_GX = 0x111, RBBM_CLOCK_HYST_GMU_GX = 0x555
    RBBM_CLOCK_CNTL = 0x8aa8aa82 (again)
    RBBM_GBIF_CLIENT_QOS_CNTL = 0x02120212
    UCHE_GBIF_GX_CONFIG = 0x010240e0
    RBBM_PERFCTR_GPU_BUSY_MASKED = 0xffffffff
    UCHE_TRAP_BASE = 0x0001fffffffff000, UCHE_WRITE_THRU_BASE = 0x0001fffffffff000
    UCHE_GMEM_RANGE_MIN = 0x01000000, UCHE_GMEM_RANGE_MAX = 0x012fffff (reads back 0x012ff000)
    UCHE_CACHE_WAYS = 0x00800000
    CP_AHB_CNTL = 1
    RBBM_PERFCTR_CNTL = 1
    GMU_CX_GMU_POWER_COUNTER_SELECT_1 = 4, CP_PERFCTR_CP_SEL[0] = 0
    RB_NC_MODE_CNTL = 0xc10, TPL1_NC_MODE_CNTL = 0x10, SP_NC_MODE_CNTL = 0x420
    CP_APERTURE_CNTL_HOST = 0x1000, GRAS_NC_MODE_CNTL = 0, CP_APERTURE_CNTL_HOST = 0x2000,
    GRAS_NC_MODE_CNTL = 0, CP_APERTURE_CNTL_HOST = 0   (the GRAS write is made once per pipe)
    UCHE_MODE_CNTL = 0, RBBM_NC_MODE_CNTL = 1
    RBBM_INTERFACE_HANG_INT_CNTL = 0x40cfffff
    UCHE_CLIENT_PF = 0x81
    TPL1_BICUBIC_WEIGHTS_TABLE_0..4 = 0, 0x3fe05ff4, 0x3fa0ebee, 0x3f5193ed, 0x3f0243f0
    GPU_GMU_AO_GPU_CX_BUSY_MASK = 0xff000000
    GMU_CX_GMU_POWER_COUNTER_SELECT_0: R 0, W 0x20. GMU_CX_GMU_POWER_COUNTER_ENABLE = 1
    CP_PROTECT_CNTL = 0xb
    CP_PROTECT[0..31]:
        0x13fc0000 0x0160050b 0x8000050e 0x80000510 0x80000534 0x027405fb 0x87a40699 0x802008a0
        0x809008ab 0x800408de 0x052c08e7 0x81340900 0x82c8098d 0x86f80a41 0x80040df0 0x80000e01
        0x80200e07 0x830c3c00 0x7ffc3cc4 0x873c8630 0x80008e00 0x80008e08 0x807c8e50 0x8a008e80
        0x876c9624 0x80009e40 0x80349e64 0x861c9e78 0x873ca630 0x8000ae02 0x803cae50 0x800cae66
    words 0x870 to 0x87c and 0x87f (CP_PROTECT continues past index 31 on this GPU, no XML name):
        0x870 0x800cae6f   0x871 0x800cb604   0x872 0xbffcec00   0x873 0x7ffcfc00
        0x874 0x814d8400   0x875 0x00118454   0x876 0xfffd8459   0x877 0xfffda459
        0x878 0xfffdc459   0x879 0x910df400   0x87a 0x01edf844   0x87b 0x8001f860
        0x87c 0x80a9f878   0x87f 0x8001f8c0   (0x87d and 0x87e are not written, read 0)
    UCHE_CMDQ_CONFIG = 0x6690e
    CP_APRIV_CNTL = 0x6f, CP_BV_APRIV_CNTL (word 0xad0) = 0xf, CP_LPAC_APRIV_CNTL (word 0xb31) = 0xf
    RB_CMP_DBG_ECO_CNTL: R 0x4000, W 0x4800
    RBBM_INT_0_MASK = 0x33d283c2
    secure calls (8.3)
    CP_SQE_INSTR_BASE = 0x0001000001088000
    CP_RB_BASE = 0x0001000000003000, CP_RB_CNTL = 0x20c
    CP_RB_RPTR_ADDR = 0x000100000109b000
    CP_BV_RB_RPTR_ADDR = 0x0001000000000008
    CP_CONTEXT_SWITCH_SMMU_INFO = 0
    RB_CONTEXT_SWITCH_GMEM_SAVE_RESTORE_ENABLE = 1
    CP_SQE_CNTL = 1
    (a read back of CP_PROTECT, UCHE and NC registers, and the aperture writes again)
    ring start packets (7.3)

There was no RBBM_SECVID_TSB_ADDR_MODE_CNTL write [OBS run1 cold]. The run2 resumes repeated the same list [OBS run2 612.862735 to 612.862878].

7.7 Interrupts [OBS run1 cold, OBS run2 612.863386, XML a6xx.xml]

The GPU interrupt is SPI 300 ("gpu-irq"). RBBM_INT_0_MASK = 0x33d283c2 enables:

    bit 1   CP_AHB_ERROR            bit 17  CP_RB_DONE_TS
    bit 6   RBBM_ATB_ASYNCFIFO_OVERFLOW   bit 20  CP_CACHE_FLUSH_TS
    bit 7   RBBM_GPC_ERROR          bit 22  RBBM_ATB_BUS_OVERFLOW
    bit 8   CP_SW                   bit 23  RBBM_HANG_DETECT
    bit 9   CP_HW_ERROR             bit 24  UCHE_OOB_ACCESS
    bit 15  PM4CPINTERRUPT          bit 25  UCHE_TRAP_INTR
                                    bit 28  TSBWRITEERROR
                                    bit 29  SWFUSEVIOLATION

[CALC from the mask and the A6XX_RBBM_INT_0_MASK bitset, A7XX names]

The handler for one submission [OBS run2 612.863386]:

    W GMU_GMU_PWR_COL_KEEPALIVE = 1
    R GMU_AO_AHB_FENCE_CTRL = 0
    R RBBM_INT_0_STATUS = 0x00100100   (CP_SW for the preemption, CP_CACHE_FLUSH_TS for the fence)
    W RBBM_INT_CLEAR_CMD = 0x00100100
    R CP_CONTEXT_SWITCH_CNTL = 0x340
    W GMU_PWR_COL_PREEMPT_KEEPALIVE = 0, GMU_GMU_PWR_COL_KEEPALIVE = 0

The HFI and GMU interrupts (SPI 304 and 305) did not fire in any run. Linux polls for HFI acknowledgements and the OOB grant [OBS run2 interrupts-before.txt, interrupts-after.txt].


7.8 A first driver: one ring, no preemption [OBS run3, XML a6xx.xml, XML pm4]

Linux has a module parameter enable_preemption (1 on, 0 off, -1 auto, the default), found in the `modinfo msm` parameter list and /sys/module/msm/parameters [OBS run3 enable_preemption.txt]. run3 loaded msm with enable_preemption=0. MSM_PARAM_PRIORITIES was then 3, so there is one ring with three priority levels [OBS run3 params.txt, CALC]. Everything below is from run3 unless it says otherwise.

Kernel GPU address space in this mode (TTBR1, offsets from 0x0001000000000000) [OBS run3 kernelmap.txt]:

    0x00000  0x1000   read-write  memptrs: +0x0 read pointer, +0x4 fence, +0x8 BV read pointer,
                                  +0xc BV fence, +0x90 to +0xcf the per-submission counter samples,
                                  +0x810 the per-process TTBR copy
    0x01000  0x8000   read-only   ring 0 (32 KB)
    0x09000  0x13000  read-only   SQE, CP_SQE_INSTR_BASE = 0x0001000000009000
    0x1c000  0x3000   read-write  CP_RB_RPTR_ADDR shadow at +0x0, ME_INIT target at +0x1000

There are no preemption records or SMMU info records [OBS run3 kernelmap.txt].

Registers at each GPU start, after the list of 7.6 [OBS run3 64.412701 to 64.412710]:

    CP_SQE_INSTR_BASE = 0x0001000000009000
    CP_RB_BASE = 0x0001000000001000
    CP_RB_CNTL = 0x20c
    CP_RB_RPTR_ADDR = 0x000100000001c000
    CP_BV_RB_RPTR_ADDR = 0x0001000000000008
    CP_SQE_CNTL = 1

There is no CP_CONTEXT_SWITCH_SMMU_INFO and no RB_CONTEXT_SWITCH_GMEM_SAVE_RESTORE_ENABLE write in this mode [OBS run3 named.txt]. The read pointer and the write pointer start at 0 at each GPU start. The first submission after each resume was written at ring word 12 (CP_RB_WPTR = 0x6c). One submission in run3 followed another while the GPU stayed on, and was written after it without a restart (see "Second submission on a ring that is not empty" below) [OBS run3 named.txt, CP_RB_WPTR values 0xa, 0xc, 0x6c and 0xa5].

Ring start, 12 words [OBS run3 ringread.txt 0x0000 to 0x002c]:

    CP_THREAD_CONTROL       0x08000000
    CP_ME_INIT (7 words)    0x0000014b, 0x00000003, 0x20000000, 0x00000002, 0x0001d000,
                            0x00010000, 0x80000000
                            -- W CP_RB_WPTR = 0xa
    CP_SET_SECURE_MODE      0
                            -- W CP_RB_WPTR = 0xc

At the first start after load the zap PAS calls (8.2) come between the two CP_RB_WPTR writes, as with preemption on [OBS run3 trace, one INIT_IMAGE with five resumes, MEM_SETUP, AUTH_AND_RESET]. After each CP_RB_WPTR write the host read GMU_AHB_FENCE_STATUS (0x10), GPU_GMU_AO_GPU_CX_BUSY_STATUS until 0x71000000, RBBM_STATUS (1) and RBBM_INT_0_STATUS (0). Then it released the OOB (GMU_HOST2GMU_INTR_SET = 0x80000000) [OBS run3 64.412712 to 64.412747].

One submission, 96 words from ring word 12, the kmscube frame at fence 0xffffff04 [OBS run3 ringread.txt 0x0030 to 0x01ac]:

    CP_THREAD_CONTROL       0x80000001
    CP_WAIT_TIMESTAMP       0, 0x0001000000000004, 0xffffff03    (the previous fence)
    CP_THREAD_CONTROL       0x80000003
    CP_RESET_CONTEXT_STATE  0x0000000f
    CP_THREAD_CONTROL       0x80000003
    CP_EVENT_WRITE7         0x26 (LRZ_CACHE_FLUSH)
    CP_THREAD_CONTROL       0x80000001
    pkt4 RBBM_PERFCTR_SRAM_INIT_CMD (0x50e) = 1
    CP_SMMU_TABLE_UPDATE    TTBR0 0x000000095f96b000, ASID 0, CONTEXTIDR 0, CONTEXTBANK 0
    CP_MEM_WRITE            0x0001000000000810: 0x5f96b000, 0x9, 0x5
    CP_THREAD_CONTROL       0x80000001
    CP_EVENT_WRITE7         0x31 (CACHE_CLEAN)
    CP_WAIT_REG_MEM         0x3, 0x50f, 0, 1, 1, 0
    CP_REG_TO_MEM           0x40080300 to 0x0001000000000090
    CP_REG_TO_MEM           0x40080982 to 0x00010000000000a0
    CP_THREAD_CONTROL       0x00000003
    CP_SET_MARKER           0x101
    CP_INDIRECT_BUFFER      0x000000010040a000, 0x499 words
    CP_REG_TO_MEM           0x40080300 to 0x0001000000000098
    CP_REG_TO_MEM           0x40080982 to 0x00010000000000a8
    pkt4 CP_SCRATCH[2] (0x885) = 0xffffff04
    CP_THREAD_CONTROL       0x00000001
    CP_EVENT_WRITE7         0x18 (CCU_INVALIDATE_DEPTH)
    CP_EVENT_WRITE7         0x19 (CCU_INVALIDATE_COLOR)
    CP_THREAD_CONTROL       0x00000002
    CP_EVENT_WRITE7         0x08000031, 0x000100000000000c, 0xffffff04   (BV fence)
    CP_THREAD_CONTROL       0x00000001
    CP_WAIT_TIMESTAMP       0, 0x000100000000000c, 0xffffff04   (BR waits for BV)
    CP_EVENT_WRITE7         0x88000031, 0x0001000000000004, 0xffffff04   (fence with IRQ)
    CP_THREAD_CONTROL       0x00000003
    CP_SET_MARKER           0x100
                            -- W CP_RB_WPTR = 0x6c (12 + 96 words), through the fence retry (5.9)

The CP_MEM_WRITE third data word was 5 here and 6 in run2. Its meaning is not known. The five CP_REG_TO_MEM packets sample counters for the profiling records and can be left out by a first driver [CALC: no packet reads them back, OBS run3 ringread.txt]. That is not tested.

Fence interrupt [OBS run3 64.413033 to 64.413047]: about 110 us after the CP_RB_WPTR write, SPI 300 fired. The handler wrote GMU_GMU_PWR_COL_KEEPALIVE = 1, read GMU_AO_AHB_FENCE_CTRL (0), read RBBM_INT_0_STATUS = 0x00100000 (CP_CACHE_FLUSH_TS only, no CP_SW in this mode), wrote RBBM_INT_CLEAR_CMD = 0x00100000, and wrote GMU_GMU_PWR_COL_KEEPALIVE = 0. The memptrs fence word then held the new fence [OBS run3 ringread.txt memptrs, 0xffffff05 at the end of the run]. The GPU suspended about 67 ms after the last fence [OBS run3 64.413161 to 64.480225].

Second submission on a ring that is not empty [OBS run3 72.739552 to 72.759284, ringread.txt 0x01b0 to 0x01ff]. With power/control = on, the ring start (0xa, 0xc) and a first kmscube submission (0x6c) came at 72.7395 to 72.7399, with its fence irq at 72.740578. At 72.758443 the host wrote CP_RB_WPTR = 0xa5 with no ring start before it. That is a 57-word submission at ring words 0x6c to 0xa4 (byte offset 0x1b0). The write was dropped and retried 19 times before the fence accepted it (5.9), and its fence irq came at 72.759284. The ring read stopped at byte 0x01ff, so only its first 20 words were read:

    CP_THREAD_CONTROL       0x80000001
    CP_REG_TO_MEM           0x40080300 to 0x00010000000000b0
    CP_REG_TO_MEM           0x40080982 to 0x00010000000000c0
    CP_THREAD_CONTROL       0x00000003
    CP_SET_MARKER           0x101
    CP_INDIRECT_BUFFER      0x000000010040a000, 0x6b8 words
    CP_REG_TO_MEM           0x40080300 to ... (cut off at 0x01ff)

It has no CP_WAIT_TIMESTAMP, CP_RESET_CONTEXT_STATE, LRZ flush or CP_SMMU_TABLE_UPDATE before the IB. That agrees with a second submission from the same context, which does not need to switch the page table [CALC, 57 = 96 - 39 words]. The other 37 words were not read (12, item 15). The IB address is the same as in the first submission, and the size is 0x6b8.

Untested in this mode: the ring wrap, and a submission without CP_SMMU_TABLE_UPDATE from a kernel-only context.

7.8.1 pdvktri on Linux: lost 16x4 blocks [OBS run10 results.txt, results-b.txt, blocks.txt]

run10 built pdvktri (src/Tools/pdvktri/pdvktri.c) for Linux and ran it on turnip from nixpkgs Mesa 26.3.1, with the stock msm. PureDarwin uses Mesa 26.1.6. The correct image has 1352 covered pixels, the same as the "linux" value in pdvktri. In the results its md5 starts with 1d3b1a23a603. Each output was compared with it in 16x4 blocks (blocks.py).

    case                                          runs  correct  lost blocks
    default, GPU runtime suspended before each      100        2           98
    TU_DEBUG=sysmem, GPU suspended before each       50        0           50
    default, two other pdvktri loops in parallel     50       42            8
    with a barrier (below), suspended before each   100      100            0
    (50 default and 50 TU_DEBUG=sysmem)

In every failure the wrong pixels are only clear colour, and each affected 16x4 block is lost as a whole. The image is 4 blocks wide and 16 blocks high. A failure lost 1 to 32 blocks, median 11, and the blocks are in the triangle's rows. pdvktri's own check passed one sysmem run (sysmem-36) that lost one block with one triangle pixel in it. So pdvktri's check alone can miss a small loss. Linux shows the same 16x4 block loss as PureDarwin, at a higher rate when the GPU comes out of runtime suspend before each run. The GPU frequency at the failures was 687 MHz or 1250 MHz. In the parallel load case it was 300 MHz [OBS run10 results.txt, trans_stat.txt].

Cause in the test [CALC, Vulkan specification]. pdvktri records the render pass, then vkCmdCopyImageToBuffer, with no barrier between them and no subpass dependency to VK_SUBPASS_EXTERNAL. The implicit external dependency at the end of a render pass has dstStageMask BOTTOM_OF_PIPE and dstAccessMask 0. So the copy is not ordered after the color attachment writes. The scratch copy pdvktri-barrier.c adds one vkCmdPipelineBarrier before the copy: COLOR_ATTACHMENT_OUTPUT to TRANSFER, COLOR_ATTACHMENT_WRITE to TRANSFER_READ. With it, all 100 runs were correct, in both modes. The linear mode already has a barrier from COLOR_ATTACHMENT_WRITE, and it passes on PureDarwin. The PureDarwin results with TU_DEBUG=flushall and syncdraw (0 failures) fit this. So a PureDarwin failure of the copy mode is not a kernel driver fault. Fix the test, then run it again on PureDarwin.

8. Firmware and secure calls [WHENCE, DT, OBSD, OBS]

8.1 Files [WHENCE, OBS stock]

    qcom/gen70500_sqe.fw                   77332 bytes, sha256 05ae89e6dea62268cec3f4abb5d7d6db2c95270ff105fd056f77262e39d2e527
    qcom/gen70500_gmu.bin                  81312 bytes, sha256 5dfba247d548cabcb892ffa716e8dc82a345fd54b5dbae46ba523230e7ae37dd
    qcom/x1e80100/gen70500_zap.mbn         12088 bytes, sha256 abaef522...0b26 (not used on this laptop)
    qcom/x1e80100/LENOVO/83ED/qcdxkmsuc8380.mbn   12088 bytes, sha256 31a3143b19b809b1eac200630ad9b50d0893a4820ba9e2cc5a03c0796f592da9

Sizes and hashes are of the decompressed files. The zap file used is the one named by the DT firmware-name (the Lenovo signed one).

Licences [WHENCE]: the gen70500 GPU firmware block and the Lenovo 83ED zap shader entry are both "Redistributable. See LICENSE.qcom and NOTICE.qcom for details". These files are not stored in the PureDarwin tree. The image copies them from linux-firmware with LICENSE.qcom and NOTICE.qcom, and PureDarwin loads them at first open from:

    /Library/Firmware/qcom/gen70500_sqe.fw
    /Library/Firmware/qcom/gen70500_gmu.bin
    /Library/Firmware/qcom/x1e80100/LENOVO/83ED/qcdxkmsuc8380.mbn

LICENSE.qcom allows the binaries to be redistributed only in binary form, only for platforms with Qualcomm chipsets, with the licence text included and the notices kept intact. It also forbids reverse engineering, disassembling or decompiling them. So nobody on this project looks inside these files. The zap program headers in 8.2 are ELF headers only, which a loader must read.

8.2 Zap PAS sequence [OBS run1 cold 102.50 to 102.52, OBSD]

Only at the first start after load, after the CP_ME_INIT has run (CP_RB_WPTR = 0xa and idle) and before CP_SET_SECURE_MODE:

    1. 0x42000201  PAS INIT_IMAGE      args 0xd, 0x82fd3000 (the image's metadata in DMA memory)
                   resumed five times, about 4 ms apart, ret 0 after 19.7 ms
    2. 0x42000202  PAS MEM_SETUP       args 0xd, 0x8d9fe000, 0x1000, ret 0
    3. 0x42000205  PAS AUTH_AND_RESET  args 0xd, ret 0 after 0.86 ms

PAS id 0xd. The service numbers follow the SMCCC convention in [OBSD]: 0x42000000 | (service << 8) | command, service 2 is PAS. Later resumes and the recovery after a hang did not load the zap again [OBS run2 624.8792]. run3 made the same three calls at its first start, again with five resumes. Only the metadata address differed (0xa1392000), because it is a new DMA buffer each load [OBS run3 60.647726 to 60.672444].

The image [OBS run3 zap program headers, read on methuss, headers only]. qcdxkmsuc8380.mbn is a 32-bit ELF (class 1, machine 164) with three program headers:

    ph0  type 0 (null), offset 0x0,    filesz 0x94,  flags 0x07000000   the ELF and program headers
    ph1  type 1 (load), offset 0x1000, paddr 0x1000, filesz 0x430, memsz 0x430, flags 0x08000007
    ph2  type 0 (null), offset 0x2000, filesz 0xf38, flags 0x02000000   the hash segment

How a loader uses it, by [OBSD] qcpas.c and the PureDarwin tree code (pd_msm_a6xx.c a6xx_zap, PDQcomPAS.cpp):

- The metadata buffer holds ph0's bytes followed by the hash segment's bytes (0x94 + 0xf38 = 0xfcc bytes) [CALC], in physically contiguous memory, cleaned from the data cache. Its physical address is the second INIT_IMAGE argument. The hash segment is the first segment after ph0 whose flags have type 2 in bits 26:24 (0x02000000).
- The load range runs from the lowest paddr of the load segments (0x1000) to the highest paddr + memsz, rounded up to 4 KB (0x2000). Its size, 0x1000, is the third MEM_SETUP argument [CALC, agrees with the observed 0x1000]. The range is placed at the start of the gpu-microcode region (0x8d9fe000), so ph1 goes at region + (0x1000 - 0x1000) = 0x8d9fe000. Bytes from filesz to memsz are zero.
- The segment is copied after MEM_SETUP and before AUTH_AND_RESET.

A yielding call that is interrupted returns with x0 = 1. The caller repeats the call with x0 = 1 (the trace shows smc_id 0x00000001 with the same arguments) until it returns a final result [OBS run1 cold 102.504055 to 102.521027, OBSD]. The PureDarwin scm_call in the tree handles this. The x1 argument-info words (0x82 for INIT_IMAGE, 0x3 for MEM_SETUP, 0x1 for AUTH_AND_RESET in the a690 spec) are not shown by the tracepoint on this kernel.

8.3 Secure calls at every GPU start [OBS run1 cold 102.5222, OBS run2 612.862774, 624.879173]

    0x42000601  svc 6 (info), cmd 1 (is call available), arg 0x02000c1b, res0 1
    0x42000c1b  svc 0xc, cmd 0x1b, args 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff, ret 0

Both come after RBBM_INT_0_MASK and before CP_SQE_INSTR_BASE. The second call's name is not in the allowed sources (12, item 10). Make it with the same arguments, and continue if it is not available.


9. msm uapi params [UAPI, OBS stock msmparams]

    MSM_PARAM_GPU_ID           0
    MSM_PARAM_GMEM_SIZE        0x300000
    MSM_PARAM_CHIP_ID          0x0000000743050c01
    MSM_PARAM_MAX_FREQ         1250000000
    MSM_PARAM_GMEM_BASE        0
    MSM_PARAM_PRIORITIES       12
    MSM_PARAM_SUSPENDS         2415 at the time of reading
    MSM_PARAM_SYSPROF          EINVAL (write only)
    MSM_PARAM_COMM, CMDLINE    EINVAL (write only)
    MSM_PARAM_VA_START         0x100000000
    MSM_PARAM_VA_SIZE          0xffff00000000
    MSM_PARAM_HIGHEST_BANK_BIT 17
    MSM_PARAM_RAYTRACING       0
    MSM_PARAM_UBWC_SWIZZLE     6
    MSM_PARAM_MACROTILE_MODE   1
    MSM_PARAM_UCHE_TRAP_BASE   0x0001fffffffff000
    MSM_PARAM_HAS_PRR          1
    MSM_PARAM_AQE              0

Driver version 1.13.0. Submit queues with priority 0 to 3 were accepted. The first BO got GPU address 0x100000000 [OBS stock msmparams, msmsub]. Priorities 12 = 4 rings x 3 levels [CALC]. UCHE_TRAP_BASE is the value written in 7.6.


10. Hang and devcoredump [OBS run2 hang, devcore.txt, crashdec.txt]

10.1 Detection and recovery

The hang test submitted CP_WAIT_REG_MEM for a value that never arrives, then the marker write. Linux reported "hangcheck detected gpu lockup rb 2", completed fence 4294967045, submitted fence 4294967046, then "hangcheck recover", about 3.4 s after the submission [OBS run2 dmesg-after.txt 623.457, trace 620.049]. The check is made from the fence memory: there was no register poll between the submission and the dump [OBS run2 620.0491 to 623.7436].

Recovery, in order [OBS run2 623.7436 to 624.8793]:

    1. register dump through the host (GMU, GPU, indexed and debug registers). Reads of the SQE,
       BV and LPAC microcode debug ports return firmware words (CP_SQE_UCODE_DBG, CP_BV_SQE_UCODE_DBG,
       CP_SQE_AC_UCODE_DBG). Those reads were removed from the captures
    2. CP_CHICKEN_DBG = 4 and CP_BV_CHICKEN_DBG = 4 around the memory pool reads, then 0
    3. 166 runs of the CP crash dumper:
         R GMU_SPTPRAC_PWR_CLK_STATUS (0: GX on)
         W CP_CRASH_DUMP_SCRIPT_BASE = 0x000100000109e000, W CP_CRASH_DUMP_CNTL = 1
         poll CP_CRASH_DUMP_STATUS until bit 1 (0x1, then 0x2, about 100 us)
         W CP_CRASH_DUMP_CNTL = 0
    4. TLB invalidates by address on CB0 (CB0_TLBIVAL), CB0_TLBSYNC
    5. read RBBM_SNAPSHOT_STATUS and the SECVID registers, W CP_SQE_CNTL = 3
    6. about 1 s later, the forced shutdown (4.6) and a full start (4.3, 6.2, 5.2, 7.6, 7.3)
       without the zap load

At the dump RBBM_STATUS was 0x00800005 (GPU_BUSY_IGN_AHB, CP_BUSY, CP_AHB_BUSY_CX_MASTER), CP_RB_RPTR 0x4a, CP_RB_WPTR 0x76, CP_IB1_BASE 0x100000000, CP_IB1_REM_SIZE 0, CP_HW_FAULT 0, CP_INTERRUPT_STATUS 0, CP_PROTECT_STATUS 0 [OBS run2 crashdec.txt]. The wait fence completed after recovery without the marker (marker 0) [OBS run2 msmhang.txt].

10.2 devcoredump layout [OBS run2 devcore.txt, CRASHDEC]

Top-level keys in order: kernel, module, time, comm, cmdline, gpu-initialized, revision ("0 (43050c01)"), rbbm-status, ringbuffer (per ring: id, iova, last-fence, retired-fence, rptr, wptr, size, data), bos (iova, size, flags, name), gmu-log (iova 0x60004000, size 16384, data), gmu-hfi (iova 0x60008000, size 16384, queue-history[0..2] with 8 recent read indexes each, data), gmu-debug (iova 0x60400000, size 28672), registers, registers-gmu, indexed-registers, shader-blocks, clusters, debugbus.

Data blocks are ascii85 ("!!ascii85 |", "z" for a zero word). crashdec from Mesa reads the file and decodes the HFI queues by name. It stopped with a fault inside the clusters section of this dump after 22775 lines [OBS run2 crashdec.txt]. The sections before that decoded in full.

The ring data of rings 0 and 2 and two indexed register blocks (CP_ROQ_DBG, CP_MEM_POOL_DBG, and two unnamed ones) held firmware words and were removed from the copy [OBS run2 devcore-strip.log].


11. Observation runs [OBS]

Test equipment: methuss, Lenovo Yoga Slim 7x 83ED, NixOS, Linux 7.3.8 built with rwmmio tracepoints ("yoga-mmio"), booted from a one-shot ESP entry with msm blacklisted, systemd.unit=multi-user.target, iomem=relaxed. Mesa 26.3.1 userspace for kmscube. Mesa f725b21c8d5c for crashdec, cffdump and the XML.

- stock (13:45 boot, stock kernel): msmparams, DT live read, firmware hashes, msmsub on the stock driver. A read of /sys/bus/nvmem/devices/qfprom0/nvmem at the speed bin offset reset the laptop (about 13:52). Do not repeat it.
- run1 attempt1-gpucc: an earlier boot with gpucc blacklisted. The gpucc probe writes in 4.2 come from it. The SMMU then failed to probe (deferred probe timeout), so gpucc and the SMMU must not be held back.
- run1 cold (boot at 14:59): ftrace instance with rwmmio_write, rwmmio_post_read, qcom_scm, clk, rpm, interconnect, irq, regmap and devfreq events, then `modprobe msm` at 101.763 and kmscube. cpu0 lost events before 108.097 because a kworker polled GPU_GMU_CX_GMU_RPMH_POWER_STATE about 956000 times. The cold start ran on other CPUs and is complete. After the run, the CB0 and CB1 page tables were walked from RAM (gmumap.txt, kernelmap.txt) and the SQE and GMU copies compared by SHA-256 against the files (gpuwalk sqe, gmucmp). Only hashes and equality were printed.
- run2 (same boot, 612.8 to 640.9): the same events with the polled address filtered out, no overruns. One msmsub submission (612.8355), an rd capture of kmscube with x1e-capture reads before, during and after, one forced hang with msmsub hang (620.0299), the devcoredump, and the power off. Then a second kmscube with the GPU runtime power held on, for x1e-capture of the CX side (regs-cx-busy.txt). Ring, amble and memptrs words were read from RAM with the firmware filter (ramwords.txt).

- run3 (boot at 15:41, reboot 1 of fix round 1): the same events, `modprobe msm enable_preemption=0`, with the poll address filtered out after the load, no overruns. One msmsub submission (64.4087), an rd capture of kmscube, then kmscube with power/control = on and x1e-capture --gx (which skipped the GPU window: the GX GDSC read off at each check). Ring 0 and memptrs were read from RAM through the allow-list filter: a word is removed only when it is in an aligned four-word run of a firmware file and does not have a ring shape (a PM4 header at a packet boundary, a value up to 0xff, 0x00010000, or the low half of a 0x0001xxxxxxxxxxxx address). No word of ring 0 or memptrs matched a firmware run [OBS run3 ringread.txt]. The filter keeps a word that matches a firmware run when it also has a ring shape. So a later run must check the "kept by shape" count by hand and look at each kept word. run3 kept none (count 0).
- run4 (boot at 19:33, mmio kernel, one-shot entry, removed afterwards): the same events, a cold `modprobe msm` with default parameters, then power/control = on and tcmcmp (a read-only /dev/mem tool, 32-bit reads, it checks power/control and the CX GDSC before each read and prints only equality counts) on the ITCM and DTCM windows, with kmscube running and again idle. Then x1e-capture of the CX side.
- run5 (24 December, boot at 10:40, mmio kernel, one-shot entry, removed afterwards): rwmmio, regmap, clk, rpm, interconnect and rpmh events, a cold `modprobe msm`, then x1e-regdump of gcc and gpucc, clk_summary, the genpd and interconnect summaries and cmd-db, before the load, suspended, held on and idle, held on with kmscube, and suspended again. run5b, the same boot: gpucc and the apps RSC TCS words in the same states. Raw captures are in the session scratch directory obs5/.
- run7 (24 December, boot at 11:31, mmio kernel, one-shot entry with trace_event=rpmh:rpmh_send_msg,rpmh:rpmh_tx_done and trace_buf_size=16M added, removed afterwards): every rpmh event from 0.10 s to 45 s, no overruns, the live DT of the apps RSC, cmd-db, the first 0x800 bytes of the cmd-db region and the drv-2 TCS words. msm was not loaded. Raw captures are in obs7/.
- run6 (24 December, boot at 11:13, mmio kernel, one-shot entry, removed afterwards): gpucc 0x5000 to 0x9ffc before the first msm load of the boot, then a traced `modprobe msm`, and the same words suspended and held on. Raw captures are in obs6/.
- run8 (24 December, boot at 11:58, mmio kernel, one-shot entry with clk_ignore_unused and pd_ignore_unused added, removed afterwards): the SMMU power/control set to on, x1e-regdump of gcc, gpucc and the apps RSC, then a /dev/mem write tool that did the PureDarwin GMU power up (4.10). It could write only the registers of 4.3, 4.4 and 5.2 steps 1 and 2, the RSCC and PDC words of 5.2, and the TCM windows. It read the GMU firmware file at run time. Progress went over ssh, line by line, into run8.txt. Raw captures are in obs8/.
- run9 (24 December, boot at 19:33, stock kernel and stock boot entry, graphical target with msm loaded at boot, no boot entry change): the SMMU power/control set to on, CB0_TTBR1 (smmu+0x20028) read through the kernel ioremap of the SMMU with bpftrace, then the CP_ME_INIT bit 6 buffer, ring 0 and ring 2 read from RAM through the TTBR1 walk and the allow-list filter. The buffer was read at six points (7.3.1). The GX GDSC was sampled through the gpucc ioremap with the GPU held on, then one `msmsub hang`, and its devcoredump went through strip-ucode (4 blocks removed). Before the first read the GPU had already started and suspended many times for the desktop. A read at the first GPU start needs a boot with msm not loaded, so a boot entry change, and was not done. Caution: the SMMU power/control was still on during the hang recovery. The recovery reported that CX did not collapse, and the hang IB ran on and faulted (about 28000 faults per second) until a second recovery, started by a normal msmsub about 225 s later, cleared it. Set the SMMU power/control back to auto before a forced hang. Raw captures are in ~/.local/share/puredarwin-yoga/gpu-captures/run9.
- run10 (24 December, boot at 20:11, stock kernel and stock boot entry, no boot entry change): pdvktri built in /root/pd-yoga-gpu-tools/run10 with nixpkgs glslang, gcc, vulkan-headers and vulkan-loader 1.4.363, run on freedreno_icd (Mesa 26.3.1). There were 200 runs of the unchanged test and 100 of the barrier copy (7.8.1). No rd capture was made, because the loss reproduced on Linux. Raw captures, all ppm files included, are in ~/.local/share/puredarwin-yoga/gpu-captures/run10.

Raw captures are kept outside the tree in ~/.local/share/puredarwin-yoga/gpu-captures/run1, run2, run3 and run4. The dmesg copies were stripped of Linux function names.

tools/x1e-capture/x1e-capture.c reads the registers in this spec through /dev/mem, read only. It finds its windows by compatible. Before every read of a CX window (gmu, rscc, pdc, smmu) it checks that /sys/bus/platform/devices/<gpu>/power/control is "on" and that gpucc+0x9108 bit 31 is set. With --gx it also checks, before every read of the GPU window, that the GX GDSC (gpucc+0x905c bit 31) is on and that GMU_SPTPRAC_PWR_CLK_STATUS (gmu+0x14340) bits 1:0 are 0. A window that fails a check is skipped and the reason printed. Set power/control to on and start a GPU program first, run it, then set power/control back to auto. Run it again on PureDarwin and compare.

tools/x1e-capture/x1e-regdump.c dumps any other window word by word through /dev/mem, read only, 32-bit reads. It refuses the GPU, GMU, RSCC and SMMU windows, and it prints "bus error" for a word whose read aborts.


12. Open items

1.  GX register values at runtime. In run3, x1e-capture --gx with power/control = on and kmscube running found the GX GDSC off at every check, because the GMU collapses GX between frames (5.9). Capture: the same with a GPU load that keeps the GPU busy without gaps (a compute loop), or with an OOB held by the driver under test.
2.  Closed by run4 (5.1, 5.2). The ITCM and DTCM blocks are in the TCM windows by the a690 rule. Still open: why a host write to GMU_CM3_ITCM_START froze the SoC under PureDarwin. Linux does steps 1 and 2 of 5.2 (AO interrupt clear and mask, cx_mem+0xe4, FALNEXT_INTF and FAL_INTF) before its TCM copy. Test: in PureDarwin, do steps 1 and 2 first, then read one ITCM word, then write one.
3.  How the two low bytes of each PERF_TABLE vote word are made (0x0201 to 0x0b0b). Capture: a boot with a different speed bin, or the RPMh arc tables from cmd-db, compared with the votes.
4.  How the BW_TABLE BCM addresses and votes are made from cmd-db and the OPP bandwidths. Capture: read cmd-db for the BCM names behind 0x50000, 0x50004, 0x5002c and 0x50068, and compare the votes with the OPP peak bandwidths.
5.  Names and fields of HFI messages 7 (ACD) and 11. Capture: a boot with ACD off in the DT, to see which words change.
6.  Why Linux polled GPU_GMU_CX_GMU_RPMH_POWER_STATE for about 650 ms at 108.1 in run1 and then used the forced shutdown. Capture: a trace of the same window with the poll address kept and a larger buffer on cpu0.
7.  The SMMU writes to smmu+0x6008/0x600c (0x8_c8b46000) when a process table is installed, the CB0_ACTLR bit 5 change, and the sCR0 and TCR2 read-back differences. Capture: read IDR and implementation registers before and after, and check if a hypervisor owns stage 2.
8.  CP_ME_INIT word meanings other than bit 6. Bit 6 is closed by run9: its target is the power-up register list of 7.3.1 (header, counts, pairs and triplets). Still open: the meaning of header words 0 to 2 (0, 0, 1), why part A and part B are separate lists, and the meaning of the other ME_INIT words. The four CP_SET_PSEUDO_REG words are closed by run9: (NON_PRIV_SAVE_ADDR, 0) and the COUNTER id (7.3). Also open: what restores registers that are not in the list (the HWCG table, UCHE_CMDQ_CONFIG, CP_APRIV_CNTL) after a GX collapse (7.3.1). Capture: an mmio-kernel boot with rwmmio events and the GPU held on across a GX collapse, to see if the host or the GMU writes them.
9.  Preemption record layout: where the ring write pointer and read pointer go for rings 1 to 3. Capture: read the ring 2 record at 0x0001000000855000 before and after one submission and compare.
10. The name of secure call 0x42000c1b. Capture: none from Linux. Check the allowed sources for service 0xc.
11. The x1e-capture register list holds what Linux wrote in run1. Registers that Linux only reads, such as GMU_CM3_FW_BUSY and the AO status registers, are not all in the list.
12. The path of the GMU OPP vote (CX level 64 at 220 MHz) to RPMh, and whether a driver must make a GPU bus vote when the display already holds the bus at its maximum (4.4 step 7). Capture: a trace with the rpmh and interconnect events while the display is off.
13. The layout of GMU_AHB_FENCE_RANGE_0, and the full list of fenced registers (5.9). Capture: write a harmless GX register (CP_SCRATCH[7]) while GX is collapsed under Linux, with the trace on, and see if the fence status counts it.
14. Whether Linux sends an AOSS QMP message for the GPU at start or stop (the GMU node has qcom,qmp). Capture: a trace with the mailbox and qmp events armed during a cold load.
15. Words 20 to 56 of the run3 second submission (ring bytes 0x0200 to 0x0293, 7.8), which hold its end of IB packets and fence writes. Capture: a run3-like boot with power/control = on and two quick submissions, then a ring 0 read through the allow-list filter of at least 0xa5 words (0x294 bytes), with the hand check of the kept count.
16. Closed [PD hw]: bit 20 of gcc+0x52000 is not the cause of the freeze. The freeze was an XNU data abort in the GMU image copy (5.1). A driver sets bit 20 only if it is clear (4.4 step 6a). The write that sets bits 20 to 23 under Linux is still not traced. Capture: trace the boot itself (the rwmmio events on the kernel command line). The gcc+0x52008 to 0x52028 words of 4.10 are state differences that are not shown to matter.
