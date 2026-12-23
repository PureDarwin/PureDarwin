A618 on SC7180, bring-up spec, version 2


What this is

This spec describes how the Adreno 618 in the Qualcomm Snapdragon 7c (SC7180, as in the Lenovo IdeaPad Duet 3,
"wormdingler", and the Acer Chromebook 513, "lazor") goes from power off to running command buffers. It is written
for the PDDRMmsm kernel extension.

Status on 21 December 2026: written from black-box observation of the hardware, with the Linux msm driver used as
test equipment and only its register traffic recorded. The register names come from Mesa's register database. No
Linux source was read for this spec. PDDRMmsm implements it in pd_msm_a618.c and pd_msm_gpucc7180.c, tested on
the host against a fake SoC and run on the Duet 3. Section 12 lists what is still open.

Every value cites its source with one of these tags:

- [OBS run2 <capture> <time>] is a capture on the Duet 3 described in section 11. <capture> is a folder of the run
  (load, params, submit, idle, kmscube). <time> is the kernel timestamp in seconds in that capture. Register names
  were applied by physical address from the XML below. The Linux symbol names in the raw traces were dropped before
  anything was read. run1 is an earlier run on the same kernel, with the GNOME login screen also using the GPU. It
  is cited only where it confirms that run2 repeats.
- [OBS uapi] is what the msm driver reports through its uapi (msmparams and msmsubmit6, section 11).
- [DT live] is the device tree read from /proc/device-tree on the Duet 3 while it ran.
- [DEV] is Mesa's src/freedreno/common/freedreno_devices.py (MIT).
- [XML a6xx.xml] and [XML a6xx_gmu.xml] are Mesa's src/freedreno/registers/adreno/ (MIT), at Mesa a944162.
- [ARM-SMMU] is the ARM System MMU architecture specification, version 2 (public).
- [SMCCC] is the ARM SMC Calling Convention (public).
- [CALC] is arithmetic or a stated inference from cited values, done in this spec.
- [A690] is this directory's a690-sc8280xp-bringup.md, for comparison only.


1. Identity [OBS uapi, DEV]

    chip id          0x06010800       (MSM_PARAM_CHIP_ID; core 6, major 1, minor 8, patch 0)
    gpu id           618
    gmem             0x80000 bytes (512 KiB) at GMEM_BASE 0x00100000
    max freq         825000000 Hz
    va range         start 0x100000000, size 0x100000000
    highest bank bit 14
    ubwc swizzle     6
    macrotile mode   0
    priorities       3
    raytracing       0
    uapi version     1.13.0, "MSM Snapdragon DRM"

Mesa lists the 618 among the a6xx gen1 parts with gmem_size 512 KiB, highest_bank_bit 14 and macrotile_mode 0
[DEV]. These match the uapi values above. Mesa reports the renderer as "FD618" [OBS run2 kmscube].

The first two buffer objects of a fresh process got GPU addresses 0x100000000 and 0x100001000 [OBS uapi].


2. Resources from the device tree [DT live]

    gpu@5000000       "qcom,adreno-618.0", "qcom,adreno"
                      reg  0x05000000 0x40000  "kgsl_3d0_reg_memory"
                           0x0509e000 0x1000   "cx_mem"
                           0x05061000 0x800    "cx_dbgc"
                      iommus <smmu 0x0>; operating points 180, 267, 355, 430, 565, 650, 800, 825 MHz
                      interconnect "gfx-mem"
    gmu@506a000       "qcom,adreno-gmu-618.0"
                      reg  0x0506a000 0x31000  "gmu"
                           0x0b290000 0x10000  "gmu_pdc"
                           0x0b490000 0x10000  "gmu_pdc_seq"
                      clocks "gmu", "cxo", "axi", "memnoc"; power domains "cx", "gx"; iommus <smmu 0x5>
    iommu@5040000     "qcom,sc7180-smmu-v2", "qcom,adreno-smmu", "qcom,smmu-v2"; reg 0x05040000 0x10000
                      clocks "bus", "iface"
    clock-controller@5090000   "qcom,sc7180-gpucc"; reg 0x05090000 0x9000
                      clocks "bi_tcxo", "gcc_gpu_gpll0_clk_src", "gcc_gpu_gpll0_div_clk_src"
    clock-controller@100000    the global clock controller; reg 0x00100000 0x1f0000

Interrupts, as the kernel numbered them on the GIC [OBS run2 submit interrupts.after]: "gpu-irq" is GIC interrupt
332, "gmu" is 337, and the GPU SMMU's context-fault interrupts include 396 and 397 (edge) and 139 (level). A GPU
submit raised gpu-irq once. The GMU interrupt did not fire in any capture.

Unlike the A690 [A690 section 2], there is no "rscc" region in the device tree. The RSCC is inside the "gmu" region
(section 3).


3. Register address spaces [XML, CALC, OBS run2]

The XML gives register offsets in 32-bit words. A GPU register at word N is at byte address 0x05000000 + 4 * N.
The GMU registers in a6xx_gmu.xml use the same word space: the "gmu" region starts at word 0x1a800
(0x05000000 + 4 * 0x1a800 = 0x0506a000) [CALC]. GPU_CC_GX_GDSCR at word 0x24403 lands at 0x0509100c, inside the
gpucc region [CALC]. This is the same layout as the A690's, with the base 0x05000000 in place of 0x03d00000
[A690 section 3]. Every GMU access the driver made landed on a named a6xx_gmu.xml register at that address, and
the sequences read sensibly under those names (sections 6 to 8) [OBS run2 load].

The RSCC registers in a6xx_gmu.xml are relative offsets. The XML notes that the block "starts at offset 0x8c00 on
most gpus". On this chip it is at word 0x1a800 + 0x8c00 = 0x23400, which is byte 0x23000 into the "gmu" region,
physical 0x0508d000 [CALC]. The evidence: with that base, RSCC_PDC_SEQ_START_ADDR, RSCC_PDC_MATCH_VALUE_LO and _HI
receive 0x4520, 0x4510 and 0x4514 [OBS run2 load 66.528020]. Those are byte offsets inside gmu_pdc, and gmu_pdc +
0x4520 is GPU_SEQ_START_ADDR in the A6XX_PDC domain [XML a6xx.xml]. These are the same three values the A690
received [A690 section 3].

The A6XX_PDC domain is relative to the "gmu_pdc" region, and A6XX_PDC_GPU_SEQ to "gmu_pdc_seq" [XML a6xx.xml].

The gpucc registers the host touched have no names in Mesa's XML, except GPU_CC_GX_GDSCR and GPU_CC_GX_DOMAIN_MISC.
Section 9 names them by the clock event each access sat inside, as the A690 spec did.

RBBM_GBIF_HALT (word 0x16) read back 0xdeafbead after a write of 0 [OBS run2 load 66.573642]. This reads like a
filler value from a register that does not exist on this part. The driver writes it anyway and ignores the result.
GBIF_HALT (word 0x3c45) is the live halt control (section 9.4).


4. Firmware [OBS run2, OBS dmesg]

    qcom/a630_sqe.fw     34188 bytes   sha256 1c21b527d9183487cc550dabbb3f43e555df5a977a461934fc61f0635a9aa90c
    qcom/a630_gmu.bin    32768 bytes   sha256 da8d9b1b1f5c1a0b311f32567093b4828f3c80031dd8435f91ac13c664e173a6

Both were loaded when the driver probed. The 618 shares the A630's firmware files: the a660 files and the
block-format GMU image that PDDRMmsm uses for the A690 are not used here. The driver logged "Zap shader not enabled -
using SECVID_TRUST_CNTL instead": there is no zap shader on this board, and the host writes RBBM_SECVID_TRUST_CNTL
= 0 itself (section 8.3). The firmware came from the Debian install on the Duet; the files' licence is in
linux-firmware's WHENCE.

The GMU image is copied whole, all 32768 bytes from file offset 0, to physical 0x0506d000, which is gmu + 0x3000,
GMU_CM3_ITCM_START (word 0x1b400) [OBS run4 load 31.108887, XML a6xx_gmu.xml]. The copy's first four source words
were 0x00043f80 0x00000009 0xf3804805 0x48058808, the file's first four words. It is one bulk copy, which the MMIO
tracepoints do not record; a kprobe on the kernel's copy-to-device-memory routine recorded its destination,
source, length and the first source words (section 11).


5. Power-up order during driver load [OBS run2 load]

Loading the driver powered the GPU up four times. The first three were short:

    66.474   CX GDSC on, gcc_gpu_memnoc_gfx_clk on, SMMU global reset (6.2); off at 66.498
    66.527   same, then SMMU context banks 0 and 1 set (6.3, 6.4), then RSCC and PDC programmed (7); off at 66.551
    66.570   full power-up: CX GDSC, clocks (9), SMMU reset and banks, GMU boot (8.1), HFI start (8.2),
             GPU init (8.3), CP start, one secure call (10), first DCVS vote
    66.656   power-off (9.4), about 86 ms after the GMU boot

Every later power-up (open, submit, kmscube) repeated the third one in full, without the RSCC and PDC programming:
the GPU register writes of a submit were the same list in the same order as the load's, with only the ring's write
pointer (0x48 in place of 0xc) and one interrupt clear added [OBS run2 submit, CALC]. The RSCC and PDC were
programmed once per boot.


6. GPU SMMU [ARM-SMMU, OBS run2 load]

6.1 Shape. The SMMU has 8 context banks (CB0 to CB7 at 0x8000 + 0x1000 * n) and 6 stream match registers. The host
sets them all at every reset. sCR0 read 0x00001c36 and was written back unchanged. sGFSR was read (0) and written
back to clear it [OBS run2 load 66.474083 to 66.474117].

6.2 Reset, at every power-up: SMR0 to SMR5 and S2CR0 to S2CR5, then for each bank SCTLR = 0 and FSR = 0xc00001fe
(write-one-to-clear of every fault bit), then TLBIALLH and TLBIALLNSNH = 0xffffffff, sTLBGSYNC and a poll of
sTLBGSTATUS until 0, then sCR0 [OBS run2 load 66.474083 to 66.474117].

    stream   SMR                    S2CR at the first reset   S2CR in use
    0        0x80000000 (id 0)      0x00010000 (bypass)       0x00000000 (translate, CB0)   GPU
    1        0x80000005 (id 5)      0x00010000 (bypass)       0x00000001 (translate, CB1)   GMU
    2 to 5   0 (invalid)            0x00020000 (fault)        0x00020000

The stream IDs 0 and 5 are the GPU's and GMU's iommus cells (section 2) [DT live].

6.3 CB0, the GPU's bank [OBS run2 load 66.527034 to 66.527211]

    CBA2R0  0x00000001           64-bit descriptor format
    CBAR0   0x0001f300           stage 1 context, stage 2 bypass [ARM-SMMU]
    TCR2    0x00038011
    TCR     0xa4100080           EPD0 (bit 7) set: TTBR0 walks disabled, only TTBR1 in use [ARM-SMMU, CALC]
    TTBR0   0
    TTBR1   0x164b55000          physical address of a page table, different each boot (run1: 0x164c79000)
    MAIR0   0xf404ff44, MAIR1 0xffffffff
    SCTLR   0x00001167, then S2CR0 set to translate, then SCTLR 0x000011e7 (bit 7, stall on fault, added)

The GPU's addresses (0x100000000 and up, section 1) are translated through TTBR1 [CALC from TCR].

6.4 CB1, the GMU's bank [OBS run2 load 66.527532 to 66.527671]

    CBA2R1  0x00000001, CBAR1 0x0001f300, TCR2 0x00038011
    TCR     0x00802010
    TTBR0   0x1000164b65000      ASID 1 in bits 63:48, page table 0x164b65000 [ARM-SMMU, CALC]
    TTBR1   0x1000000000000      ASID 1, no table
    MAIR0   0xf404ff44, MAIR1 0xffffffff
    SCTLR   0x00001167, then S2CR1 = 1

At later power-ups the host rewrote both banks with the values above, including SCTLR 0x11e7 for CB0
[OBS run2 load 66.570660 to 66.570685].


7. RSCC and PDC, once per boot [OBS run2 load 66.528015 to 66.528040]

All values were written by the host. The five RSCC sequencer words and the five PDC sequencer words are therefore
values the driver supplies, not firmware. Offsets are bytes from the start of the RSCC block (gmu + 0x23000) or of
gmu_pdc and gmu_pdc_seq.

    rscc + 0x010   0x01000000     GPU_RSCC_RSC_STATUS0_DRV0
    rscc + 0x02c   0x00000001     RSCC_PDC_SLAVE_ID_DRV0
    rscc + 0x038   0              RSCC_HIDDEN_TCS_CMD0_DATA
    rscc + 0x034   0              RSCC_HIDDEN_TCS_CMD0_ADDR
    rscc + 0x040   0              (no XML name)
    rscc + 0x03c   0              (no XML name)
    rscc + 0x048   0x80000000     (no XML name)
    rscc + 0x044   0              (no XML name)
    rscc + 0x400   0              RSCC_OVERRIDE_START_ADDR
    rscc + 0x020   0x00004520     RSCC_PDC_SEQ_START_ADDR
    rscc + 0x024   0x00004510     RSCC_PDC_MATCH_VALUE_LO
    rscc + 0x028   0x00004514     RSCC_PDC_MATCH_VALUE_HI
    rscc + 0x600   0xa7a506a0     RSCC_SEQ_MEM_0_DRV0
    rscc + 0x604   0xa1e6a6e7     word 1 (the XML names word 0 only)
    rscc + 0x608   0xa2e081e1     word 2
    rscc + 0x60c   0xe9a982e2     word 3
    rscc + 0x610   0x0020e8a8     word 4
    gmu_pdc_seq + 0x00   0xfebea1e1   MEM_0
    gmu_pdc_seq + 0x04   0xa5a4a3a2   word 1
    gmu_pdc_seq + 0x08   0x8382a6e0   word 2
    gmu_pdc_seq + 0x0c   0xbce3e284   word 3
    gmu_pdc_seq + 0x10   0x002081fc   word 4
    gmu_pdc + 0x55cc   0x00000007   GPU_TCS1_CMD_ENABLE_BANK
    gmu_pdc + 0x55d0   0            GPU_TCS1_CMD_WAIT_FOR_CMPL_BANK
    gmu_pdc + 0x55c8   0            GPU_TCS1_CONTROL
    gmu_pdc + 0x55d4 .. 0x55fc      TCS1 commands 0 to 2, below
    gmu_pdc + 0x575c   0x00000007   GPU_TCS3_CMD_ENABLE_BANK
    gmu_pdc + 0x5760   0            GPU_TCS3_CMD_WAIT_FOR_CMPL_BANK
    gmu_pdc + 0x5758   0            GPU_TCS3_CONTROL
    gmu_pdc + 0x5764 .. 0x578c      TCS3 commands 0 to 2, below
    gmu_pdc + 0x4520   0            GPU_SEQ_START_ADDR
    gmu_pdc + 0x4500   0x80000001   GPU_ENABLE_PDC

The TCS commands, as written [OBS run2 load 66.528029 to 66.528039]. The XML names command 0 only. The writes
show that command n starts 4 * n words after command 0 (MSGID, ADDR, DATA, and a fourth word the host does not
write): command 1's MSGID is at +0x55e4 and command 2's at +0x55f4 [OBS, CALC].

    TCS1  cmd0  MSGID 0x00010108  ADDR 0x00030010  DATA 0x00000001
          cmd1  MSGID 0x00010108  ADDR 0x00030000  DATA 0x00000000
          cmd2  MSGID 0x00010108  ADDR 0x00030090  DATA 0x00000000
    TCS3  cmd0  MSGID 0x00010108  ADDR 0x00030010  DATA 0x00000002
          cmd1  MSGID 0x00010108  ADDR 0x00030000  DATA 0x00000002
          cmd2  MSGID 0x00010108  ADDR 0x00030090  DATA 0x00000003

The ten sequencer words were checked against both runs' mmio.txt: run1 and run2 wrote the same values
[OBS run1 load, OBS run2 load 66.528022 to 66.528027].

The TCS1 commands vote the GPU's resources to their sleep levels and TCS3 to their active levels. This is an
inference from the DATA values (1 and 0 against 2 and 3), not observed behaviour [CALC].


8. GMU and GPU start, every power-up

8.1 GMU boot [OBS run2 load 66.570885 to 66.572706; appendix B]

    1. GMU_AO_HOST_INTERRUPT_CLR = 0xffffffff, GMU_AO_HOST_INTERRUPT_MASK = 0xffffffd6.
    2. GMU_GENERAL_7 read (0), written 1.
    3. The GMU image is copied to GMU_CM3_ITCM_START (section 4), about 0.86 ms with no register traffic.
    4. GMU_CM3_FW_INIT_RESULT = 0, GMU_CM3_BOOT_CONFIG = 2,
       GMU_HFI_QTBL_ADDR = 0x60009000, GMU_HFI_QTBL_INFO = 1,
       GMU_AHB_FENCE_RANGE_0 = 0x802800a0, GMU_CM3_CFG = 0x4052, GMU_HFI_SFR_ADDR = 0x06018000,
       GPU_GMU_CX_GMU_PWR_COL_CP_MSG = 0x60005003, GMU_SYS_BUS_CONFIG = 1, GMU_ICACHE_CONFIG = 1,
       GMU_DCACHE_CONFIG = 1, GMU_PWR_COL_INTER_FRAME_CTRL = 0x09c40400,
       GMU_RPMH_CTRL read (0) and written 0xf11.
    5. GMU_CORE_FW_VERSION read: 0.
    6. GMU_CM3_SYSRESET = 1, GPU_GMU_CX_GMU_PWR_COL_CP_RESP = 0, GMU_CM3_SYSRESET = 0.
    7. Poll GMU_CM3_FW_INIT_RESULT until 0xbabeface (about 0.1 ms).
    8. GMU_BOOT_SLUMBER_OPTION = 0, GMU_GX_VOTE_IDX = 8, GMU_MX_VOTE_IDX = 3,
       GMU_HOST2GMU_INTR_SET = 0x00400000 (bit 22, the boot/slumber OOB set bit in A6XX_GMU_OOB [XML a6xx_gmu.xml]).
    9. Poll GMU_GMU2HOST_INTR_INFO until bit 30 (BOOT_SLUMBER_CHECK) is set, about 0.83 ms. Clear it.
   10. GMU_GX_SPTPRAC_POWER_CONTROL = 0x00778000. GMU_SPTPRAC_PWR_CLK_STATUS then read 0x28.

The 0x60xxxxxx values in step 4 are GMU addresses: the HFI queue table at 0x60009000, and the power-collapse
message at 0x60005000 with the low bits 3 as flags. GMU_HFI_SFR_ADDR = 0x06018000 is an address the GMU can reach
without the SMMU, as on the A690 [A690 section 5]. The memory layout behind these addresses is not visible in MMIO
(section 12, item 2).

8.2 HFI start [OBS run2 load 66.572710 to 66.573385]

    GMU_HFI_CTRL_INIT = 1; poll GMU_HFI_CTRL_STATUS until 1 (about 0.1 ms).
    Five messages: each is GMU_HOST2GMU_INTR_SET = 1, then a poll of GMU_GMU2HOST_INTR_INFO until bit 0
    (MSGQ) is set, about 0.1 ms each, then GMU_GMU2HOST_INTR_CLR = 1.
    GMU_GMU2HOST_INTR_CLR = 0xffffffff, GMU_GMU2HOST_INTR_MASK = 0xff7fffff (only bit 23, CM3_FAULT, unmasked).

The queue table and the five messages are in section 8.4.

8.3 Performance vote, GPU init and CP start [OBS run2 load 66.573396 to 66.573743; appendix A]

    1. GMU_DCVS_ACK_OPTION = 0, GMU_DCVS_PERF_SETTING = 0x30000008, GMU_DCVS_BW_SETTING = 0xff,
       GMU_HOST2GMU_INTR_SET = 0x00800000 (bit 23, DCVS OOB set); poll GMU_GMU2HOST_INTR_INFO for bit 31
       (DCVS check); clear it; GMU_HOST2GMU_INTR_SET = 0x80000000 (DCVS clear); GMU_DCVS_RETURN read 0.
    2. GMU_CX_GMU_POWER_COUNTER_XOCLK_0_L and _H read.
    3. cx_mem: SYSTEM_CACHE_CNTL_1 = 0x16c6318c, SYSTEM_CACHE_CNTL_0 read (0) and written 3.
    4. GMU_HOST2GMU_INTR_SET = 0x00010000 (bit 16); poll GMU_GMU2HOST_INTR_INFO until bit 24 is set; clear it.
       The XML's A6XX_GMU_OOB bitset has no name for bits 16 and 24 (its GPU OOB is 18 and 26, and those bits were
       not used here). That this is the GPU-power request is inferred from what follows: the GPU registers become
       writable, and the host never writes the GX GDSC [CALC].
    5. The GPU register init, appendix A: GBIF and RBBM halts released, the secure trusted-buffer registers cleared,
       64-bit address mode in every block, UCHE ranges (GMEM 0x100000 to 0x17ffff), CP queue thresholds,
       non-coherent mode registers, 32 CP_PROTECT entries with CP_PROTECT_CNTL = 0xb, RBBM_INT_0_MASK = 0x03d0e242.
    6. One secure call (section 10).
    7. CP start: CP_SQE_INSTR_BASE = 0x1_00009000, CP_RB_BASE = 0x1_00001000, CP_RB_CNTL = 0x0800020c,
       CP_RB_RPTR_ADDR = 0x1_00012000, CP_SQE_CNTL = 1, CP_RB_WPTR = 0xc.
    8. GMU_AHB_FENCE_STATUS read (0), GPU_GMU_AO_GPU_CX_BUSY_STATUS read (0x71000000), RBBM_STATUS read (1),
       RBBM_INT_0_STATUS read (0).
    9. RBBM_SECVID_TRUST_CNTL = 0 (no zap shader).
   10. GMU_HOST2GMU_INTR_SET = 0x01000000 (bit 24, releasing step 4's request), then 0x40000000 (bit 30, the
       boot/slumber clear bit [XML a6xx_gmu.xml]).

The 12 dwords between CP_RB_WPTR 0 and 0xc are the CP's start-up packets in the ring. They are in memory, not
MMIO (section 12, item 3).

About 51 ms later the driver voted the performance level down: GMU_DCVS_PERF_SETTING = 0x30000001, by the same
OOB handshake [OBS run2 load 66.624610 to 66.624739].

The GPU addresses 0x1_00009000 (SQE), 0x1_00001000 (ring) and 0x1_00012000 (read pointer) are the driver's own
allocations at the bottom of the GPU's address range (section 1).

8.4 GMU memory and HFI messages [OBS run3 gmu_60000000, OBS run3 hang devcoredump]

The GMU's SMMU bank (6.4) maps 13 pages from GMU address 0x60000000 and nothing in the next 19 [OBS run3
gmu_60000000.map]. The crash dump names three of the regions: gmu-debug at 0x60001000, gmu-log at 0x60005000 and
gmu-hfi at 0x60009000, 16 KiB each [OBS run3 hang devcoredump]. The page at 0x60000000 is a separate allocation.

    0x60000000   0x1000   unnamed
    0x60001000   0x4000   debug
    0x60005000   0x4000   log (GPU_GMU_CX_GMU_PWR_COL_CP_MSG points here, 8.1)
    0x60009000   0x4000   HFI: queue table, then three queues of 1024 words at 0x6000a000, 0x6000b000, 0x6000c000

The queue table at 0x60009000, read from the page tables after the run [OBS run3 gmu_60000000.bin]:

    header   0, 0xa8 (table size in bytes: 6 + 3 * 12 words), 6 (header words), 12 (words per queue header),
             3 (queues), 3 (active queues)
    queue n  status 1, address, type, size 0x400 words, then four zero words, then 1, 1, 1, then the read
             index (word 10) and the write index (word 11)
    types    0xa00 (queue 0, host to GMU), 0xa04 (queue 1, GMU to host), 0xa05 (queue 2, unused here)

A message is a header word and its payload. Header: bits 7:0 the message id, 15:8 the size in words including the
header, 19:16 the type (0 for a request, 2 for an acknowledgement), 31:20 a sequence number. Messages are packed:
the crash dump's queue history gives queue 0's messages at words 0, 5, 7, 50 and 210, and queue 1's at 0, 4, 8,
12 and 16 [OBS run3 hang devcoredump]. The five host messages, in the order sent, with sequence numbers 1 to 5:

    id 0   4 words   0, 0x60001000, 0x4000, 1           the debug buffer's address and size
    id 1   1 word    0x100a0000
    id 4   42 words  2 counts, 9 and 2, then 16 pairs for the GPU and 4 pairs for the GMU, each a vote word and a
                     frequency in kHz. GPU: (0, 0), (0x00400202, 180000), (0x00400202, 267000),
                     (0x00800203, 355000), (0x00c00204, 430000), (0x01000205, 565000), (0x01400306, 650000),
                     (0x01800307, 800000), (0x01a00308, 825000). GMU: (0, 0), (0x00400202, 200000).
                     The frequencies are the device tree's operating points (section 2).
    id 3   159 words 1, 1, 3, 1, 1; word 5 0x0005007c; word 11 0x40000000; word 17 0x60000001; words 23 to 25
                     0x00050000 0x0005003c 0x0005000c; words 31 to 33 0x40000000; every other word 0
    id 5   none

Each acknowledgement on queue 1 is four words: header 0x7e with size 4 and type 2, its own sequence number from 0;
then the request's header with the size field cleared; then 0 (read as the error); then a value, 0x10060000 for
id 1 and 0x0e550e55 for the others [OBS run3 gmu_60000000.bin].

The table's read and write indexes read 0 in this dump, which was taken between power-ups.

GMU_DCVS_PERF_SETTING's low byte (8 at start-up, 1 later, 8.3) indexes the GPU levels of message 4: 825 MHz and
180 MHz [CALC]. Writing the devfreq limits with the GPU idle moved only the devfreq state, with no GMU traffic
[OBS run4 freq].

8.5 CP start-up packets [OBS run3 hang devcoredump]

The crash dump's ring starts with the 12 dwords of the CP start (8.3 step 7):

    0x70c80008  0x0000002f 0x00000003 0x20000000 0 0 0 0 0      CP_ME_INIT, the same 8 dwords as the A690's
    0x70620002  0x00012000 0x00010000                           opcode 0x62, the read-pointer address 0x1_0000_12000

Opcode 0x62 also follows each submit in the ring. With CP_RB_CNTL bit 27 set (0x0800020c, 8.3), the host has the CP
report its read pointer with these packets. That bit 27 turns off the CP's own read-pointer write-back is an
inference from this, not observed directly [CALC]. A driver that waits on the CP's write-back uses 0x20c, as the
A690 does.

8.6 A submit [OBS run2 submit]

After the same power-up, the submit moved CP_RB_WPTR from 0xc to 0x48 (60 ring dwords for one submit with one
command buffer) and the completion raised gpu-irq once. The host then wrote RBBM_INT_CLEAR_CMD = 0x00100000
(bit 20) [OBS run2 submit 79.331487 to 79.331611]. The GPU wrote 0xcafe1234 to the destination buffer, and the
fence wait returned [OBS uapi].


9. Clocks, power domains and power-off [OBS run2 load, clk events next to each access]

9.1 CX GDSC (gpucc + 0x106c) [OBS run2 load 66.570626 to 66.570644]
Power on: read (0x00288001), clear bit 0 (write 0x00288000), poll gpucc + 0x1540 until bit 31 is set (22 reads,
about 15 microseconds, final value 0x80001fe0). Power off: read (0xf8288000, bit 31 set while on), set bit 0
(write 0xf8288001) [OBS run2 load 66.657287]. This is the same register and model as the A690's [A690 section 9.2].

9.2 Clock registers, with the clock event each access sat inside. Offsets are from gcc 0x00100000 and gpucc
0x05090000.

    gcc + 0x7100c    gcc_gpu_memnoc_gfx_clk    on: read 0x80000220, write 0x80000221, reads 0x00000221 (bit 31,
                                               off, clears); off: write 0x00000220
    gcc + 0x52000    vote register             bit 16: gcc_gpu_gpll0_div_clk_src (0x01242d7b -> 0x01252d7b)
    gcc + 0x4452c    gcc_ddrss_gpu_axi_clk     on: read 1 (already on); off: write 0
    gpucc + 0x1120   gpu_cc_gmu_clk_src CMD    \ set to 200 MHz: CMD read 0x80000000, write 0x80000002,
    gpucc + 0x1124   gpu_cc_gmu_clk_src CFG    / CFG = 0x602, CMD = 0x13 (update), poll until bit 0 clears, CMD = 0
    gpucc + 0x1098   gpu_cc_cx_gmu_clk         on: 0x80004ff0 -> write 0x80004ff1, poll until bit 31 clears
    gpucc + 0x109c   gpu_cc_cxo_clk            read 1 at enable; off: write 0, then reads 0x80000000

CFG 0x602 is source 6 with divider field 2. On the A690 the same value was GPLL0 / 2 divided by 1.5, 200 MHz
[A690 section 9.3]. Here the clock event confirms the 200 MHz rate [OBS run2 load 66.570772].

9.3 Interconnect [OBS run2 load 66.570816]. The GPU's path to memory is voted through the interconnect at each
power-up, on the path from the GPU's port to the DDR, and dropped at power-off. The
host does this through the RPMh bus-voting service, which is outside the GPU's register windows. PDDRMmsm needs an
equivalent vote. Values are in the capture's events.txt.

9.4 Power-off, after about 86 ms idle [OBS run2 load 66.656397 to 66.657288; appendix C]

    1. GPU_GMU_CX_GMU_RPMH_POWER_STATE read (0).
    2. GBIF_HALT = 1, GBIF_HALT_ACK read (3), GBIF_HALT = 2, GBIF_HALT_ACK read (3), GBIF_HALT = 0.
    3. GMU_CX_GMU_POWER_COUNTER_ENABLE = 0.
    4. GPU_CC_GX_GDSCR read (0xf8282000), write 0xf8282800 (bit 11 set). GMU_GX_SPTPRAC_POWER_CONTROL =
       0x00778001; poll GMU_SPTPRAC_PWR_CLK_STATUS until 0x14 (from 0x11).
    5. GMU_BOOT_SLUMBER_OPTION = 1, GMU_HOST2GMU_INTR_SET = 0x00400000; poll for GMU2HOST bit 30; clear;
       GMU_HOST2GMU_INTR_SET = 0x40000000.
    6. GPU_GMU_CX_GMU_RPMH_POWER_STATE read (0xf), GMU_AO_AHB_FENCE_CTRL = 0,
       GPU_GMU_AO_GPU_CX_BUSY_STATUS read (0x30000000).
    7. GMU_AO_HOST_INTERRUPT_MASK = 0xffffffff, GMU_GMU2HOST_INTR_MASK = 0xffffffff, GMU_CM3_SYSRESET = 1.
    8. GMU_RSCC_CONTROL_REQ = 1; poll GPU_RSCC_RSC_STATUS0_DRV0 until bit 16 is set (0x01000006 -> 0x01010006);
       GMU_RSCC_CONTROL_REQ = 0.
    9. Interconnect vote dropped.
   10. GPU_CC_GX_GDSCR read (0x00222801, GX off). GPU_CC_GX_DOMAIN_MISC read (1).
   11. Clocks off in reverse order (9.2), then gcc_gpu_memnoc_gfx_clk, then the CX GDSC (9.1).


10. Secure call [SMCCC, OBS run2 load 66.573700, OBS run2 submit]

At every full power-up, exactly one SMC that was not a PSCI idle call was made. It came between
RBBM_INT_0_MASK and CP_SQE_INSTR_BASE:

    x0 = 0x42000601   (SMC64, yielding call, owning entity 2 = SiP service, function 0x601 [SMCCC])
    x1 = 0x1
    x2 = 0x2000c1b
    x3 to x6 = 0

The result was x0 = 0, x1 = 0, x2 = 0x2000c1b, x3 = 0 [OBS run3 load, a kprobe after the smc instruction]:
x1 = 0 reads as the service being absent, and no second call followed. No other secure call was seen during load, open or submit. In
particular there is no zap-shader load and no PAS call, as on the A690 [A690 section 7].


11. Observation method and runs [OBS]

Machine: Lenovo IdeaPad Duet 3 (wormdingler, "Google Wormdingler rev1+ BOE panel board", sku1024), SC7180.
Kernel: Linux 7.3.1 as the machine normally runs it, rebuilt as 7.3.1-cadmium-trace with MMIO access tracing (the
rwmmio tracepoints), kprobe events, devcoredump, and /dev/mem without STRICT_DEVMEM. msm was built as a module and
loaded only inside a capture. Command line as normal, plus no_hash_pointers so that /proc/vmallocinfo shows real
addresses. Booted once from the second kernel slot. Mesa 26.2.6 (Debian) ran kmscube.

Each capture traced every MMIO access, every SMC (a kprobe at the generic arm64 SMCCC entry point), clock,
runtime-PM, interconnect, devfreq and power events, and interrupts around one command. Physical addresses were
recovered through /proc/vmallocinfo. Accesses were kept for the windows in section 2. Register names come from the
XML, applied by address. Linux symbol names in the raw traces were replaced before anything was read. The raw
captures stay outside the tree.

    run1   first boot of the trace kernel with no_hash_pointers. GNOME's login screen was running and used the GPU,
           so its rendering is interleaved. Used only for repeatability.
    run2   second boot, login screen stopped before the driver loaded. load (modprobe), settle, params (msmparams),
           submit (msmsubmit6), idle, kmscube (120 frames).
    run3   third boot: load again with the secure call's result, the GMU's memory read through its page table
           (CB1 TTBR0) from /dev/mem, and a forced hang (CP_WAIT_REG_MEM on a value never written) with its
           devcoredump. A later /dev/mem read of the GMU window with the GPU on stopped the machine; that is
           not repeated.
    run4   fourth boot: load with kprobes on the kernel's bulk copies to device memory, recording destination,
           source, length and the first four source words; then the devfreq limits written.

Repeatability: across the two boots and across power-ups within run2, the register sequences of the GPU windows
matched except for poll counts, page-table addresses and run1's extra GNOME traffic
(load 0.894, submit 0.959 similarity with values, by sequence alignment) [CALC].


12. Open items, and the capture that closes each

Closed in version 2: the GMU image placement (section 4), the HFI queues and messages (8.4), the CP start-up
packets (8.5) and the secure call's result (10).

    1. What the secure call does, and the GPU's behaviour with it skipped. Close by comparison once a PDDRMmsm
       build runs on the hardware.
    2. Frequency changes under load: the DCVS votes between levels while the GPU is busy. Close with a capture
       under a steady submit load while writing the devfreq limits.
    3. Hang and recovery: the forced hang's register traffic is in run3 hang, not yet written up.
    4. The Acer Chromebook 513 (lazor) has the same SC7180 and GPU. Its device tree should give the same windows,
       but it has not been checked on hardware.
    5. CP_RB_CNTL bit 27 (8.5): confirm on hardware that the CP writes its read pointer back with the bit clear.


Appendix: register sequences of run2 load, generated from named.txt

Each line: timestamp, R or W, window, byte offset in the window, XML name, value.

A. GPU init and CP start, every power-up [OBS run2 load 66.573639 to 66.573742]

    66.573639 W gpu     +0x0f114  GBIF_HALT                                0x00000000
    66.573641 R gpu     +0x0f114  GBIF_HALT                                0x00000000
    66.573641 W gpu     +0x00058  RBBM_GBIF_HALT                           0x00000000
    66.573642 R gpu     +0x00058  RBBM_GBIF_HALT                           0xdeafbead
    66.573643 W gpu     +0x3e00c  RBBM_SECVID_TSB_CNTL                     0x00000000
    66.573643 W gpu     +0x3e000  RBBM_SECVID_TSB_TRUSTED_BASE             0x00000000
    66.573643 W gpu     +0x3e004  RBBM_SECVID_TSB_TRUSTED_BASE+4           0x00000000
    66.573644 W gpu     +0x3e008  RBBM_SECVID_TSB_TRUSTED_SIZE             0x00000000
    66.573645 W gpu     +0x02108  CP_ADDR_MODE_CNTL                        0x00000001
    66.573646 W gpu     +0x03004  VSC_ADDR_MODE_CNTL                       0x00000001
    66.573646 W gpu     +0x21804  GRAS_ADDR_MODE_CNTL                      0x00000001
    66.573647 W gpu     +0x23814  RB_ADDR_MODE_CNTL                        0x00000001
    66.573648 W gpu     +0x27804  PC_ADDR_MODE_CNTL                        0x00000001
    66.573648 W gpu     +0x2f814  HLSQ_ADDR_MODE_CNTL                      0x00000001
    66.573649 W gpu     +0x29804  VFD_ADDR_MODE_CNTL                       0x00000001
    66.573650 W gpu     +0x25804  VPC_ADDR_MODE_CNTL                       0x00000001
    66.573650 W gpu     +0x03800  UCHE_ADDR_MODE_CNTL                      0x00000001
    66.573651 W gpu     +0x2b804  SP_ADDR_MODE_CNTL                        0x00000001
    66.573652 W gpu     +0x2d804  TPL1_ADDR_MODE_CNTL                      0x00000001
    66.573652 W gpu     +0x3e040  RBBM_SECVID_TSB_ADDR_MODE_CNTL           0x00000001
    66.573654 W gpu     +0x00040  RBBM_VBIF_CLIENT_QOS_CNTL                0x00000003
    66.573654 W gpu     +0x0142c  RBBM_PERFCTR_GPU_BUSY_MASKED             0xffffffff
    66.573655 W gpu     +0x03814  UCHE_WRITE_RANGE_MAX                     0xffffffc0
    66.573655 W gpu     +0x03818  UCHE_WRITE_RANGE_MAX+4                   0x0001ffff
    66.573656 W gpu     +0x03824  UCHE_TRAP_BASE                           0xfffff000
    66.573657 W gpu     +0x03828  UCHE_TRAP_BASE+4                         0x0001ffff
    66.573658 W gpu     +0x0381c  UCHE_WRITE_THRU_BASE                     0xfffff000
    66.573658 W gpu     +0x03820  UCHE_WRITE_THRU_BASE+4                   0x0001ffff
    66.573659 W gpu     +0x0382c  UCHE_GMEM_RANGE_MIN                      0x00100000
    66.573660 W gpu     +0x03830  UCHE_GMEM_RANGE_MIN+4                    0x00000000
    66.573660 W gpu     +0x03834  UCHE_GMEM_RANGE_MAX                      0x0017ffff
    66.573661 W gpu     +0x03838  UCHE_GMEM_RANGE_MAX+4                    0x00000000
    66.573662 W gpu     +0x03860  UCHE_FILTER_CNTL                         0x00000804
    66.573662 W gpu     +0x0385c  UCHE_CACHE_WAYS                          0x00000004
    66.573663 W gpu     +0x02308  CP_ROQ_THRESHOLDS_2                      0x010000c0
    66.573663 W gpu     +0x02304  CP_ROQ_THRESHOLDS_1                      0x8040362c
    66.573664 W gpu     +0x0230c  CP_MEM_POOL_SIZE                         0x00000080
    66.573665 W gpu     +0x27800  PC_DBG_ECO_CNTL                          0x00180000
    66.573665 W gpu     +0x02634  CP_AHB_CNTL                              0x00000001
    66.573666 W gpu     +0x01400  RBBM_PERFCTR_CNTL                        0x00000001
    66.573667 W gpu     +0x02340  CP_PERFCTR_CP_SEL[0]                     0x00000000
    66.573668 W gpu     +0x23820  RB_NC_MODE_CNTL                          0x00000002
    66.573668 W gpu     +0x2d810  TPL1_NC_MODE_CNTL                        0x00000002
    66.573669 W gpu     +0x2b808  SP_NC_MODE_CNTL                          0x00000002
    66.573670 W gpu     +0x03804  UCHE_MODE_CNTL                           0x00200000
    66.573670 W gpu     +0x014d0  RBBM_NC_MODE_CNTL                        0x00000000
    66.573672 W gpu     +0x0007c  RBBM_INTERFACE_HANG_INT_CNTL             0x401fffff
    66.573672 W gpu     +0x03864  UCHE_CLIENT_PF                           0x00000081
    66.573673 W gmu     +0x24c38  GPU_GMU_AO_GPU_CX_BUSY_MASK              0xff000000
    66.573674 R gmu     +0x14104  GMU_CX_GMU_POWER_COUNTER_SELECT_0        0x00000000
    66.573674 W gmu     +0x14104  GMU_CX_GMU_POWER_COUNTER_SELECT_0        0x00000020
    66.573675 W gmu     +0x14100  GMU_CX_GMU_POWER_COUNTER_ENABLE          0x00000001
    66.573675 W gpu     +0x0213c  CP_PROTECT_CNTL                          0x0000000b
    66.573676 W gpu     +0x02140  CP_PROTECT[0].REG                        0x13fc0000
    66.573677 W gpu     +0x02144  CP_PROTECT[1].REG                        0x00140501
    66.573677 W gpu     +0x02148  CP_PROTECT[2].REG                        0x0bd0050b
    66.573678 W gpu     +0x0214c  CP_PROTECT[3].REG                        0x8000050e
    66.573679 W gpu     +0x02150  CP_PROTECT[4].REG                        0x80000510
    66.573679 W gpu     +0x02154  CP_PROTECT[5].REG                        0x80000534
    66.573680 W gpu     +0x02158  CP_PROTECT[6].REG                        0x82080800
    66.573681 W gpu     +0x0215c  CP_PROTECT[7].REG                        0x802008a0
    66.573682 W gpu     +0x02160  CP_PROTECT[8].REG                        0x809008ab
    66.573683 W gpu     +0x02164  CP_PROTECT[9].REG                        0x02b808de
    66.573684 W gpu     +0x02168  CP_PROTECT[10].REG                       0x81340900
    66.573684 W gpu     +0x0216c  CP_PROTECT[11].REG                       0x89c8098d
    66.573685 W gpu     +0x02170  CP_PROTECT[12].REG                       0x80040e00
    66.573685 W gpu     +0x02174  CP_PROTECT[13].REG                       0x80300e03
    66.573686 W gpu     +0x02178  CP_PROTECT[14].REG                       0x830c3c00
    66.573687 W gpu     +0x0217c  CP_PROTECT[15].REG                       0x7ffc3cc4
    66.573687 W gpu     +0x02180  CP_PROTECT[16].REG                       0x873c8630
    66.573688 W gpu     +0x02184  CP_PROTECT[17].REG                       0x80008e00
    66.573688 W gpu     +0x02188  CP_PROTECT[18].REG                       0x80008e08
    66.573689 W gpu     +0x0218c  CP_PROTECT[19].REG                       0x807c8e50
    66.573690 W gpu     +0x02190  CP_PROTECT[20].REG                       0x876c9624
    66.573690 W gpu     +0x02194  CP_PROTECT[21].REG                       0x80049e70
    66.573691 W gpu     +0x02198  CP_PROTECT[22].REG                       0x861c9e78
    66.573691 W gpu     +0x0219c  CP_PROTECT[23].REG                       0x873ca630
    66.573692 W gpu     +0x021a0  CP_PROTECT[24].REG                       0x8000ae02
    66.573693 W gpu     +0x021a4  CP_PROTECT[25].REG                       0x8cbcae50
    66.573693 W gpu     +0x021a8  CP_PROTECT[26].REG                       0x8000b604
    66.573694 W gpu     +0x021ac  CP_PROTECT[27].REG                       0x8004be02
    66.573694 W gpu     +0x021b0  CP_PROTECT[28].REG                       0xdf7cbe20
    66.573695 W gpu     +0x021b4  CP_PROTECT[29].REG                       0xaffcf000
    66.573696 W gpu     +0x021b8  CP_PROTECT[30].REG                       0x7ffcfc00
    66.573697 W gpu     +0x021bc  CP_PROTECT[31].REG                       0x80011c00
    66.573698 W gpu     +0x000e0  RBBM_INT_0_MASK                          0x03d0e242
    66.573703 W gpu     +0x020c0  CP_SQE_INSTR_BASE                        0x00009000
    66.573703 W gpu     +0x020c4  CP_SQE_INSTR_BASE+4                      0x00010000
    66.573704 W gpu     +0x02000  CP_RB_BASE                               0x00001000
    66.573705 W gpu     +0x02004  CP_RB_BASE+4                             0x00010000
    66.573705 W gpu     +0x02008  CP_RB_CNTL                               0x0800020c
    66.573706 W gpu     +0x02010  CP_RB_RPTR_ADDR                          0x00012000
    66.573707 W gpu     +0x02014  CP_RB_RPTR_ADDR+4                        0x00010000
    66.573708 W gpu     +0x02020  CP_SQE_CNTL                              0x00000001
    66.573709 W gpu     +0x0201c  CP_RB_WPTR                               0x0000000c
    66.573711 R gmu     +0x24c4c  GMU_AHB_FENCE_STATUS                     0x00000000
    66.573720 R gmu     +0x24c30  GPU_GMU_AO_GPU_CX_BUSY_STATUS            0x71000000
    66.573720 R gpu     +0x00840  RBBM_STATUS                              0x00000001
    66.573721 R gpu     +0x00804  RBBM_INT_0_STATUS                        0x00000000
    66.573742 W gpu     +0x3d000  RBBM_SECVID_TRUST_CNTL                   0x00000000

B. GMU boot and HFI start, every power-up [OBS run2 load 66.570885 to 66.573385]; repeated reads folded

    66.570885 W gmu     +0x24c10  GMU_AO_HOST_INTERRUPT_CLR                0xffffffff
    66.570885 W gmu     +0x24c18  GMU_AO_HOST_INTERRUPT_MASK               0xffffffd6
    66.570896 R gmu     +0x14730  GMU_GENERAL_7                            0x00000000
    66.570897 W gmu     +0x14730  GMU_GENERAL_7                            0x00000001
    66.571755 W gmu     +0x14070  GMU_CM3_FW_INIT_RESULT                   0x00000000
    66.571755 W gmu     +0x14004  GMU_CM3_BOOT_CONFIG                      0x00000002
    66.571756 W gmu     +0x14614  GMU_HFI_QTBL_ADDR                        0x60009000
    66.571756 W gmu     +0x14610  GMU_HFI_QTBL_INFO                        0x00000001
    66.571757 W gmu     +0x24c44  GMU_AHB_FENCE_RANGE_0                    0x802800a0
    66.571758 W gmu     +0x140b4  GMU_CM3_CFG                              0x00004052
    66.571758 W gmu     +0x14608  GMU_HFI_SFR_ADDR                         0x06018000
    66.571759 W gmu     +0x14400  GPU_GMU_CX_GMU_PWR_COL_CP_MSG            0x60005003
    66.571760 W gmu     +0x1303c  GMU_SYS_BUS_CONFIG                       0x00000001
    66.571761 W gmu     +0x13000  GMU_ICACHE_CONFIG                        0x00000001
    66.571761 W gmu     +0x13004  GMU_DCACHE_CONFIG                        0x00000001
    66.571762 W gmu     +0x14300  GMU_PWR_COL_INTER_FRAME_CTRL             0x09c40400
    66.571764 R gmu     +0x143a0  GMU_RPMH_CTRL                            0x00000000
    66.571764 W gmu     +0x143a0  GMU_RPMH_CTRL                            0x00000f11
    66.571765 R gmu     +0x0afe0  GMU_CORE_FW_VERSION                      0x00000000
    66.571766 W gmu     +0x14000  GMU_CM3_SYSRESET                         0x00000001
    66.571766 W gmu     +0x14404  GPU_GMU_CX_GMU_PWR_COL_CP_RESP           0x00000000
    66.571767 W gmu     +0x14000  GMU_CM3_SYSRESET                         0x00000000
    66.571768 R gmu     +0x14070  GMU_CM3_FW_INIT_RESULT                   0x00000000
    66.571873 R gmu     +0x14070  GMU_CM3_FW_INIT_RESULT                   0xbabeface
    66.571873 W gmu     +0x08fe0  GMU_BOOT_SLUMBER_OPTION                  0x00000000
    66.571874 W gmu     +0x08fe4  GMU_GX_VOTE_IDX                          0x00000008
    66.571874 W gmu     +0x08fe8  GMU_MX_VOTE_IDX                          0x00000003
    66.571876 W gmu     +0x14650  GMU_HOST2GMU_INTR_SET                    0x00400000
    66.571877 R gmu     +0x14648  GMU_GMU2HOST_INTR_INFO                   0x00000000
    66.572706 R gmu     +0x14648  GMU_GMU2HOST_INTR_INFO                   0x40000000
    66.572707 W gmu     +0x14644  GMU_GMU2HOST_INTR_CLR                    0x40000000
    66.572707 W gmu     +0x00204  GMU_GX_SPTPRAC_POWER_CONTROL             0x00778000
    66.572710 R gmu     +0x14340  GMU_SPTPRAC_PWR_CLK_STATUS               0x00000028
    66.572710 W gmu     +0x14618  GMU_HFI_CTRL_INIT                        0x00000001
    66.572711 R gmu     +0x14600  GMU_HFI_CTRL_STATUS                      0x00000000
    66.572816 R gmu     +0x14600  GMU_HFI_CTRL_STATUS                      0x00000001
    66.572818 W gmu     +0x14650  GMU_HOST2GMU_INTR_SET                    0x00000001
    66.572819 R gmu     +0x14648  GMU_GMU2HOST_INTR_INFO                   0x00000000
    66.572924 R gmu     +0x14648  GMU_GMU2HOST_INTR_INFO                   0x00000001
    66.572924 W gmu     +0x14644  GMU_GMU2HOST_INTR_CLR                    0x00000001
    66.572926 W gmu     +0x14650  GMU_HOST2GMU_INTR_SET                    0x00000001
    66.572927 R gmu     +0x14648  GMU_GMU2HOST_INTR_INFO                   0x00000000
    66.573031 R gmu     +0x14648  GMU_GMU2HOST_INTR_INFO                   0x00000001
    66.573032 W gmu     +0x14644  GMU_GMU2HOST_INTR_CLR                    0x00000001
    66.573039 W gmu     +0x14650  GMU_HOST2GMU_INTR_SET                    0x00000001
    66.573040 R gmu     +0x14648  GMU_GMU2HOST_INTR_INFO                   0x00000000
    66.573144 R gmu     +0x14648  GMU_GMU2HOST_INTR_INFO                   0x00000001
    66.573144 W gmu     +0x14644  GMU_GMU2HOST_INTR_CLR                    0x00000001
    66.573169 W gmu     +0x14650  GMU_HOST2GMU_INTR_SET                    0x00000001
    66.573171 R gmu     +0x14648  GMU_GMU2HOST_INTR_INFO                   0x00000000
    66.573275 R gmu     +0x14648  GMU_GMU2HOST_INTR_INFO                   0x00000001
    66.573276 W gmu     +0x14644  GMU_GMU2HOST_INTR_CLR                    0x00000001
    66.573277 W gmu     +0x14650  GMU_HOST2GMU_INTR_SET                    0x00000001
    66.573278 R gmu     +0x14648  GMU_GMU2HOST_INTR_INFO                   0x00000000
    66.573383 R gmu     +0x14648  GMU_GMU2HOST_INTR_INFO                   0x00000001
    66.573383 W gmu     +0x14644  GMU_GMU2HOST_INTR_CLR                    0x00000001
    66.573385 W gmu     +0x14644  GMU_GMU2HOST_INTR_CLR                    0xffffffff
    66.573385 W gmu     +0x1464c  GMU_GMU2HOST_INTR_MASK                   0xff7fffff

C. Power-off [OBS run2 load 66.656397 to 66.657288]; repeated reads folded

    66.656397 R gmu     +0x143b0  GPU_GMU_CX_GMU_RPMH_POWER_STATE          0x00000000
    66.656400 W gpu     +0x0f114  GBIF_HALT                                0x00000001
    66.656402 R gpu     +0x0f118  GBIF_HALT_ACK                            0x00000003
    66.656403 W gpu     +0x0f114  GBIF_HALT                                0x00000002
    66.656404 R gpu     +0x0f118  GBIF_HALT_ACK                            0x00000003
    66.656405 W gpu     +0x0f114  GBIF_HALT                                0x00000000
    66.656406 W gmu     +0x14100  GMU_CX_GMU_POWER_COUNTER_ENABLE          0x00000000
    66.656408 R gpucc   +0x0100c  GPU_CC_GX_GDSCR                          0xf8282000
    66.656409 W gpucc   +0x0100c  GPU_CC_GX_GDSCR                          0xf8282800
    66.656410 W gmu     +0x00204  GMU_GX_SPTPRAC_POWER_CONTROL             0x00778001
    66.656412 R gmu     +0x14340  GMU_SPTPRAC_PWR_CLK_STATUS               0x00000011
    66.656530 R gmu     +0x14340  GMU_SPTPRAC_PWR_CLK_STATUS               0x00000014
    66.656531 W gmu     +0x08fe0  GMU_BOOT_SLUMBER_OPTION                  0x00000001
    66.656533 W gmu     +0x14650  GMU_HOST2GMU_INTR_SET                    0x00400000
    66.656534 R gmu     +0x14648  GMU_GMU2HOST_INTR_INFO                   0x00000000
    66.656650 R gmu     +0x14648  GMU_GMU2HOST_INTR_INFO                   0x40000000
    66.656651 W gmu     +0x14644  GMU_GMU2HOST_INTR_CLR                    0x40000000
    66.656653 W gmu     +0x14650  GMU_HOST2GMU_INTR_SET                    0x40000000
    66.656654 R gmu     +0x143b0  GPU_GMU_CX_GMU_RPMH_POWER_STATE          0x0000000f
    66.656655 W gmu     +0x24c40  GMU_AO_AHB_FENCE_CTRL                    0x00000000
    66.656657 R gmu     +0x24c30  GPU_GMU_AO_GPU_CX_BUSY_STATUS            0x30000000
    66.656678 W gmu     +0x24c18  GMU_AO_HOST_INTERRUPT_MASK               0xffffffff
    66.656678 W gmu     +0x1464c  GMU_GMU2HOST_INTR_MASK                   0xffffffff
    66.656679 W gmu     +0x14000  GMU_CM3_SYSRESET                         0x00000001
    66.656681 W gmu     +0x24c1c  GMU_RSCC_CONTROL_REQ                     0x00000001
    66.656683 R gmu     +0x23010  GPU_RSCC_RSC_STATUS0_DRV0                0x01000006
    66.656798 R gmu     +0x23010  GPU_RSCC_RSC_STATUS0_DRV0                0x01010006
    66.656800 W gmu     +0x24c1c  GMU_RSCC_CONTROL_REQ                     0x00000000
    66.657085 R gpucc   +0x0100c  GPU_CC_GX_GDSCR                          0x00222801
    66.657089 R gpucc   +0x01508  GPU_CC_GX_DOMAIN_MISC                    0x00000001
    66.657131 R gpucc   +0x0109c  (no XML name)                            0x00000001
    66.657131 W gpucc   +0x0109c  (no XML name)                            0x00000000
    66.657134 R gpucc   +0x0109c  (no XML name)                            0x80000000
    66.657139 R gpucc   +0x01098  (no XML name)                            0x00004ff1
    66.657140 W gpucc   +0x01098  (no XML name)                            0x00004ff0
    66.657142 R gpucc   +0x01098  (no XML name)                            0x80004ff0
    66.657146 R gpucc   +0x01124  (no XML name)                            0x00000602
    66.657149 R gpucc   +0x01120  (no XML name)                            0x80000000
    66.657150 W gpucc   +0x01120  (no XML name)                            0x80000002
    66.657152 R gpucc   +0x01120  (no XML name)                            0x00000002
    66.657153 W gpucc   +0x01124  (no XML name)                            0x00000000
    66.657156 R gpucc   +0x01120  (no XML name)                            0x00000012
    66.657157 W gpucc   +0x01120  (no XML name)                            0x00000013
    66.657158 R gpucc   +0x01120  (no XML name)                            0x00000003
    66.657161 R gpucc   +0x01120  (no XML name)                            0x00000002
    66.657163 W gpucc   +0x01120  (no XML name)                            0x00000000
    66.657287 R gpucc   +0x0106c  (no XML name)                            0xf8288000
    66.657288 W gpucc   +0x0106c  (no XML name)                            0xf8288001
