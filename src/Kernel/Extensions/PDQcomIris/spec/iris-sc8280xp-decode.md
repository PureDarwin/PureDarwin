Video decoder on SC8280XP, bring-up and decode spec, version 2.20


What this is

This spec describes what is known about taking the video codec block of the Qualcomm SC8280XP (ThinkPad X13s) from power off to decoding H.264, HEVC and VP9 into NV12 frames, for a PureDarwin driver that does not exist yet.

Status on 12 December 2026: written from three observation runs on an X13s the same day. Version 2 adds run3, a sweep of 26 frame sizes per codec, which gives the buffer size rules of section 6.6, the firmware failure path of section 6.7 and the 10-bit observation of section 6.8. The Linux video driver was used as test equipment only and none of its source was read. Nothing here has been implemented or tested on PureDarwin. Section 12 lists what is still open and the capture that would close each item. Version 2.16 (15 December 2026) adds run9, a 24000-frame decode that wrapped both shared rings, which gives the wrap rules of section 4.3.1, the queue 0 header flag of 4.3.2 and the behaviour of the indices across suspend, resume and firmware restart in 4.3.3. Version 2.17 (17 December 2026) adds 14.19, the first restarts of 6.7.1 on PureDarwin and the picture size VP9 reports at an odd size. Version 2.18 (17 December 2026) adds 14.20 and 14.21, restarts that follow a session the decoder was working on and a flush in mid-stream. Version 2.19 (18 December 2026) corrects the number of stream match entries in section 13 to 162 and names the type 2 buffer rule of section 6.6 as the UBWC NV12 layout of Mesa freedreno. Version 2.20 (19 December 2026) adds a read of all 162 stream match entries under PureDarwin to section 13.

Roles. The observer and spec writer is a language model. It built the observation kernel, ran the captures and wrote this text. The driver is to be implemented by a person from this spec, the allowed sources and the hardware. This spec describes behaviour and values, never code. The rules are those of PDDRMmsm/spec/README.md.

Names. The block has no register or packet documentation in any allowed source. Registers are therefore named by offset and packets by number. Where this spec gives a packet or field a descriptive label (for example "session open"), the label is the spec's own, chosen from what the packet was seen to do, and is marked [LABEL] where first used. The firmware image contains strings of the form HFI_PROPERTY_..., but nothing in the captures ties those strings to numbers, so they are not used.

Every value cites its source with one of these tags:

- [OBS run1 <capture>] and [OBS run2 <capture>] are black-box captures on the X13s, described in section 11. <capture> is a folder of the run (videocc-probe, boot, open, dec-h264-720p, dec-h264-1080p, dec-h264-qvga, dec-hevc-720p, dec-vp9-720p, idle). Register traces were reduced to physical address, direction and value before they were read. The Linux symbol names in the raw traces were dropped by the reduction script (analysis/regs.py). Clock names in clock events were kept, because they match the names in the dual-licensed binding headers.
- [OBS run3 <clip>] is the resolution sweep: 8-frame clips at 26 sizes for H.264, HEVC and VP9, plus 10-bit HEVC and VP9 at two sizes, with every queue packet logged live (tools/qlive.py) and no register trace. observations/sweep-table.txt is its summary.
- [OBS run9 <capture>] is the ring wrap run of 15 December 2026 (section 11): every queue header change, every advance of a write index and the ring memory around the ring end, recorded through /dev/mem, plus one short register trace of the doorbell and interrupt acknowledge writes. observations/ringwrap.txt is its reduction.
- [OBS queues] is the content of the shared queue memory, read through /dev/mem during the run2 captures and split into packets by analysis/hfiq.py.
- [DT] is the mainline device tree at v7.3, arch/arm64/boot/dts/qcom/sc8280xp.dtsi and sc8280xp-lenovo-thinkpad-x13s.dts. Both carry "SPDX-License-Identifier: BSD-3-Clause" on their first line, which was checked before they were read. [DT live] values were read from /proc/device-tree on the X13s.
- [BIND] is Documentation/devicetree/bindings/clock/qcom,sm8350-videocc.yaml and include/dt-bindings/clock/qcom,gcc-sc8280xp.h, both "(GPL-2.0-only OR BSD-2-Clause)", used under BSD-2-Clause.
- [MESA] is Mesa 26.1.6, src/freedreno/fdl/fd6_layout.c and freedreno_layout.h, both "SPDX-License-Identifier: MIT", which was checked before they were read. They hold the layout of UBWC images on the Adreno GPU. Nothing else of Mesa was read for this spec.
- [FW] is metadata of the firmware file qcvss8280.mbn (ELF headers and its version string). No firmware code was disassembled.
- [CALC] is arithmetic on cited values. [INFER] marks a conclusion drawn from observations that has not been tested by changing the input.


1. Identity and resources [DT, DT live, FW]

    node            video-codec@aa00000, compatible "qcom,sc8280xp-iris", "qcom,sm8250-venus"
    registers       0x0aa00000, size 0x100000
    interrupt       GIC SPI 174, level high
    clocks          "iface" = GCC_VIDEO_AXI0_CLK, "core" = VIDEO_CC_MVS0C_CLK, "vcodec0_core" = VIDEO_CC_MVS0_CLK
    power domains   "venus" = MVS0C_GDSC, "vcodec0" = MVS0_GDSC (both in the video clock controller), "mx" = RPMh MX, "mmcx" = RPMh MMCX
    resets          "bus" = GCC_VIDEO_AXI0_CLK_ARES, "core" = VIDEO_CC_MVS0C_CLK_ARES
    interconnects   "cpu-cfg" (application CPUs to the codec's configuration port), "video-mem" (codec master port 0 to memory)
    iommu           apps_smmu, stream id 0x2a00, mask 0x400
    firmware memory reserved region pil_video_mem at 0x86700000, size 0x500000
    firmware file   qcom/sc8280xp/LENOVO/21BX/qcvss8280.mbn
    operating points 240, 338, 366, 444, 533 and 560 MHz for the vcodec0 clock

    video clock controller   clock-controller@abf0000, "qcom,sc8280xp-videocc", size 0x10000,
                             supplied by the RPMh crystal clock and the sleep clock, in power domain MMCX at low_svs or above

The firmware is a 32-bit little-endian ELF for an Xtensa processor, entry 0x0f500000, with its loadable segments at physical addresses 0x0f500000 to 0x0f606000 [FW]. These addresses are the firmware's own link addresses. The loader places the image in the reserved region at 0x86700000 [OBS run2 boot, secure call 0x42000202]. The firmware reports the version string "14:video-firmware.1.1-b158087140355883dc40b004032856a8feb5d565" [OBS queues, message 0x0002000a].

The Linux 7.3.8 driver that drove the hardware in these runs bound through the fallback compatible "qcom,sm8250-venus". Its match list has no sc8280xp entry [OBS run2, module aliases]. So everything below is the behaviour of a driver that treats this block as the SM8250 one. Decode output was bit-identical to software decode for four of the five test clips (section 10), which is the evidence that this treatment is adequate for decode.


2. Clocks and power before the firmware runs

2.0 Bus clocks that must be on before the video clock controller is touched [OBS run4 boot trace, observations/boot-smmu-gcc.txt]

Added in version 2.2, after the first PureDarwin test reset the machine at its first video clock controller access.

The boot firmware leaves two clock branches in the global clock controller off. The test kernel switched both on 0.27 s into boot, long before any video driver, and never touched them again:

    0x00128004   read 0x80000008, written 0x80000009   (afterwards reads 0x00000009)
    0x00128028   read 0x80000000, written 0x80000001   (afterwards reads 0x00000001)

As in step 6 of 2.2, bit 0 is the enable and bit 31 set means the clock is not running. These two registers were the only accesses to 0x00128000..0x0012803c during boot. The test kernel's clock summary lists no clock for either, and the device tree gives the video clock controller no bus clock, so nothing in the earlier captures showed them. [INFER] 0x00128004 is the register-interface clock of the video block and 0x00128028 its reference clock. Which is which was not separated. Every capture of sections 2.1 to 8 was taken with both on.

A driver on a system that has not done this must set bit 0 in both and wait for bit 31 to clear in both before its first access to 0x0abf0000 or 0x0aa00000. Reading the video clock controller with them off was not observed on the test equipment. On PureDarwin it reset the machine (image built from f65f5003b, 13 December 2026, no log survived, so the faulting access is [INFER] the first one, 0x0abf042c). Neither was ever switched off in any capture, including suspend.

2.1 What the video clock controller does once, when it starts [OBS run1 videocc-probe]

The reduced capture is observations/videocc-probe.regs.txt. In order, the writes are:

    PLL 0 block at 0x0abf042c:  +0x04 (0x430) = 0x25, +0x08 = 0x44, +0x40 (0x46c) = 0x8000, +0x18 = 0x20485699, +0x1c = 0x2261,
                                +0x20 = 0x2a9a699c, +0x10 = 0x805, +0x2c = 0x01800000, +0x00 = 0x00800000, +0x38 (0x464) = 0, +0x00 = 0x00800004
    PLL 1 block at 0x0abf07d0:  the same sequence with +0x04 = 0x2b and +0x40 = 0xc000
    0x0abf0e58 = 1, 0x0abf0f34 = 1
    0x0abf0bf8, 0x0abf0c98, 0x0abf0d18, 0x0abf0d98 = 0x00282001 each (four power switch control registers, left "off")
    three clock source blocks at 0x0abf0bd4, 0x0abf0b94 and 0x0abf0bb4: command = 2 (0x80000002 for the last two), config (+4) = 0, command = 0x13, command = 0

Only PLL 0, the clock source at 0x0abf0b94, the power switches at 0x0abf0bf8 and 0x0abf0d18 and the branch registers named below take part in decode. The other blocks were configured and never touched again in any capture.

2.2 Power-up for the first boot and for every resume [OBS run2 boot, observations/boot.regs.txt]

In order:

1. Interconnect votes: cpu-cfg path average 1000 kbit/s, video-mem path average 15000000 kbit/s (as reported by the interconnect events, peak 0 on both).
2. PLL 0 is set to 1680 MHz: 0x0abf0430 = 0x57 (it was 0x25), 0x0abf046c = 0x8000, then 0x0abf042c has bit 14 (0x4000) set, is read until bit 13 (0x2000) shows, and bit 14 is cleared again. [INFER] 0x430 is the integer multiplier: 0x57 = 87, and 87 x 19.2 MHz = 1670.4 MHz. The remainder comes from the fraction in 0x46c. The clock events report 1680000000.
3. Divider targets: the "core" clock (mvs0c) is 840 MHz and the "vcodec0_core" clock (mvs0) is 560 MHz [OBS clock events]. 560 MHz is the top operating point of [DT]. The driver ran every clip at this rate.
4. Power switch 0x0abf0bf8 on: write the read value with bit 0 cleared (0x00282001 becomes 0x00282000), poll until bit 31 is set (the read went 0x08282000, 0x20282000, 0x68282000, 0xf8282000 within 30 us), then set bit 11 (0xf8282800).
4a. Added in version 2.11. Every earlier version left this step out. Global clock controller 0x00128010: read (0x80000220), write the value with bit 2 set (0x80000224), read back (0x80000224), wait about 0.5 ms, read (0x80000224), write with bit 2 cleared (0x80000220), read back (0x80000220). Seen at the first boot (38.856940 to 38.857560, 0.62 ms) and at the resume (70.536918 to 70.537424, 0.50 ms), each time directly after step 4 and directly before step 5. [DT] names two resets for the codec, "bus" (GCC_VIDEO_AXI0_CLK_ARES) and "core" (VIDEO_CC_MVS0C_CLK_ARES), in that order. [INFER] this is the "bus" reset pulse, on the same register that step 6 uses to enable the clock (bit 0). The observer's reduction of the captures had dropped the global clock controller's register lines, which is why it was missing. The raw captures show no other access to 0x00128000 to 0x0012803c than this step, step 6 and the clock's switch-off in section 8.
5. 0x0abf0c34: set bit 2, read, wait about 0.5 ms, clear bit 2 (0x80000224 then 0x80000220). [INFER] this is the "core" reset pulse. It follows step 4a's pulse. The two do not overlap.
6. Enable GCC_VIDEO_AXI0_CLK: in the global clock controller, register 0x00128010 read 0x80000220 and was written back with bit 0 set (0x80000221) [OBS run2 boot]. Bit 31 set in the read means the clock was off: it is not left on by the boot firmware, and the clock summary taken before the driver loaded lists it as disabled. At suspend the register read 0x00000221 and was written 0x00000220.
7. PLL 0 on: 0x0abf0464 = 1, poll 0x0abf042c until it reads 0x80801804, 0x0abf0438 = 7, set bit 0 of 0x0abf042c (0x80801805). The capture shows the same steps once for "prepare" and once for "enable", with 0x438 = 0 and 0x464 = 0 written between them. The end state is 0x42c = 0x80801805, 0x438 = 7, 0x464 = 1.
8. Clock source 0x0abf0b94: command = read | 2, config 0x0abf0b98 = 0x101, command |= 1 (0x13 as written), poll until bit 0 clears, then command = 0. [INFER] config 0x101 selects PLL 0 as parent.
9. Branch 0x0abf0c34: set bit 0 (0x80000221). It reads back 0x221 with bit 31 clear, meaning the "core" clock runs.
10. Power switch 0x0abf0d18 on, exactly as step 4.
11. The "vcodec0_core" clock is enabled (clock events). Its branch register is 0x0abf0d34 (written 0x220 when it is turned off in section 8).

Which switch is which: [DT] lists MVS0C ("venus") first and MVS0 ("vcodec0") second, and the capture turns 0x0abf0bf8 on first and 0x0abf0d18 second. [INFER] 0x0abf0bf8 is MVS0C and 0x0abf0d18 is MVS0.

2.3 First writes to the codec block [OBS run2 boot]

Immediately after step 11, before any firmware is loaded, and again at every resume:

    0x0aab0088 = 0
    read 0x0aab0010 (0x7f), write it back with bits 2 and 3 cleared (0x73)


2.4 Clock rate changes while the block is up [OBS run2, observations/dec.regs.txt at 70.5526 and 72.3549, device tree]

Added in version 2.4. Earlier versions left this out, and the first PureDarwin sessions ran with the clocks as power-up leaves them.

Power-up (2.2 step 2) sets PLL 0 to 1680 MHz, which gives the vcodec0 clock 560 MHz, the highest operating point. The test equipment did not decode at that rate. 14 ms after resume, when the session was configured and before the first input buffer, it changed PLL 0 to 1098 MHz (vcodec0 366 MHz) for the 720p clip, and immediately before suspend it changed it to 720 MHz (vcodec0 240 MHz). The reference multiplier is 19.2 MHz: 0x57 + 0x8000/0x10000 = 87.5 gives 1680, 0x39 + 0x3000/0x10000 = 57.1875 gives 1098, 0x25 + 0x8000/0x10000 = 37.5 gives 720 [CALC].

A rate change with the PLL running, in order:

    0x0abf0430 = multiplier, 0x0abf046c = fraction               (0x39 and 0x3000, or 0x25 and 0x8000)
    0x0abf042c: read 0x80801805, written with bit 14 set (0x80805805). Read until bit 13 is set (read 0x00806805). Written with bit 14 clear (0x00802805)
    0x0abf042c read 0x80801805 again and 0x0abf0464 read 1 before going on (about 100 us after the write)
    clock source: 0x0abf0b94 = 2, 0x0abf0b98 = 0x101, 0x0abf0b94 = 0x13, wait for bit 0 to clear, 0x0abf0b94 = 0

The dividers 0x0abf0c54 and 0x0abf0d54 were read (1 and 2) and not written.

What each rate needs. The device tree's operating points for the vcodec0 clock each name two power domain levels, for MX and MMCX in that order (the levels are the opp-level values of the power domain controller's table):

    240 MHz   MX 0x80    MMCX 0x40
    338 MHz   MX 0x80    MMCX 0x80
    366 MHz   MX 0xc0    MMCX 0xc0
    444 MHz   MX 0xc0    MMCX 0x100
    533 MHz   MX 0x100   MMCX 0x180
    560 MHz   MX 0x100   MMCX 0x1a0

240 MHz needs the lowest MMCX level of all and 560 MHz the highest. Before the video driver loaded, the test equipment's MMCX domain was on at level 0x80 (128), held by the display. The summary gives no level for MX, only that it was on [OBS genpd summaries].

Consequence for a driver that cannot change the MX and MMCX levels: it must not run the block at 1680 MHz. Of the rates observed, only 720 MHz (vcodec0 240 MHz) has an MMCX requirement (0x40) at or below what a lit display already holds. 338 MHz would also fit (0x80) but its PLL setting was never observed. 720 MHz is also the multiplier the clock controller start of 2.1 programs (0x25, 0x8000), so such a driver can use 0x25 and 0x8000 in step 2 of 2.2 in place of 0x57 and 0x8000 and never raise the rate. Powering up at 720 MHz and booting the firmware at that rate was not observed on the test equipment, which always powered up at 1680 MHz. The 720 MHz setting itself was observed only in the moments before suspend. [INFER] it works, since the firmware answered the power collapse command at that rate.

3. Loading and starting the firmware [OBS run2 boot]

The secure monitor calls, in order, with a0 the function, a1 the argument descriptor and a2 onward the arguments:

    0x42000201  a1 = 0x82  args: 9, <physical address of a copy of the image's metadata>      image init for peripheral 9
    0x42000202  a1 = 0x3   args: 9, 0x86700000, 0x500000                                      memory setup: the reserved region of section 1
    0x42000205  a1 = 0x1   args: 9                                                            authenticate and release from reset
    0x42000c08  a1 = 0x4   args: 0, 0x25800000, 0x01000000, 0x24800000                        see below
    0x4200010a  a1 = 0x2   args: <state>, 0                                                   see sections 7 and 8

Peripheral number 9 identifies the video core in all three image calls. Between the first and second call the loader copies the image segments into the reserved region. That copy is ordinary memory writes and does not appear as a call.

Many calls with a0 = 1 follow each long call, repeating the arguments with a6 counting up by one. [INFER] these are the monitor's "interrupted, call again to continue" convention: the image init took 38 continuations over 39 ms and the authenticate call 6 over 7 ms. An implementation must handle that return and re-enter.

The call 0x42000c08 is made once per boot, after the image is released and before the queues are announced. Its four arguments were the same in both boots observed (run1 and run2). What the three address-like values mean was not established (section 12, item 3).

The firmware load is done once. Suspend and resume (sections 7 and 8) do not repeat calls 0x42000201 to 0x42000c08.


4. The shared queues [OBS queues, OBS run2 boot]

4.1 Memory

The host allocates two regions and maps them in the codec's IOMMU domain:

    queue region    IOVA 0xdfc00000, 3149824 bytes (0x301000) allocated in both boots
    side page       IOVA 0xdfbff000, 4096 bytes

The IOVAs were the same in both boots. The side page holds the text "Init SFR msg, NOT an error" after boot, preceded by the 32-bit value 0x00001000. [INFER] it is where the firmware leaves a failure report.

4.2 Table header, at offset 0 of the queue region (32-bit little-endian words)

    +0x00   0            version
    +0x04   0x1c8        size of the table: 0x120 + 3 x 0x38
    +0x08   0x120        offset of the first queue header
    +0x0c   0x38         size of one queue header
    +0x10   3            number of queues
    +0x14   3            number of active queues
    +0x18   two words that differed between boots (0xcbd38080 0xffff0000, then 0xecad8080 0xffff0000). Treat as unused
    +0x20   the text "iris-hfi-queues", zero terminated. The rest up to 0x120 is zero

4.3 Queue header, 14 words, at 0x120 + n x 0x38

    word 0    1                  status
    word 1    IOVA of the ring: 0xdfc001c8, 0xdfd001c8, 0xdfe001c8 for queues 0, 1, 2
    word 2    0x01010000 + n     type
    word 3    0x00040000         ring size in 32-bit words (1 MiB)
    word 4-5  0
    word 6    1
    word 7    1
    word 8    1 for queues 0 and 1, 0 for queue 2
    word 9-11 0
    word 12   read index, in words
    word 13   write index, in words

Queue 0 carries commands from host to firmware, queue 1 messages from firmware to host. Queue 2 stayed empty in every capture. [INFER] it is the firmware's debug text queue and is silent at the default debug level. Words 6 and 7 were 1 in every sample of every queue. Corrected in version 2.16: earlier versions said words 6 to 8 were constant, from samples taken at rest. Word 8 of queue 0 changes while the firmware reads the queue (4.3.2). Word 8 of queue 1 was 1 and of queue 2 was 0 throughout [OBS run9].

The writer of a queue copies a packet at the write index and then advances the write index by the packet size in words. The reader advances the read index. Both indices were equal whenever the recorder sampled them at rest. Until version 2.16 no capture had wrapped a ring (the highest index then was 0x4ed0 of 0x40000). 4.3.1 gives the wrap.

4.3.1 Ring wrap [OBS run9 dec2, observations/ringwrap.txt sections 1 to 3]. Added in version 2.16.

One H.264 session of 24000 frames at 320x240 took queue 1 past the ring end four times and queue 0 twice. Every header change, every advance of a write index and the last and first 0x400 words of each ring at each wrap were recorded. All 24000 frames were identical to a software decode. The host is the writer of queue 0 and the firmware the writer of queue 1, and both did the same:

- Indices are word offsets from 0 to 0x3ffff, always kept modulo the ring size of word 3 (0x40000). No read or write index was ever seen at 0x40000 or above. A packet that ends exactly at the ring end leaves the write index at 0 (queue 1, 84-byte packet at 0x3ffeb, write index 0x3ffeb to 0).
- A packet that does not fit before the end is split. Its first words fill the ring up to and including word 0x3ffff, and the rest follow from word 0, with nothing between: no padding, no marker, no wrap packet and no move of the whole packet to the start. The write index then becomes start + size in words - 0x40000. Seen five times: queue 0 input commands (60 bytes) at 0x3fffa (6 words before the end, 9 after) and 0x3fff9 (7 and 8). Queue 1 input-done messages (84 bytes) at 0x3fff1 (15 and 6), 0x3fff7 (9 and 12) and 0x3fffd (3 and 18). The smallest piece before the end in these was 3 words (size, type and session id). A split after only the first one or two words was not seen. [INFER] the same rule holds there.
- Nothing is written past the ring end. The 64 words after queue 1's ring, which are the start of the empty queue 2 ring, read 0 before and after all four wraps of queue 1. The words after queue 0's ring are queue 1's ring, whose packets parsed without error throughout.
- No header word other than the two indices changed at a wrap. Nothing marks it. No register write or packet was associated with it: a wrap needs nothing from the host beyond the arithmetic.
- The ring memory read 0 before its first use (the last 0x18 words of both rings, before the run).

The reader uses the same arithmetic: it reads the size word at the read index, takes that many bytes with word addresses modulo 0x40000, and sets the read index to the word after the packet, modulo 0x40000. Observed steps of the read index at the wraps: queue 0 (firmware reading) 0x3fffa to 0x9 and 0x3fff9 to 0x8. Queue 1 (host reading) 0x3fff1 to 0x6 while the write index was already 0x22, and 0x3fff7 to 0xc while it was 0x28. So the host's read index stopped at the end of the split packet, not at the write index: [INFER] the test equipment updates the read index once per packet. The firmware accepted both split input commands, consumed their buffers and returned their frames, which is the evidence that a host must split a command packet the same way and the firmware reassembles it.

Not established: what happens when a ring is full. The largest backlog in run9 was 0x15b words in queue 0 and 0x1ee in queue 1 (both during the first session's reconfiguration), far from 0x40000, so whether either writer waits for space, and how the firmware reports a full queue 1, was not seen. Queue 2 was never written and so never wrapped.

4.3.2 Queue 0 header word 8 [OBS run9, observations/ringwrap.txt sections 4 and 5]. Added in version 2.16.

Word 8 of queue 0 read 1 at rest. Over the boot it went from 1 to 0 5498 times, each time with unread packets in the queue (read index not equal to write index), and from 0 back to 1 5498 times, 5470 of them with read index equal to write index. It stayed at 0 for a median of 18 us (longest 863 us). When the firmware failed (4.3.3) it read 0 with 0x14d words unread. [INFER] the firmware clears it while it is draining queue 0 and sets it when it has caught up, so 1 means "the reader is idle and needs a doorbell". The test equipment did not use it: in a traced 300-frame decode every advance of the queue 0 write index was followed within 0.5 ms by a doorbell write, also the 6 advances made while word 8 was 0 (655 doorbells, 624 advances seen by the recorder). A driver that writes the doorbell after every command does what the test equipment did. Word 8 of queue 1, where the host is the reader, stayed 1. The test equipment never changed it.

4.3.3 Indices across suspend, resume and firmware restart [OBS run9, observations/ringwrap.txt sections 6 and 7]. Added in version 2.16.

Suspend and resume keep the indices. In one boot with six suspends and resumes, the first packet after every resume (0x00010005) was written at the queue 0 write index of before the suspend, and the first queue 1 message after it at queue 1's index of before the suspend, including the resume after both rings had wrapped (queue 0 at 0x1aa7e after two wraps, queue 1 at 0x23602 after four). The chunk stream of each queue had no gap across any of them. The headers are not rewritten at resume, and the writes of 4.4 at resume give the same table address. A driver must leave the queue memory and its indices as they were across a suspend.

A firmware restart after a fatal (6.7.1) starts from 0. The failed firmware left queue 0 at read 0x1eb98, write 0x1ece5 and queue 1 at 0x2aba8. The test equipment then mapped new memory at the same IOVAs and both new rings start at word 0: queue 0 word 0 holds 0x00010001, queue 1 word 0 holds 0x00020001, as at a first boot, and the header words 0 to 11 are those of a first boot. The old indices are not carried over. A 300-frame decode on the restarted firmware was identical to software decode. [INFER] a driver that restarts the firmware gives it queues with both indices at 0. Whether a fresh firmware would accept a table with non-zero indices was not tried.

4.4 Announcing the queues and the boot handshake [OBS run2 boot]

After the secure calls of section 3, in order:

    0x0aaa0064 = 0xdfc00000     start of the host-shared address range
    0x0aaa0068 = 0x00400000     its size
    0x0aaa0054 = 0xdfc00000     queue table address
    0x0aaa0050 = 1
    0x0aaa005c = 0xdfbff000     side page address
    0x0aaa0048 = 1
    0x0aaa0058 = 1              [INFER] this write starts the firmware's own boot
    poll 0x0aaa004c about every 105 us until it is non-zero

0x0aaa004c read 0 for 11.2 ms and then 0x40000001. The codec interrupt fired once in that interval. Then:

    0x0aaa0148 = 1
    0x0aaa0168 = 0
    0x0aaa0160 = 3, then 2, then 0
    video clock controller 0x0abf0d18: set bit 1 (0xf8282802)      [INFER] hands the MVS0 power switch to hardware control
    0x0aaa0150 = 1                                                  the first doorbell, see 4.5

4.5 Doorbell and interrupt

To tell the firmware that queue 0 has a new packet, the host writes 1 to 0x0aaa0150. This was written once per command or burst of commands (90 writes for 193 command packets in the 720p capture).

In run9, with the v4ldec client, the doorbell was written after every queue 0 write (655 writes in a 300-frame decode), whatever word 8 of queue 0 held (4.3.2) [OBS run9 dec4].

When the codec interrupt (SPI 174) fires, the host reads 0x0aab000c, which read 0x4 every time, and writes 1 to 0x0aaa001c to acknowledge. It then drains queue 1 until read index equals write index. No other value of 0x0aab000c was seen. In particular no watchdog or error bit was observed, so their positions are unknown.


5. Packets [OBS queues]

Every packet starts with two words: its size in bytes (a multiple of 4, including these two words) and its type. Session packets carry the session id as the third word. The session id is chosen by the host. The driver observed used a different 32-bit value per session with the low 12 bits zero. The firmware echoes it in every message for that session.

5.1 System commands and messages

    command 0x00010001  size 12   word: 1                     system init [LABEL]. First packet after boot
    command 0x00010006  size 16   words: 1, 6                 [INFER] asks for the firmware version (property 6)
    command 0x00010005  size 20   words: 1, 5, 1              sent after boot and again after every resume, before anything else
    command 0x00010002  size 8                                prepare for power collapse [LABEL]. See section 8
    message 0x00020001  size 3192 words: 0 (status), 0x4d (77 entries), then capability data     answer to system init
    message 0x0002000a  size 144  words: 1, 6, then the version string of section 1

The capability data of message 0x00020001 is saved whole as analysis/caps.txt. It was not decoded for this version (section 12, item 5). No message answered 0x00010005 or 0x00010002.

5.2 Session commands, in the order a decode session uses them

    0x00010007  size 20   session, 2, <codec>            session open [LABEL]. The first 2 is constant across H.264, HEVC and VP9 ([INFER] "decoder").
                                                         <codec>: 2 for H.264 (all three clips), 0x2000 for HEVC, 0x4000 for VP9
    0x00011001  variable  session, 1, <property>, data   set one property (the 1 is the property count)
    0x00011002  size 36   session, <type>, size, 0, size, 1, <IOVA>      give the firmware an internal buffer
    0x00211001  size 12   session                        load resources [LABEL]
    0x00211002  size 12   session                        start
    0x00211004  size 60   session, ...                   queue one compressed input buffer (5.4)
    0x00211005  size 44   session, ...                   queue one output frame buffer (5.5)
    0x0021100b  size 36   session, <type>, size, 0, 1, 1, <IOVA>         take an internal buffer back
    0x0021100d  size 12   session                        continue after a sequence change
    0x00211008  size 16   session, <what>                flush. <what> 0x01000002 or 0x01000004
    0x00211003  size 12   session                        stop
    0x0021100c  size 12   session                        release resources
    0x00010008  size 12   session                        session close

5.3 Session messages

    0x00020006  size 24   session, 0, 0, 0               session open done (status 0)
    0x00221001  size 16   session, 0                     load resources done
    0x00221002  size 16   session, 0                     start done
    0x00021001  size 172 or 180                          event. The only one seen is the sequence change of section 6.3
    0x0022100c  size 24 or 28   session, 0, 1, <IOVA> [, 0x20]     internal buffer released, one per 0x0021100b
    0x00221007  size 84                                  input buffer done (5.4)
    0x00221008  size 104 or 112                          output buffer done (5.5)
    0x00221006  size 20   session, 0, <what>             flush done
    0x00221003  size 16   session, 0                     stop done
    0x0022100a  size 16   session, 0                     release resources done
    0x00020007  size 16   session, 0                     session close done

In every "done" message the word after the session id was 0. [INFER] it is a status and 0 means success. No failure was captured.

5.4 Input buffers

Command 0x00211004, words after the session id (13 words follow the type):

    1     0
    2     timestamp, low word          0, 33333000, 66666488, ... for a 30 frame/s clip: nanoseconds [CALC]
    3     flags                        0 normally, 1 on the end-of-stream marker
    4-6   0
    7     buffer size                  0x6c0000 (H.264, HEVC) or 0xd80000 (VP9): the size the driver allocated
    8     bytes of bitstream in it
    9     buffer index                 small integer chosen by the host
    10    IOVA of the buffer
    11-12 0

Word 1 was always 0. If the timestamp is 64 bits wide its high half is word 1, which the clips were too short to show. One access unit was queued per buffer.

Message 0x00221007, input buffer done: session, 0 (status), bytes consumed, 0, buffer index, IOVA, ten words of 0, then 1 and a last word that was 0x20 for the first buffer of a stream and 0 afterwards.

End of stream is signalled with an empty input buffer: flags 1, every size 0, and IOVA 0xdeadb000, an address that was never mapped [OBS run2 dec-h264-720p, command at 130.059 ms]. The firmware answers with an output buffer done whose word 6 is 1 and whose filled size is 0.

5.5 Output buffers

Command 0x00211005: session, <stream>, 0, buffer size, 0, buffer index, IOVA, 0, 0.

Two sets are queued. For the 720p H.264 clip:

    stream 0   6 buffers of 0x161000 bytes
    stream 1   20 buffers of 0x159000 bytes

Decoded frames come back only on stream 1. 0x159000 = 1413120 = 1280 x 736 x 3/2, an NV12 frame with the height rounded up to 736 [CALC]. Stream 0 buffers are never returned with a picture. They come back only when flushed. [INFER] stream 0 is the decoder's reference picture set in the compressed format 0x8002 of section 6.1 and stream 1 is the linear NV12 copy that the application reads. The driver allocates the stream 0 buffers itself. The application never sees them.

Message 0x00221008 with a picture (size 112), words after the session id:

    1     1 (stream)
    2     1
    5     timestamp of the input it came from (same value as word 2 of the input command)
    6     flags: 0x20 on the first frame, 1 on the end-of-stream marker, else 0
    10    buffer size
    11    bytes filled
    13    width in pixels (0x500)
    14    height in pixels (0x2d0, the display height, not the rounded-up one. For VP9 at an odd size it is the frame size of the sequence change, see 14.19)
    17    0 or 1, varying per frame
    19    a counter that follows decode order
    20    1, 2 or 4, varying per frame          [INFER] picture type
    21    IOVA of the buffer
    23    1
    24-25 two values that vary per frame. Not understood

Each capture returned 61 picture-form messages for 60 frames: the 61st is the end-of-stream marker. Frames arrive in display order (timestamps ascend) even though the clip has B-frames and the inputs were queued in decode order. An application can pair outputs with inputs by timestamp.

The flush form (size 104) has filled size 0 and the IOVA at word 21. It is how unused buffers of either stream come back after a flush command.


6. A decode session, step by step [OBS run2 dec-h264-720p, observations/tl-h264-720p.txt]

Times are milliseconds from the first command, for scale.

6.1 Open and configure (0 to 15 ms)

    0x00010005 (1, 5, 1)                      because the core had been suspended
    session open. Wait for session open done (1 ms)
    set property, in this order (property, then data words):
      0x00002002   1
      0x00001003   2, 0x8002                 format of buffer type 2: 0x8002
      0x00001003   3, 2                      format of buffer type 3: 2 (NV12, by section 5.5)
      0x00201002   3, 2, 0x80, 0x2000, 0x20, 0x100, 0x80, 0x2000, 0x10, 0x100     plane constraints for type 3: two planes
      0x00201001   1, 0x20, 0x20             buffer count for type 1 (input): 32
      0x00201001   2, 0x20, 0x20             buffer count for type 2: 32
      0x00201001   3, 4, 4                   buffer count for type 3: 4
      0x01003001   2, 0
      0x01003001   3, 1
      0x00001001   1, 0x500, 0x2d0           frame size for type 1: 1280 x 720
      0x00001001   3, 0x500, 0x2e0           frame size for type 3: 1280 x 736
      0x0020100c   2, 0x161000               buffer size for type 2
      0x0020100c   3, 0x159000               buffer size for type 3
      0x00001015   2
      0x00001017   4

The buffer type numbers 1, 2, 3 in these properties are the firmware's. Property 0x0020100c ties 0x161000 to type 2 and 0x159000 to type 3, which are the stream 0 and stream 1 sizes of section 5.5. The counts of property 0x00201001 do not line up the same way (32 for type 2, 4 then 6 for type 3, against 6 and 20 buffers actually queued). An implementation should send exactly the values above and not derive meaning from the counts (section 12, item 4).

6.2 Internal buffers, load, start, first input (15 to 17 ms)

    0x00011002 three times: types 5, 6 and 7 with sizes 0x79a00, 0x564000 and 0x1291f00
    load resources. Done after 0.15 ms
    start. Done after 0.04 ms
    first input buffer (23453 bytes, the access unit with the parameter sets)

6.3 Sequence change (17.6 ms)

The firmware does not decode yet. It sends event 0x00021001: session, 0x01000003, 0x01000002, then a property count (9 for H.264 and HEVC, 8 for VP9) and that many properties. For the 720p H.264 clip:

    0x00001001   2, 0x500, 0x2d0             frame size 1280 x 720
    0x00001005   4, 0x200                    H.264: 4, 0x200. HEVC: 2, 0x10. VP9: 1, 0x800. Baseline H.264 at QVGA: 0x20, 0x10. [INFER] profile and level
    0x01003007   2, 0
    0x01003009   1
    0x0100300a   0                           absent for VP9
    0x01204004   2                           1 for the QVGA baseline clip
    0x00202001   0, 0, 0, 6, 0, 0, 0, 0      the 6 is the stream 0 buffer count the driver then uses (5 for QVGA, 7 for HEVC, 0x20 for VP9)
    0x0700000e   0x1c, 0, 0, 0, 0, 0x500, 0x2d0      [INFER] crop rectangle: left, top, then width and height
    0x0120300e   0, 4, ...                   varies per codec. Not understood

The host then, in order:

    repeats the property block of 6.1 from 0x00001003 on, with the type 3 buffer count now equal to the value from 0x00202001 (6), and without the type 1 frame size
    takes back internal buffers 6 and 7 (0x0021100b) and waits for the two 0x0022100c messages
    gives buffers 6 and 7 again (0x00011002) with the same sizes and addresses
    sets 0x00001015 = 2 and 0x00001017 = 4 again
    sends 0x0021100d (continue)
    queues all stream 0 buffers, then all stream 1 buffers
    resumes queuing input

The HEVC clip changed the size of buffer 7 at this point (0x202d500 before, 0x1f8c500 after), so the re-give is not always a no-op.

6.4 Steady state (26 to 130 ms)

Input and output buffers cycle as in sections 5.4 and 5.5. The first decoded frame arrived about 4 ms after the continue command. 60 frames at 720p took about 104 ms from continue to the last frame, which says nothing about throughput limits because the feeding application was the bottleneck.

6.5 End of stream and close (130 to 242 ms)

    end-of-stream input marker (5.4)
    the last frames arrive, then the end-of-stream output marker
    flush 0x01000002. The stream 0 buffers come back as flush-form output messages. Flush done
    (the application reads its frames, 94 ms in this capture)
    flush 0x01000004. The remaining stream 1 buffers come back. Flush done
    stop, stop done. Release resources, release done
    session close, session close done

[INFER] flush 0x01000002 empties stream 0 and 0x01000004 empties stream 1, from which buffers came back after each.

6.6 Size rules [OBS run3, observations/sweep-table.txt, CALC, MESA]

Each rule below was checked against all 77 sweep decodes that reached the buffer stage (sizes from 128x128 to 4096x2160, including portrait and sizes that are not multiples of 16) and reproduced every observed value exactly, except where it says otherwise. align(x, n) rounds x up to a multiple of n. w and h are the coded picture size.

Frame size for buffer type 3 (property 0x00001001):

    width  = align(w, 128)
    height = align(h, 32)

Buffer size for type 3, the linear NV12 frame (property 0x0020100c, and the size of stream 1 buffers):

    align(align(w, 128) x align(h, 32) x 3 / 2, 4096)

Buffer size for type 2, the compressed reference format 0x8002 (the size of stream 0 buffers):

    y       = align(w, 128) x align(h, 32)
    uv      = align(w, 128) x align((h + 1) / 2, 32)
    y_meta  = align( align(ceil(w / 32), 64) x align(ceil(h / 8), 16), 4096 )
    uv_meta = align( align(ceil(ceil(w / 2) / 16), 64) x align(ceil(ceil(h / 2) / 8), 16), 4096 )
    size    = align( align(y, 4096) + align(uv, 4096) + y_meta + uv_meta, 4096 )

Divisions in y and uv are integer divisions. This is the standard UBWC layout of an NV12 image, as [MESA] computes it for the two planes of PIPE_FORMAT_R8_G8B8_420_UNORM, term for term:

- pixel planes: a pitch aligned to 128 bytes and a height aligned to 32 rows for both planes (fdl6_tile_alignment and fdl_set_pitchalign), the chroma plane half the picture's height, each plane rounded up to 4096
- metadata planes: one byte per block, blocks of 32 x 8 pixels for luma and 16 x 8 for chroma (fdl6_get_ubwc_blockwidth), the block count aligned to 64 across and 16 down (RGB_TILE_WIDTH_ALIGNMENT, RGB_TILE_HEIGHT_ALIGNMENT), each plane rounded up to 4096 (UBWC_PLANE_SIZE_ALIGNMENT)

[INFER] format 0x8002 is UBWC NV12. The sweep checks only the totals. The split into four planes is [MESA]'s, and [MESA] puts each plane's metadata before its pixels, which no capture here has checked for the decoder's buffers.

Internal buffer type 5 is a constant per codec, independent of frame size:

    H.264   0x79a00
    HEVC    0x61100
    VP9     0x8d6f00

Internal buffer type 6, with W = align(w, 16) and H = align(h, 16):

    H.264 and VP9   max(0x564000, 6 x align(W x H, 512))
    HEVC            max(0x564000, 4 x align(W x H x 3 / 2, 512))

The floor 0x564000 applies up to about 1280x720. Before the sequence change, when the driver does not yet know the stream's size, HEVC sessions gave a type 6 buffer sized from dimensions aligned to 32 instead of 16. The firmware accepted it and the driver replaced it after the event.

Internal buffer type 7 has no rule yet. It depends on width and height separately (720x1280 and 1280x720 differ) and on the codec. A fit of the form a + b W + c H + d W H leaves errors of up to 0.6 MB for H.264 and 1.4 MB for HEVC, so the real rule has more terms. The observed values are in observations/sweep-table.txt. As rough scale: H.264 needs about 16.4 bytes per pixel plus 2.4 kB per pixel of width, HEVC about 32 bytes per pixel, VP9 under 1 MB at every size.

What an implementation can do about type 7 until the rule is known: three observations show that the firmware accepts internal buffers larger than it needs. Type 6 has a floor far above what small frames use, VP9's type 5 is one constant for all sizes, and HEVC's first type 6 and type 7 buffers are sized from over-aligned dimensions. [INFER] a type 7 buffer taken from the sweep table row whose width and height are both at least the stream's would be accepted. This has not been tested, because the test equipment's sizes cannot be changed without reading its source. It can be tested directly on PureDarwin.

Buffer counts. The type 3 count the driver sends after the sequence change equals the value in property 0x00202001 of the event: 3 for the sweep's H.264 clips (no B-frames), 6 for the High profile clip of run2, 7 for HEVC, 0x20 for VP9. Before the event the driver sends 4 (H.264, HEVC) or 9 (VP9).

6.7 Firmware failure [OBS run3 h264_128x128, hevc_128x128, hevc_176x144, observations/fatal-*.pk.txt]

Three decodes ended in a firmware fatal error: H.264 at 128x128 and HEVC at 128x128 and 176x144. VP9 decoded both sizes correctly. In each failure:

    the session reached the first input buffer as in 6.2
    H.264: the sequence change event arrived, and 0.1 ms later the failure event
    HEVC: the failure event arrived 1 ms after the internal buffers were given, with no sequence change
    failure event: message 0x00021001, size 28, words 0xff, 1, 1, 0xdeadbead, 0     (0xff in place of a session id)
    about 19 ms later the queue headers read as zero: the driver had torn the queues down
    the side page then held the text
        "QC_IMAGE_VERSION_STRING=video-firmware.1.1-b158087140355883dc40b004032856a8feb5d565 Err_Fatal - video_decoder_utils.c:3056:325ec"
      preceded by the word 0x00001000

After a failure the driver re-created the queues at the next session open, at the same IOVAs but on different physical pages, and booted the firmware again. Later sessions worked. The decode that triggered the failure never completed. The application had to be killed.

Whether the small sizes fail because of the firmware's limits or because this driver sizes something wrongly for them is not known. An implementation should refuse H.264 and HEVC streams smaller than 320x240 until that is settled. Sizes between 176x144 and 320x240 were not sampled.

The H.264 decode at 176x144 also failed, but it was the first decode after a failure and the recorder was still pointed at the old queue pages, so its packets were not captured and it proves nothing about that size.

Another H.264 decode, at 352x288, stalled without any failure event: the sequence change arrived and nothing followed until the application was killed 30 s later. HEVC and VP9 at 352x288 decoded correctly. Not explained (section 12, item 2).

6.7.1 Restarting the firmware after a failure [OBS run7-fatal, observations/fatal-recovery.regs.txt]. Added in version 2.13.

Captured on 14 December with register tracing: a 720p H.264 decode that worked, then the 128x128 H.264 decode of 6.7, killed after 15 s, then the 720p decode again. The failure event arrived at 72.338 (two codec interrupts, each acknowledged as in 4.5, the kernel log of the test equipment printed "sys error (type: 1, session id:ff, data1:1, data2:deadbead)"). The session that caused it was still open. What followed, in order, with times in seconds:

    72.3490  secure call 0x42000206, a1 = 0x1, argument 9 (the video core's peripheral number, as in section 3). Returned 0 at 72.3537 (4.7 ms)
    72.3538  the register half of the power-down of section 8, from the MVS0 switch on, unchanged: 0x0abf0d18 bit 1 cleared and the switch polled,
             mvs0 clock off, 0x0abf0d18 bit 0 set, 0x0aaa0168 = 3, 0x0aae0000 = 1 / 0x0aae0004 read 1, 0x0aab005c = 1 / 0x0aab0060 read 0 twelve
             times over 2.1 ms, mvs0c clock off, source parked, PLL 0 off, 0x00128010 = 0x220, 0x0abf0bf8 bit 0 set (72.3560)
    72.3561  the queue memory and side page were unmapped from the codec's SMMU bank (one TLB invalidate by address per 4 KB page, 0x15086620,
             then a sync) and mapped again at the same IOVAs (0xdfc00000 and 0xdfbff000) on different physical pages (72.3567)
    72.3570  power-up of section 2.2 in full, including step 4a (0x00128010 bit 2 pulse) and the core pulse, then 2.3 (0x0aab0088 = 0, 0x0aab0010 0x7f -> 0x73) at 72.3586
    72.3728  the whole load of section 3 again: 0x42000201 (with a new metadata address, 37 continuations), 0x42000202 (9, 0x86700000, 0x500000),
             0x42000205 (9), 0x42000c08 (0, 0x25800000, 0x01000000, 0x24800000), all returning 0, last at 72.4192
    72.4192  the writes of 4.4 with the same addresses as at the first boot. 0x0aaa004c polled. One codec interrupt at 72.4383 and 0x0aaa004c read 0x00000001
             at 72.4383. The test equipment went on at that value with the rest of 4.4 (0x0aaa0148, 0x0aaa0168, 0x0aaa0160 3/2/0, 0x0abf0d18 bit 1) and three
             doorbells, as after a first boot
    74.3138  the next read of 0x0aaa004c gave 0x40000001. The normal suspend of section 8 followed (power collapse handshake answered 0x101, 0x4200010a(0, 0))
    94.4467  the next decode resumed with 0x4200010a(1, 0) as in section 7 and decoded all frames with the same MD5 sums as the earlier captures

Not secure call 0x4200010a(0, 0) and not the power collapse command: the firmware is not asked anything once it has failed. [INFER] 0x42000206 is the counterpart of 0x42000205, putting peripheral 9 back into reset, and the firmware is then loaded as at a first boot. The packets sent after the restart were not captured in run7 (no queue recorder ran). The three doorbells match a first boot, so [INFER] the system packets of 5.x (0x00010001, 0x00010006, 0x00010005) are sent again on the fresh queues. Confirmed in version 2.16 [OBS run9, observations/ringwrap.txt section 7]: the fresh queue 0 holds, from word 0, 0x00010001, 0x00010006, 0x00010005, 0x00010002 (the suspend) and, at the next open, 0x00010005. Queue 1 holds 0x00020001 and 0x0002000a as at a first boot. In run9 the host then sent stop (0x00211003), release (0x0021100c) and close (0x00010008) for the failed session on the new firmware, some of them twice. The firmware answered with events 0x00021001 of size 28 (session, 2, 0x1004, 0, and a last word of 0x00010005, 0x00211003, 6 or 0x00010008) and with session close done 0x00020007 carrying status 0x1004. [INFER] 0x1004 means the session is unknown to the new firmware. A driver need not close a session that died with the firmware. The failed session was never closed toward the firmware: it ended on the host side (the test equipment logged session errors for it at 87.28 to 91.38 while the application was killed and its buffers released, with no secure call or codec register access other than the resume at 87.28 and suspend at 93.25). Two unrelated secure calls appear at 82.80 (0x42000601 and 0x42000c1b) with no video register access near them. They were not examined.

6.7.2 A size change in mid-stream [OBS run8-reschange, observations/reschange.pk.txt]. Added in version 2.15.

Stream: H.264 Main, 15 frames at 640x360, then an IDR with a new SPS and PPS (same ids) and 15 frames at 1280x720, as one Annex-B stream. The test equipment's own player (ffmpeg's V4L2 wrapper) aborted at the change, so the host side was driven by a small V4L2 client written for the capture that follows the source-change protocol. With it all 30 frames came out bit-exact against a software decode, 15 at 640x360 then 15 at 1280x720. Times in ms from the first packet of the session.

    7.3      first sequence-change event (0x00021001, second word 0x01000002, 0x280 x 0x170), handled as in 6.3. The host's reply there was:
             properties of 6.3, 0x0021100b releasing internal buffers 6 and 7 (each answered by 0x0022100c), 0x00011002 giving 6 and 7 again,
             0x1015 = 1, 0x1017 = 4, 0x0021100d, then the output buffers
    8 - 21.4 15 frames at 640x360 returned (0x00221008 with 0x280 x 0x168), each output buffer requeued with 0x00211005. Input buffers keep flowing
             with 0x00211004. The input that holds the new IDR (0x5a1a bytes) was given at 19.33
    21.700   second sequence-change event: 0x00021001, second word 0x01000002, size 0x500 x 0x2d0 (1280x720), the same layout as the first
    21.722   host: 0x00211008 with 0x01000002 [LABEL flush of the output side]
    21.79-21.84  firmware returns every output buffer it held, empty (0x00221008 with no data: five of stream 0 then six of stream 1)
    21.801   host: 0x00211008 with 0x01000002 a second time
    21.852, 21.889  two 0x00221006 (0, 0x01000002), one per flush
    24.61    host sends the configuration properties of 6.3 again with the new sizes: 0x1003 2 0x8002, 0x1003 3 2, 0x201002 (unchanged),
             0x201001 1/2 0x20, 0x201001 3 = 5 5, 0x1003001 2 0 / 3 1, 0x1001 3 = 0x500 0x2e0, 0x20100c 2 = 0x161000, 0x20100c 3 = 0x159000.
             No 0x1001 1 (the input size) and no 0x1015/0x1017 before the buffers.
    26.16    0x0021100b releasing internal buffer 6 (0x564000), answered 0x0022100c at 26.23. 26.65 the same for buffer 7 (0x5efb00), answered 26.72
    29.10    0x00011002 giving buffer 6 again at its old size and address (0x564000, 0xdd000000) and buffer 7 at the 1280x720 size 0x1291f00 at a new address
             (0xd8000000). Internal buffer 5 is neither released nor given again.
    29.111   0x1015 = 2 (it was 1 at both earlier points), 0x1017 = 4
    29.116   0x0021100d
    29.12-29.15  output buffers at the new sizes: five of stream 0 at 0x161000 and seven of stream 1 at 0x159000, on new addresses
    30.75    the input buffer with the IDR comes back (0x00221007, nothing decoded from it reported). The first 1280x720 frame at 31.47
    then     steady state as in 6.4 at the new size. End of stream as in 6.5

The input side is not flushed: input buffers stay with the firmware across the change, and decoding resumes with them. Before the change the host had 15 frames at the old size, all of them. None was lost. [INFER] a mid-stream change is the reconfiguration of 6.3 preceded by an output flush: flush the output side and wait for every output buffer and the flush acknowledgement, release and give again the internal buffers 6 and 7 sized for the new frame (6.6), resend the properties, resume with 0x0021100d, and give output buffers of the new size. The meaning of 0x1015 changing from 1 to 2 and of the second flush is not established. A driver that copies the observed values does what the test equipment did.

6.8 The event's second word, and 10-bit streams [OBS run3]

The sequence change event's second word was 0x01000001 or 0x01000002. It was 0x01000002 when the stream needed more type 3 buffers than the driver had announced (H.264 High with 6 against 4, HEVC with 7 against 4) and for both 10-bit streams, and 0x01000001 otherwise, including VP9 where the announced count was also lower than the event's. [INFER] the two values distinguish "can continue with the current buffers" from "buffers must be reallocated", but the VP9 case does not fit and the driver ran the same reconfiguration in both cases.

For 10-bit HEVC and VP9 the event carried property 0x01003007 with data 2, 0x20002 where 8-bit streams have 2, 0. The Linux driver closed the session at once and returned no frames. So the firmware recognises 10-bit streams, [INFER] 0x01003007 reports bit depth, and nothing about 10-bit output is observable with this test equipment.


7. Resume [OBS run2 dec-h264-720p, observations/dec.regs.txt]

When a session is opened while the core is suspended:

    power-up of section 2.2 and the two writes of 2.3
    secure call 0x4200010a with arguments 1, 0
    the register writes of section 4.4, unchanged, including the same queue addresses
    0x0aaa004c read 0x40000001 on the second poll, 170 us after the write to 0x0aaa0058 (against 11 ms at first boot)
    command 0x00010005 (1, 5, 1)

The queue indices carry on from their values before the suspend. Confirmed in version 2.16 also after both rings had wrapped (4.3.3). The firmware image is not reloaded.

Timing of the resume, added in version 2.8 (observations/dec.regs.txt, times in seconds). The whole of it took 600 us and the secure call followed the power-up without a pause:

    70.536887  0x0abf0bf8 written 0x00282800 (MVS0C switch on), on by 70.536911
    70.537984  mvs0c clock on (0x0abf0c34 = 0x80000221)
    70.537990  0x0abf0d18 written 0x00282800 (MVS0 switch on), on by 70.538010
    70.538016  mvs0 clock on (0x0abf0d34 = 0x221)
    70.538020  0x0aab0088 = 0
    70.538021  0x0aab0010 read 0x7f, written 0x73
    70.538031  secure call 0x4200010a(1, 0), returned at 70.538152
    70.538153  first write of 4.4 (0x0aaa0064)
    70.538157  0x0aaa0058 = 1
    70.538328  0x0aaa004c read 0x40000001

So the call was made 41 us after the MVS0 switch was written on, 15 us after the mvs0 clock was enabled and 10 us after the write of 0x0aab0010. The test equipment's SMMU fault interrupts counted 0 for every bank after every run, so on the test equipment nothing behind stream 0x2a00 touched an unmapped address at any resume. See 14.12 for what happens when the call comes later.


8. Suspend [OBS run2 boot, dec-h264-720p]

About 1.5 s after the last session closes:

    command 0x00010002 (size 8)
    read 0x0aaa004c until it is 0x40000001 and 0x0aac0010 until it is 1. Write 0x0aaa0150 = 1 once more. Then poll until 0x0aaa004c reads 0x00000101 (0.26 ms later)
    read 0x0aac0010 (1)
    secure call 0x4200010a with arguments 0, 0
    video clock controller: 0x0abf0d18 written 0x00282800 (bit 1 dropped), mvs0 clock off (0x0abf0d34 = 0x220), then 0x0abf0d18 written 0xf8282801 (bit 0 set, bit 11 stays set in the written value)
    0x0aaa0168 = 3
    0x0aae0000 = 1, read 0x0aae0004 until 1
    0x0aab005c = 1, then 0x0aab0060 read 11 times over 2.1 ms (about 210 us apart), every read 0. Only then the next line
    mvs0c clock off (0x0abf0c34 = 0x220), clock source 0x0abf0b94 parked (config 0), PLL 0 off (0x42c = 0x80801804, 0x438 = 0, 0x464 = 0), GCC_VIDEO_AXI0_CLK off
    0x0abf0bf8 written 0xf8282801 (bit 0 set, bit 11 stays set in the written value)

Corrected in version 2.7. Earlier versions said "read 0x0aab0060 until 0". That was wrong: the register read 0 on the first read and the test equipment went on reading it, in both captures of a suspend (boot at 40.466469 to 40.468591, dec-h264-720p at 72.355217 to 72.357297), 11 reads each time, all 0, and the mvs0c clock went off 2 us after the last read. [INFER] the test equipment waits for a value other than 0 and gives up after about 2 ms. What value it waits for was never seen. What is observed and should be kept is the timing: the mvs0c clock, the clock source, PLL 0 and GCC_VIDEO_AXI0_CLK stayed on for 2.1 ms after the write of 0x0aab005c. The write of 0x0aae0000 was answered by 0x0aae0004 = 1 on the first read, 2 us later, both times.

[INFER] 0x0aaa004c = 0x101 is the firmware's "ready for power collapse" answer to command 0x00010002.


9. Register summary [OBS run1, run2]

Every register of the codec block that any capture touched. Offsets are from 0x0aa00000.

    0xa001c   W 1                 interrupt acknowledge
    0xa0048   W 1                 boot, see 4.4
    0xa004c   R                   status: 0 while booting, 0x40000001 running, 0x00000101 ready for power collapse
    0xa0050   W 1
    0xa0054   W                   queue table IOVA
    0xa0058   W 1                 start
    0xa005c   W                   side page IOVA
    0xa0064   W                   shared range start
    0xa0068   W                   shared range size
    0xa0148   W 1
    0xa0150   W 1                 doorbell to the firmware
    0xa0160   W 3, 2, 0
    0xa0168   W 0 at boot and resume, 3 at suspend
    0xb000c   R                   interrupt status, always 0x4
    0xb0010   R/W                 0x7f before, 0x73 written
    0xb005c   W 1, 0xb0060 R 0 eleven times over 2.1 ms    suspend, see 8
    0xb0088   W 0
    0xc0010   R 1                 read around power collapse
    0xe0000   W 1, 0xe0004 R 1    suspend

Nothing in the 0x00000 to 0x9ffff part of the block was accessed: the host never touches the decoder's own registers. All decoding is done by the firmware in response to packets.


10. Results of the test equipment [OBS run2]

Hardware output compared with software decode of the same file, both converted to planar 4:2:0, frame by frame:

    H.264 High 1280x720 with B-frames     60 of 60 frames identical
    H.264 High 1920x1080                  60 of 60
    HEVC Main 1280x720                    60 of 60
    VP9 1280x720                          60 of 60
    H.264 Baseline 320x240, raw stream    2 of 60

run3 decoded 8-frame clips: all 73 clips that decoded at all were bit-identical to software decode (23 of 26 sizes for H.264, 24 of 26 for HEVC, 26 of 26 for VP9, see 6.7 for the failures). That includes H.264 at 320x240 in an MP4 container, so the run2 mismatch above belongs to that one clip (a raw Annex B baseline stream), not to the frame size. Unloading the Linux driver module deadlocked the test kernel, so no capture covers a full driver teardown.


11. How the observations were made

- Kernel: Linux stable 7.3.8, unmodified, built on the X13s with the a690obs configuration plus the video driver and video clock controller as modules, local version "-irisobs". 7.0.14 has no device tree node for this block. Booted with the video modules blacklisted so that their first load could be traced.
- Traces: ftrace with the MMIO read/write events, a kprobe on the secure monitor call entry, and the clock, regulator, interconnect, IOMMU, DMA, V4L2 and interrupt events, one capture per scenario (tools/cap.sh).
- Queues: tools/qsnoop.py maps the queue pages through /dev/mem (their physical addresses come from the IOMMU map events of the boot capture), logs each change of the three queue headers with a timestamp, and dumps the region at the end. Because no ring wrapped, each dump holds every packet since boot.
- Workload: ffmpeg's V4L2 decoder wrappers on synthetic 60-frame clips generated on the laptop (clips/SHA256SUMS).
- run3 used the second boot as well: tools/sweep.sh, 82 decodes, packets only. It follows the queues when the driver re-creates them after a firmware failure by reading the new IOMMU map events.
- run1 used the first boot (videocc-probe, iris-probe, open, one decode, no queue recording). run2 used the second boot (boot, open, five decodes, idle, all with queue recording except boot).
- run9 (15 December 2026, added in version 2.16) used one boot: tools/ringmon.py, a wrap-aware recorder (every header change, every write index advance read modulo the ring, snapshots of the ring end), with the run8 V4L2 client tools/v4ldec on a 24000-frame H.264 320x240 clip and 300-frame cuts of it, output checked by per-frame MD5 against software decode. One register trace of the doorbell and interrupt acknowledge writes only. Then the 128x128 H.264 clip of run3 under ffmpeg to force the fatal of 6.7, with a second recorder on the new queue pages. ffmpeg's own V4L2 wrapper stalled after the sequence change on the long clip, so it was not used for the long decode.
- The raw captures, tools and analysis scripts are in ~/Projects/PureDarwin/X13s/iris on the Mac and ~/iris-observations on the X13s, outside the PureDarwin tree. The reduced tables this spec cites are in observations/ next to it.


12. Open items

1. Internal buffer type 7 size rule (6.6). Close with one-dimensional sweeps: width in steps of 16 at a fixed height and the reverse, per codec, to separate the terms. Or test on PureDarwin whether an oversized buffer is accepted, which would make the rule unnecessary.
2. Small and odd failures: firmware fatal for H.264 and HEVC at 128x128 and 176x144, the H.264 stall at 352x288 (6.7), and the run2 mismatch on the raw baseline QVGA clip (section 10). Close with repeats of each, sizes between 176x144 and 320x240, and the same baseline stream in a container.
3. Meaning of secure call 0x42000c08's arguments (section 3). Check whether the values appear in the live device tree or in the firmware's program headers. Try the boot with the call's effect absent only on the test kernel.
4. Buffer type numbering versus stream numbering (6.1). Close with a capture where the application asks for a different number of frame buffers.
5. Capability message 0x00020001 (5.1). Decode offline from analysis/caps.txt. Not needed to decode, needed to report limits.
6. Ring wrap (4.3). Closed in version 2.16 by 4.3.1 to 4.3.3: packets are split across the ring end, indices are kept modulo 0x40000, nothing marks a wrap, indices survive suspend and resume and start from 0 after a restart. Still open: behaviour when a ring is full (close with a session that stops reading queue 1, for example a client that does not dequeue, while the recorder watches the backlog), a split with only one or two words before the end, and whether a fresh firmware accepts queues whose indices do not start at 0.
7. Errors other than the fatal of 6.7: corrupt stream, unsupported profile, watchdog. The restart after a fatal is now traced (6.7.1, version 2.13), and the packets sent after it were captured in version 2.16 (6.7.1, 4.3.3).
8. Mid-stream resolution change, seek (flush while streaming), 10-bit output (6.8) and HDR, compressed (0x8002) output to the application, encoder. None were captured.
9. Lower operating points: every capture ran at 560 MHz. A PureDarwin driver that always uses the top rate matches what was observed.
10. Whether the block works when the bootloader has not left clocks and power domains on: the test kernel ran with clk_ignore_unused and pd_ignore_unused. Before the driver loaded, the MX and MMCX domains were on and the four video power switches were off [OBS run2 boot, power domain summary].
11. Closed in version 2.2: the system SMMU setup for stream 0x2a00 is section 13.


13. System SMMU setup for the video stream [OBS run4 boot trace, observations/boot-smmu-gcc.txt]

The SMMU is the one the iommus property names, registers at 0x15000000, 0x100000 long. Offsets below are from that base. It was programmed by direct register writes. No secure call carried SMMU arguments. The register layout matches the ARM SMMU v2 architecture specification, which is the allowed source for field meanings. This section gives only the values seen.

Identification, as read: 0x20 = 0x4c017ea2, 0x24 = 0x6000006e, 0x28 = 0x00005111, 0x3c = 0x24. There are 162 stream match entries (0x800 + 4n) and stream-to-context entries (0xc00 + 4n), the low byte of 0x20 [CALC]. Versions up to 2.18 said 128, which was only the number the capture read. Context bank n is at 0x80000 + n x 0x1000, its attribute registers at 0x1000 + 4n and 0x1800 + 4n.

What the boot firmware left: 0x00 read 0x00260406. Stream match entries 0 to 8 held live values (0x800000e0, 0x800004a0, 0x800004e0, 0x800000c0, 0x84021000, 0x80110584, 0x80000820, 0x80000860, 0x80000800). Entries 9 to 127 read 0. Entries 128 to 161 were not read on the test equipment. The video stream had no entry.

All 162 entries under PureDarwin [OBS 19 December 2026, observations/smr-dump.txt], read by a one-off driver build at its first attach, 46.76 s after boot, after the display driver had attached. Entries 0 to 8 held the nine values above. Their stream-to-context entries read 0 to 5 for entries 0 to 5 and 6 for entries 6, 7 and 8: translation into banks 0 to 6. Every entry from 9 to 161 read 0, with 0x00020000 in its stream-to-context entry. So nothing the boot firmware set up lives in entries 128 to 161, and the first free entry is 9.

Global setup, once, in order (0.489 to 0.499 s):

    0xdfc written 0x000100ff, 0x11b4 written 0x00010000
    0x00 written 0x00260407
    0x48 read 0, written 0
    for each n in 0..127: 0xc00 + 4n written 0x6d, then 0x800 + 4n written back with the value it held
    for each context bank: +0x00 written 0, +0x58 written 0xc00001fe, then +0x04 read (0x3 for bank 6) and written with bit 1 cleared
    0x6c and 0x68 written 0xffffffff
    0x10 read 0x1c, written 0x51c
    0x70 written 0xffffffff, 0x74 read 0
    0x00 written 0x00261836

The video stream (0.525 to 0.560 s). The test kernel used match entry 15 and context bank 6. Other streams took other entries in the order their devices appeared, so the numbers are not fixed by the hardware [INFER]:

    0xc3c (stream-to-context 15) written 0x6d
    0x83c (stream match 15) written 0x84002a00         valid, mask 0x0400, id 0x2a00
    0x1818 written 1, 0x1018 written 0x0001f300        bank 6 attributes
    bank 6: +0x10 = 0x00038011, +0x30 = 0x0080351c, +0x20 (64-bit) = 0x0006000146743000, +0x28 (64-bit) = 0x0006000000000000,
            +0x38 = 0xf404ff44, +0x3c = 0xffffffff, +0x00 = 0x00001067
    0xc3c written 0x00000006

In +0x20 the low 48 bits are the physical address of the translation table and 6 is the address space id. The IOVAs of section 4.1 were then mapped through that table. The table writes themselves are memory writes and were not captured, nor were the invalidation writes that follow a mapping.

Not established: whether the entries 0 to 8 and the global state the boot firmware leaves are enough for a driver that only adds its own entry and bank, without the global pass above. The first 9 entries belong to streams the boot firmware set up and were preserved.


14. Observations from the PureDarwin test driver on the X13s, 13 December 2026 [OBS iristest journals, images 3 to 5]

These are readings from the hardware under PureDarwin, taken by the self-test driver. They add to the sections above and do not come from the test equipment. The self-test (machdep.pdiris_selftest and iristest) and the bring-up sysctls it used (pdiris_step, pdiris_stage, pdiris_rate, pdiris_gccset) were removed from the driver in image 18. The decoder is reached only through its user client (pdirisdec, pdiristest), and what follows is kept as the record of what they showed.

14.1 Section 2.0 confirmed. 0x00128004 read 0x80000008 and 0x00128028 read 0x80000000 before the driver touched them. With both enabled first, the whole power-up of 2.1 to 2.3 and the power-down of section 8 ran with every value as captured, also with no firmware loaded. After its output enable PLL 0's mode register read 0x80801805.

14.2 SMMU state under PureDarwin. Global 0x00 read 0x00260406. Entries 0 to 8 as in section 13, routed to banks 0, 1, 2, 3, 4, 5, 6, 6, 6. Entries 9 to 127 read match 0 and stream-to-context 0x00020000. Banks 0 to 6 had attribute registers 0x0001f000 and 1. Banks 7 to 63 had attribute registers 0 and 0 and arbitrary, different values in +0x00, +0x20 and +0x30 (bank 7: +0x00 = 0x38792714, +0x20 = 0xffe4cb068a7b0012 on one boot, 0x38792710 and 0xff648b460a7b0012 on another), so the leftover content of an unrouted bank says nothing about use.

14.3 A driver that only adds its own route works. With the global pass of section 13 not done, entry 9 and bank 7 programmed with the section 13 values (but +0x30 = 0x0080001c), the firmware read its queues through the route, booted and answered the system packets. All four secure calls of section 3 returned 0. The continuation counts varied between boots (4 and 2 on one, 14 and 24 on another).

14.4 Writing a bank's attribute registers back to 0 hangs the machine. Restoring 0x1000 + 4 x 7 and 0x1800 + 4 x 7 to the 0 they held before stopped the machine with no further output. An earlier build that first wrote bank 7's leftover +0x00, +0x20 and other registers back blocked the calling thread at some write in that sequence. Switching the route off by restoring the match entry (0) and stream-to-context entry (0x00020000), then +0x00 = 0, invalidation, +0x20 = 0 and +0x28 = 0 completed without trouble. A driver should leave the attribute registers as it programmed them.

14.5 0x0aaa004c passes through 0x00000001. On one boot the first non-zero value read after the write of 0x0aaa0058 was 0x00000001. The register read 0x40000001 some time later (read again after the driver had given up). So "non-zero" in 4.4 is not the condition: poll until 0x40000001. The time from the first to the second value was not measured. On another boot, after a session had failed (14.6), the register read 0x00000001 while it had read 0x40000001 before the session. What bit 30 means is not established.

14.6 Status 0x100b on the first input. In the one session run so far, with the command sequence of 6.1 and 6.2 for the 640x360 clip, the firmware answered the first 0x00211004 with 0x00221007 carrying status 0x0000100b (words: session, 0x100b, 0x4055, 0, 0, IOVA) and sent no sequence change event. No fatal event, side page text "Init SFR msg, NOT an error.", no SMMU fault. This status appears in no capture from the test equipment. On the test equipment, input whose payload bytes were zeroed or randomised (NAL header bytes kept) got status 0 on the first input and then the fatal event of 6.7 [OBS run5], so 0x100b is not what damaged input bytes produce there. Open.

14.7 Second session run, with a complete packet log (image 6). Every packet from session open to the first input matched observations/pk-h264-640x360.txt word for word apart from the session id and the IOVAs. The input buffer's bytes, read back through an uncached mapping, had the clip's CRC-32, and a walk of the SMMU tables gave the buffer's physical address. 0x0aaa004c went 0 to 0x40000001 9.985 ms after the write of 0x0aaa0058, with no intermediate value this time. The firmware answered the first input 82.3 ms after it was sent (0.66 ms on the test equipment) with status 0x100b. Afterwards 0x0aaa004c read 0x00000001 and the firmware did not answer the power collapse command. [INFER] the firmware waited for the decode hardware and gave up. The session ran with PLL 0 at 1680 MHz and MMCX at whatever level the boot firmware left for the display, which section 2.4 shows is outside every observed operating point. That is the leading explanation and is untested.

14.8 First correct decode under PureDarwin (image 7). With PLL 0 at 720 MHz from power-up (0x0abf0430 = 0x25, 0x0abf046c = 0x8000 in step 2 of 2.2, never raised) and nothing else changed from 14.7, the 640x360 clip decoded and all 8 frames had the expected CRC-32. This confirms 2.4: the 0x100b status of 14.6 and 14.7 came from running at 1680 MHz without the MMCX level that rate needs. Booting the firmware at 720 MHz works: 0x0aaa004c read 0x00000001 at 10.9 ms and 0x40000001 at 11.0 ms after the write of 0x0aaa0058. The power collapse handshake and power-down then completed.

14.9 Closed in version 2.12 by step 4a of section 2.2, see 14.17. As first recorded: second start in one boot. A second run in the same boot (route detached and attached again between the runs, entry 9 and bank 7 again, resume call instead of image load) did not start: 0x0aaa004c stayed 0 for 2 s, 0x0aab000c read 0x23, and bank 7 recorded a fault with status 0x00000402, address 0 and syndrome 0x002e0001. Whether the cause is in the driver's resume path or in something this spec lacks is not established.

14.10 Internal buffer 7 may be larger than the size the test equipment gave (image 7, first run after a boot). The same 640x360 session with internal buffer 7 given as 0x1291f00 bytes in both 0x00011002 packets and in the 0x0021100b that takes it back, where the test equipment used 0x5efb00, decoded all 8 frames with the expected CRC-32 and closed normally. The firmware answered every packet as in the control run. One size, one clip, H.264 only. 0x1291f00 is the value the test equipment used for H.264 at 1280x720 (observations/sweep-table.txt), about three times the 640x360 value. So giving a small stream the buffer 7 size of a larger one is accepted. [INFER] a driver that lacks the rule of section 6.6 can give every session the size observed for the largest frame it supports, taken from the sweep table for that codec (for H.264 0x1291f00 up to 1280x720, 0x95c6600 up to 4096x2160). Not tested: a size taken from a different codec's row, a size smaller than the observed one, and HEVC and VP9 at all.

14.11 Second start in one boot, image 8. The resume call 0x4200010a(1, 0) was made directly before the writes of 4.4, with nothing between, and returned 0. The result was the same as in 14.9: 0x0aaa004c read 0 for 2 s, 0x0aab000c read 0x23, bank 7 recorded status 0x00000402, address 0, syndrome 0x002e0001. So the time between the call and the writes is not the cause. In this run the route was not detached between the two runs (same entry, same bank, bank left on). The driver had removed every mapping after the first run's power-down and mapped the queue memory and side page again at the same addresses before the second power-up, and the queue memory kept its contents (queue 0 indices 0x320, queue 1 0x796). The first run's suspend was answered as on the test equipment (0x0aaa004c 0x101, 0x0aac0010 1, call 0x4200010a(0, 0) returned 0), and the power switches and clocks read as in the capture on the way down and up again. Known differences from the test equipment's suspend and resume that remain: (a) the driver did not keep the clocks on for 2.1 ms after writing 0x0aab005c (section 8, corrected in 2.7), it switched them off at once. (b) the second start followed the power-down within the same second, where the test equipment's suspends and resumes were seconds apart. (c) PLL 0 at 720 MHz at resume where the test equipment resumed at 1680 MHz. (d) no MX, MMCX or interconnect votes. When the bank 7 fault was recorded is not known: the driver read the fault status only after the second start had failed, so it may date from the first run's power-down.

14.12 Second start in one boot, image 9: the fault is raised during power-up, before the resume call. With the bank's fault status read and cleared at four points, in two boots (the second with a 5 s pause between the runs): no fault after the power collapse handshake, none after power-down (the 2.3 ms hold of section 8 was in place and 0x0aab0060 read 0 all eleven times), and after the second power-up, before the resume call, status 0x00000402, address 0, syndrome 0x002e0001. It was cleared there and the same fault was recorded again by the end of the failed boot handshake. 0x0aab000c read 0x20 in one boot and 0x23 in the other at the first poll after the writes of 4.4, where a first boot reads 0 at that point and 4 once running. The registers of 4.4 read back as written (0x0aaa0054 0xdfc00000, 0x0aaa005c 0xdfbff000, 0x0aaa0064 0xdfc00000, 0x0aaa0068 0x00400000). The 5 s pause changed nothing, so 14.11 (a) and (b) are ruled out. The bank's control register reads back 0x67 after 0x1067 is written: bit 12 is not kept. In the first power-up of a boot, before the image is loaded, no fault is raised. [INFER] after a suspend the codec's processor is not held stopped: once its power switch and clock are on it runs, and until the secure call 0x4200010a(1, 0) has been made it reads address 0 through the stream and fails, after which the call and the writes of 4.4 no longer start it. On the test equipment the call followed within 41 us of the MVS0 switch (section 7). The driver's power-up is a journaled stage of its own, with log lines between the steps and the call made stages later, so milliseconds to seconds pass. Not established: how long the window is, and whether the fault at power-up is itself harmless when the call follows in time.

14.13 Second start in one boot, image 10: the time to the resume call is not the cause. Power-up, the resume call and the writes of 4.4 ran as one sequence: the call was entered 37 us after the MVS0 switch-on write (41 us on the test equipment), returned at 157 us, and 0x0aaa0058 was written at 161 us. The result was unchanged: 0x0aab000c read 0x20 at the first poll 2 us after the writes, 0x0aaa004c stayed 0 for 2 s, and the bank recorded status 0x00000402, address 0, syndrome 0x002e0001. The inference of 14.12 is withdrawn. What stands: at a power-up that follows a suspend, something behind the matched stream reads address 0 and 0x0aab000c shows bit 5 before the firmware could have done anything with the writes of 4.4. Neither happens at the first power-up of a boot, and neither happened on the test equipment at any resume. The host's register writes from suspend to resume match the capture as far as they have been compared. Not yet known: which stream identifier the faulting access carried (the SMMU records it per bank in the global register at 0x15001400 + 4 x bank, ARM IHI 0062 "SMMU_CBFRSYNRAn"), whether the secure calls change any stream match entry or bank, and what 0x0aab000c reads directly after power-up. Also not tried: a second session on a firmware that was never suspended. The test equipment suspends about 1.5 s after the last session closes, and sessions opened sooner run on the firmware as it is (every dec-* capture after the first opened that way or after a resume). A driver that never suspends between sessions has no observed reason to fail.

14.14 A second session on a firmware that was not suspended works (image 11). After the first session closed (0x00010008 answered by 0x00020007), with no power collapse command, no state call, no power-down and the queues left mapped, a new session was opened with 0x00010007 on the running firmware, without resending 0x00010005 or any other system packet. It decoded all 8 frames with the expected CRC-32 and closed normally. The suspend and power-down after it were answered as usual. That second session also used internal buffer 7 of 0x1291f00 bytes, the second confirmation of 14.10. A driver can therefore serve sessions one after another by leaving the firmware running between them and suspending only when it will not be needed again in that boot. Not measured: the power the block draws while idle and not suspended.

14.15 Second start after a suspend, image 11 diagnostics. In the resume sequence, read directly after the 0x0aab0010 write and before the secure call: 0x0aab000c = 0x20 and the bank's fault status 0x00000402. The same directly after the call returned (call entered 38 us after the MVS0 switch-on write). So both are raised by the power-up alone, within those 38 us, before the secure call. The bank's stream register (0x1500141c) read 0x00002a00: the access to address 0 carries the codec's own stream identifier. The stream match entries, their stream-to-context values and banks 0 to 7 read the same after attach, after the first case's power-down and after the failed resume: the secure calls change nothing visible there. After the failed resume 0x0aae0004 read 1, 0x0aab0060 read 0 and 0x0aac0010 read 0 (it reads 1 on a running firmware). The cause remains open. Still not compared with the test equipment: what 0x0aab000c reads between its power-up and its resume call (the capture has no read there).

14.16 What the test equipment shows at a resume, read live (run6, 14 December). The test equipment's bank for the codec (bank 6) kept the arbitrary values it had before first use in its fault address, fault syndrome and stream registers after a boot, a suspend, a resume, a decode with correct frames and another suspend, and its fault interrupts counted 0: the access to address 0 of 14.12 to 14.15 never happens there. Its bank control register also reads 0x67 after 0x1067 was written. While a session ran: 0x0aaa004c 0x40000001, 0x0aab000c 0, 0x0aab0010 0x73, 0x0aac0010 1, 0x0abf0bf8 0xf8282800, 0x0abf0d18 0x00282802. While suspended every codec register read 0 except 0x0aae0000 and 0x0aae0004, which read 1 from the first suspend on, also while a session ran: they are not cleared by a resume and are not a sign of failure. [INFER] the missing step 4a of section 2.2 is the cause of 14.9 to 14.15: without the bus reset pulse, the first power-up of a boot works because nothing had run before, and a power-up after a suspend leaves the block's bus side in the state the suspend left it. To be confirmed on PureDarwin.

14.17 Resume works with step 4a (image 12). With the bus reset pulse of section 2.2 step 4a in every power-up (0x00128010 read 0x80000220, 0x80000224 while set, 0x80000220 after), one boot ran three sessions with a suspend and a resume between each: all three decoded 8 of 8 frames with the expected CRC-32. At both resumes 0x0aab000c read 0 and the bank showed no fault before and after the secure call, the call was entered 38 us after the MVS0 switch-on write, and 0x0aaa004c read 0x40000001 121 us after the write of 0x0aaa0058 (170 us on the test equipment, 11 ms at a first boot). No fault was recorded at any point of the run. This confirms the inference of 14.16 and closes 14.9 to 14.15. The driver still runs power-up, the resume call and the writes of 4.4 as one sequence without logging between them. Whether a resume also works with pauses between those steps (14.12, 14.13) has not been tried again with step 4a in place.

14.18 The PureDarwin decoder, images 14 and 15. Image 14 passed 28 of 28 tests and image 15 29 of 29, with the full decoder on PureDarwin, at 720 MHz:
- H.264 640x360 Baseline, 1280x720 Main with B-frames and 1920x1080 High with B-frames: correct through the user client, through the decode daemon's socket and through VideoToolbox. 1080p ran at about 70 fps through the user client and 48 to 51 fps through the daemon and VideoToolbox (30-frame clips, start-up included).
- HEVC Main and VP9 profile 0 at 1280x720 and 1920x1080: correct through the user client and the socket on their first run (HEVC 1080p 70 fps direct, VP9 1080p 67). Internal buffer 7 was given the largest sweep-table value up to 1080p for each codec, as 14.10 proposed. This is the first confirmation of 14.10 for HEVC and VP9.
- Suspend after 1.5 s idle and resume, through the real path. Two and three sessions at once, including 1080p.
- A mid-stream change from 640x360 to 1280x720 is refused by the driver after 14 frames, as designed, because the test equipment's behaviour for it has not been captured.
- H.264 128x128 (8 frames, the driver's own clip, opened with a test-only override of the 320x240 limit): decoded 8 of 8 frames and the firmware kept running. On the test equipment the 128x128 H.264 stream of run3 (a different encoding) ended in the fatal of 6.7. So the restart of 6.7.1 has not been exercised on PureDarwin, and whether small sizes fail because of the stream, of the firmware or of the test equipment's buffer sizes is open.

14.19 The first restarts on PureDarwin, and VP9 at 641x361, image review3 (17 December) [OBS review3, observations/review3-restart.txt]. A 15-frame VP9 profile 0 clip at 641x361 was decoded through the user client, the daemon's socket and VideoToolbox. The sequence change gave frame 648x368 (0x288 x 0x170) and picture 641x361 (0x281 x 0x169). The first picture message (0x00221008, size 112) gave 0x288 x 0x170 in words 13 and 14, the frame size and not the picture size that H.264 reports there (5.5). The driver took that for a packet the spec does not describe and restarted the firmware as in 6.7.1, which is the first time the restart ran on PureDarwin. Steps 1 to 3 went as in 6.7.1. Four restarts followed in that run, each after the restart before it had been torn down. The two that came directly after a session died with its buffers queued failed: after the load of section 3 and the writes of 4.4, 0x0aaa004c read 0x00000001 from 11 ms on and stayed there for 2 s, 0x0aab000c read 7, and the codec's bank recorded a fault (fsr 0x00000402, fsynr0 0x002e0013) at 0xda72db80. That address lies in a stream 1 buffer of the session that had died, unmapped by then. The two that came after one of those failed starts (power-down only, no session) read 0x40000001 at 11 ms and decoded normally. [INFER] the codec still had an access of the dead session pending, and it is made at the next power-up. On the test equipment (6.7.1) the failed session's buffers were still mapped at the restart, so such an access would not fault there, and 0x0aaa004c read 0x00000001 before 0x40000001 there too. The driver now keeps the buffers of every session that dies with the firmware mapped, with their memory and addresses, until the next start has come up, and only then unmaps and frees them. Whether that lets the first restart come up is to be confirmed on PureDarwin. It also takes a VP9 picture up to the frame size of the sequence change as the session's picture, the top left of the frame.

14.20 Restarts after a session the decoder was working on, image held-test (17 December) [OBS held-test, pdiristest journal]. The driver of 14.19 with the VP9 size check of before 14.19 put back, so that the 641x361 clip made the driver restart the firmware three times in one run. Every restart came up: steps 1 to 5 of 6.7.1 ran, there was no fault in the codec's bank at any point, and the buffers kept mapped (59 of them, 93116 KB, at the first restart) were released after system init was answered. So keeping them mapped removes the fault of 14.19. What followed depended on the session that had died. After a session that had already returned a picture (two restarts) the next session opened, loaded and started normally, took its input buffers and never returned any: no message for 2 s per buffer, 0x0aab000c read 0x0000000b, and the codec interrupt fired 1.1 million and 2.4 million times although each was acknowledged as in 4.5. In one of the two, stop was then not answered as well. After a session whose first input had never come back (one restart) the next session decoded normally up to its first picture, with 11 interrupts. With the restarts of 14.19 the pattern is the same in seven restarts: those that follow a session the decoder had worked on fail, those that follow a session where it never ran work. [INFER] a restart while the decoder is working on a frame leaves it in a state that neither the bus reset nor the core reset of 2.2 clears. On the test equipment (6.7.1) a restart only ever followed the firmware's own failure event, which in every capture came before a picture, so this case was never observed there. Every restart in 14.19 and here was the driver's own decision on a firmware that was answering. The driver now ends a session whose picture it will not take (larger than the session's frame, in a buffer the firmware does not hold, or with no room to keep it) as an ordinary session ends, with the flushes, stop, release and close of 6.5, and does not restart the firmware. A restart still follows the failure event, a nonzero status, a packet the spec does not describe and a firmware that does not answer. Open: how to recover a decoder that was working when the firmware stopped, and what bits 0, 1 and 3 of 0x0aab000c mean.

14.21 A flush while input is still being decoded, image held-test2 (17 December) [OBS held-test2, pdiristest journal]. The driver of 14.20 with the same test change. Three VP9 641x361 sessions were refused at their first picture and ended as 14.20 says, starting with the first flush of 6.5 (0x00211008 with 0x01000002) while one input buffer had been given and had not come back. Each time the firmware returned all 32 stream 1 buffers empty (0x00221008 of size 104) within 0.3 ms and then, 0.1 ms after the last, sent the failure event of 6.7 (0xff, 1, 1, 0xdeadbead, 0). The side page read "Err_Fatal - video_decoder.c:1577:292f6". The driver restarted the firmware as in 6.7.1 and all three restarts worked: the next session decoded normally each time, 0x0aab000c read 4, and a 12000-frame decode later in the run was correct. This agrees with 14.20: a restart that follows the firmware's own failure event works, also when the session had returned pictures. [INFER] the output flush is only valid when the decoder is not working, which is after the end-of-stream marker has come back (6.5) or at a sequence change (6.7.2), the only two places the test equipment sent it. The driver now runs a refused session to its end first: it sends the end-of-stream marker, gives every stream 1 buffer that comes back with a picture to the firmware again without keeping the picture, and when the marker's echo has come it goes on with the flushes, stop, release and close of 6.5. If the echo does not come in 5 s the firmware is restarted. Confirmed the same day, image held-test3: the three sessions were refused at their first picture, ran to the marker's echo and closed (5 access units in, 0 frames out), the firmware sent no failure event and was not restarted, and every later session in the run decoded correctly, the 12000-frame decode among them.
