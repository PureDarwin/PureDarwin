# Yoga Slim 7x internal panel bring-up

## NixOS baseline

Observations were taken on `methuss` on 2026-12-19 with NixOS kernel 7.3.8. The
running device tree identifies the machine as a Lenovo Yoga Slim 7x.

| Resource | Runtime device tree observation |
| --- | --- |
| MDSS | `qcom,x1e80100-mdss` at 0x0ae00000 |
| DPU | `qcom,x1e80100-dpu` at 0x0ae01000, primary region length 0x8f000 |
| Internal DP controller | `qcom,x1e80100-dp` at 0x0aea0000 |
| Panel | `samsung,atna45dc02`, EDID descriptor `ATNA45DC02-0` |

The reciprocal `remote-endpoint` properties in the running tree connect DPU
port 5 to DP controller port 0. DP controller port 1 connects to the panel
endpoint under its AUX bus. These observations come from
`/proc/device-tree/soc@0/display-subsystem@ae00000`.
The MDSS node's `iommus` property points to `qcom,x1e80100-smmu-500`
at 0x15000000 with the argument cells 0x1c00 and 0x02. That is the
runtime device tree's stream description. Firmware routing and context
bank configuration still need to be sampled.

`/sys/class/drm/card1-eDP-1` reports connected and enabled.
`/sys/kernel/debug/dri/1/state` shows eDP-1 on CRTC 0, with 2944x1840 at
60 Hz, a pixel clock of 522540 kHz and totals of 3024x2880. The active
primary plane uses SSPP 8 and a pitch of 11776 bytes. The reported fourcc
is AR30 and the modifier is 0x0500000000000001.

A two-second trace from a private tracefs instance recorded four desktop
flips. The primary `dpu_plane_set_scanout` events alternated between two
addresses, with a separate auxiliary plane in each transaction and
`dpu_crtc_complete_flip` about 14.5 to 17.2 ms after primary submission.
This measures Linux's active desktop scanout. The running kernel exposed
DPU tracepoints but no `rwmmio` event group, so this trace does not specify
the physical register write sequence. A later three-second trace
recorded `dpu_enc_trigger_flush` during each desktop commit. It reported
`INTF_MODE_VIDEO`, `intf_idx=6`, `ctl_idx=1` and
`pending_flush_ret=0x218c0`. The indices match the X13s trace numbering
for its INTF5 and CTL0. The returned flush mask describes the Linux
desktop's source arrangement, and has not been established for the
firmware split.

The KMS diagnostic's `top` block reports revision 0x90020000 at offset 0.
The `debug/sspp/*/src_blk` diagnostics give DPU-relative source block
offsets 0x4000, 0x6000, 0x8000, 0xa000, 0x24000, 0x26000, 0x28000,
0x2a000, 0x2c000 and 0x2e000. The active primary at 0x24000 reported
0x07300b80 at offsets 0 and 0xc, matching 2944x1840, and 0x2e00
in the low half of offset 0x24, matching the pitch. Offsets 0x14 to 0x20
held the plane addresses, including the auxiliary plane at 0x1c.
The sample at 0x30 to 0x38 held the source format tuple. These readings
identify the registers to compare with the inherited GOP surface.

## Firmware handoff

The existing PureDarwin SD card's `/private/var/log/neuswc.log` records
`IOGOPFramebuffer` at 2944x1840, 32 bpp and a pitch of 11776 bytes. It
also records the half-size presenter at 1472x920. The presenter's
`IOGOPFramebuffer::presentScaled()` copies changed rows into the GOP
aperture, so these logs establish the software presentation baseline.
The operator confirmed the desktop was visible on the internal panel
after a one-time boot of the existing SD image on 2026-12-19.

The next boot, with the read-only PureDarwin diagnostic kernel, sampled
the DPU at 23.066 seconds. Revision was 0x90020000 and the GOP framebuffer
was 2944x1840, 32 bpp, pitch 11776, physical address 0xe4800000. Two source
blocks held that same address:

| DPU offset | Source and destination size | Source and destination origin |
| --- | --- | --- |
| 0x4000 | 0x073005c0 (1472x1840) | 0x00000000 |
| 0x6000 | 0x073005c0 (1472x1840) | 0x000005c0 (x=1472, y=0) |

Both reported the full 0x2e00 pitch in the first pitch register, and
format words 0x000237ff, 0x03020001 and 0x80000000. All other sampled
source blocks had zero geometry and addresses. The inherited path
therefore fetches the two halves of one linear surface. A flip needs to
update both source slots and commit their changes together.

The XNU boot log reports a kernel physical base of 0x8801ff000. Linux
`/proc/iomem` reports some system RAM below 4 GiB, but that does not
establish that XNU can allocate a low scanout buffer. An address-only
flip probe must either verify that a distinct low buffer is available
and reachable through the inherited stream route, or establish a display
IOVA mapping before submitting the flip.

The expanded diagnostic boot sampled CTL0 at DPU +0x15000 with layer
words 0x0100002d and an idle flush register. LM0 and LM1 at +0x44000
and +0x45000 both reported a 1472x1840 output. INTF5 at +0x39000 had an
advancing line counter, from 0x4fa to 0x5c3 over approximately 1 ms.

The SMMU sample reported IDR0/1/2 0x4c017e75, 0x6000004a and 0x00005222.
Group 8 was the only valid group routed to bank 4. Its SMR was 0x80021c00
and S2CR was 4, matching the display stream description. Bank 4 had
CBAR 0x0001f000, CBA2R 1, SCTLR 0xe0, TCR2 0x60 and TTBR0 zero.
The observed context therefore passed the firmware framebuffer address
through without translation.

The opt-in `pdyogaflip=1` experiment checks the inherited state and uses
the X13s bank-4 translation protocol to identity-map the firmware surface
and map a distinct test surface. It stages both source addresses before
requesting one CTL0 commit. The tested mask 0x200c3 adds the adjacent
source bit to the X13s 0x200c1 request. The test holds magenta on the
left and cyan on the right for seven seconds, then restores the firmware
surface before disabling translation.

The first opt-in attempt stopped at an empty boot progress bar, as
reported by the operator. After returning to NixOS, the SD card's saved
kernel logs predated that boot. The same kernel collection reached the
desktop with `-v` and without `pdyogaflip=1`. The color pattern and a
successful commit have yet to be observed. The follow-up test logs
allocation, SMMU setup, and submission so the last visible verbose
line identifies the stage reached.

On the verbose retry, the last visible output was a truncated
`PDMSMYogaDisplayProbe` line after SMMU group 56. That part of the log
comes from the read-only sampling pass. No test submission was visible.
The sampler now omits invalid stream groups, and the opt-in flip runs
on a separate kernel thread 30 seconds after probe so that boot and
kernel log collection can proceed independently.

The operator photographed an XNU data abort with a zero fault address
during the deferred run. The probe had skipped the initialization
normally performed by GPU attachment. Its first `pdos_map_phys()`
adds a mapping under the fbsdkpi list lock, which was still null on
this attachment path. The probe now calls `pdos_xnu_init()` before
using either the mapping or contiguous allocation helpers.

On the first boot with that initialization in place, the operator saw
both colors on the internal panel. This visually confirms native
scanout of the distinct test framebuffer across both inherited source
blocks at the firmware mode. The operator also confirmed the normal
screen returned after the test. The SD card's saved kernel logs record
the successful commit (`test commit=1 fault=00000000`) at 93.682 seconds
of uptime and `console restored` at 100.766 seconds. The test surface
was physically above 4 GiB at 0x8a79b4000 and reached through the display
SMMU mapping, while the original GOP address remained identity mapped.

## Desktop presenter

The first desktop image enabled the CPU-rendered path with
`pdyoganative=1`. On methuss, `neuswc.log` reported opening
`PDDRMFramebufferMsm` and page flipping through its presenter. The
kernel logged 300 completed flips with SMMU fault status zero.

The X1E80100 MDSS service now matches automatically and publishes a
`PDDRMFramebufferMsm` for the internal eDP connector after checking the
inherited layout and preparing two scanout mappings.
The connector comes from the DP controller with a panel under its AUX
bus in the MDSS device tree. The driver requires a unique match, reports
the inherited geometry, and estimates the active refresh from the
advancing INTF5 frame counter. Connector metadata is available
independently of EDID.
`neuswc` can use its existing presenter protocol with those buffers.
The presenter enables translation on the first flip and flips back to
the identity-mapped console on close. A flip writes the source address
and the CTL flush request, then reads the flush register again. The
retire point is a later read that shows all request bits clear. On the
X13s, the display does not fetch the old buffer after that read
(sc8280xp-display.md section 17.5). This board has no SMMU trace of
the retire point yet. The flip also
waits for one frame-counter increment. This is only a lower bound.
On the first flag-free boot, the kernel published 2944x1840 at 60 Hz
and reported native scanout active. The compositor log named
`PDDRMFramebufferMsm` and its presenter. The Yoga kernel collection
now omits `IOGOPFramebuffer`. The loader still supplies the firmware's
surface and display timing for the early console and scanout handoff.

## Panel timing candidates

The EDID read from the panel by NixOS has two valid detailed timings
at the native 2944x1840 resolution. Both use a 522540 kHz pixel clock
and 3024 horizontal total pixels. The 60 Hz mode has 2880 total
vertical lines and the 90 Hz mode has 1920. Both advertise horizontal
sync at pixels 2952 to 2984 and vertical sync at lines 1848 to 1856. The
change is in the vertical back porch. The EDID checksums are
valid. The 60 Hz timing matches the NixOS DRM state captured above.

These timings are evidence that the sink supports a refresh-rate
switch at unchanged framebuffer geometry. They do not identify the
DPU and DisplayPort register sequence or establish that a live switch
can preserve the link.

The NixOS COSMIC greeter was switched from 59.999 Hz to 89.999 Hz and
back using its output configuration protocol. The DRM state confirmed
each refresh rate. The eDP link diagnostics reported 540000 kHz and
four lanes in all three snapshots. The DPU trace recorded encoder
disable, CRTC disable, mode set, CRTC enable, and encoder enable on both
transitions. Matching link parameters before and after does not establish
continuous link operation during the switch.

These block-relative KMS register values changed at 90 Hz and returned
to their original values after restoring 60 Hz:

| Block | Offset | 60 Hz | 90 Hz |
| --- | --- | --- | --- |
| DP link | 0x1c | 0x0b400bd0 | 0x07800bd0 |
| DP link | 0x20 | 0x04080048 | 0x00480048 |
| INTF5 | 0x0c | 0x00427200 | 0x002c4c00 |
| INTF5 | 0x1c | 0x0017fea8 | 0x0001d8a8 |
| INTF5 | 0x24 | 0x004271ff | 0x002c4bff |
| INTF5 | 0x2c | 0x0017fea8 | 0x0001d8a8 |
| INTF5 | 0x34 | 0x00427227 | 0x002c4c27 |

These snapshots establish timing differences. A modesetting
implementation still needs evidence for the write order, link controls,
and latch behavior.

### MMIO observation of the two transitions

A temporary NixOS observation kernel and MSM module enabled
`CONFIG_TRACE_MMIO_ACCESS`. The trace was filtered to the live
MDSS, DPU and eDP mappings from `/proc/vmallocinfo`, bounded by the
device tree windows. All per-CPU overrun and dropped-event counters
were zero. The mapped trace contained 6182 writes and 34912 post-reads.
Trace SHA-256 is
`d38120f437248bdf2bd84a0254242e5c5052fb70b51b121ff8a84fecc9a2d83f`.
The live mapping list SHA-256 is
`22a5d9a386cf7d5b3f93d1c04e206ca07ff7da9a193f79ed5125af55957097c1`.

On 60 to 90 Hz, the eDP link state register at physical 0x0aea0404
was written with 0x100 (idle request) at 89.486329 s. The DPU INTF5
timing engine at 0x0ae3a000 was written with zero at 89.497644 s.
The five INTF5 timing words listed above were written with their
90 Hz values at 90.264365 to 90.264376 s. The trace reported link
training pattern writes of 1 and 4 after this, with two sequences
observed. The two DP link timing words at 0x0aea041c and 0x0aea0420
were written at 90.398687 to 90.398688 s. The link state register was
written with 0x80 (video request) at 90.411721 s. The reverse switch
showed the same order for these events with the 60 Hz timing words.

This establishes that the observed Linux switch retrains the link,
even though its steady-state rate and lane count are identical. The
raw trace stays outside the tree. The writes above alone do not give
a complete recipe for link training, PHY and clock control, or
commit retirement.

### Panel AUX identification

With the same observation kernel, a single I2C message pair per
128-byte block on the eDP controller's I2C-over-AUX adapter (sink
address 0x50) returned the same 256 bytes as the NixOS DRM connector.
The trace has no dropped events. Trace SHA-256 is
`3aa05bbe782a25109ca4249b9721ef336a2cf25df5e775bcca32a5ea63c9ddeb`
and EDID SHA-256 is
`5777768e134ececd009837296e8f2f628c2c54e1faf8a791dd524eba0a616`.
A separate native AUX read returned DPCD bytes
`14 14 c4 01 00 00 01 c0 02 14 00 00 00 09 82 00`.

The I2C read is split by the observation driver into 16-byte chunks.
For each chunk, it sends command 0, address 0x50, length byte 0
and the current offset through the AUX FIFO, with transaction 0xf00.
The read sends command 1, address 0x50 and length byte 0x0f with
transaction 0x700. FIFO is AUX +0x34, transaction is AUX +0x38, and
the clear register at AUX +0x4c receives 0x1f, 0x9f, then zero
before triggering each transaction. Completion in AHB +0x20
includes bit 3 and is acknowledged with bit 4. The read then
sets transaction 0x500, selects the FIFO start with 0x80000001,
discards the first FIFO word, and takes the low data byte from bits
15:8 of each indexed word. The first read yielded indices 0 to 15
and the panel EDID header.

PureDarwin uses this AUX path to read and checksum the panel EDID on
the inherited link before publishing it.

The operator confirmed that the first PureDarwin AUX build published
EDID in the framebuffer's IORegistry properties. The native DPCD
read uses the same FIFO read flag, with transaction 0x200 instead of
the I2C control word. The recorded 16-byte capability read cleared
the transaction word before selecting and draining the reply FIFO.

### Timing relationships observed in the 60 and 90 Hz pair

The DP link word at +0x1c encodes vertical total in the high half
and horizontal total in the low half. At +0x20, the high half is
`vtotal - vsync_start` and the low half is
`htotal - hsync_start`. Both expressions reproduce the captured
words for the two modes.

INTF5 +0x0c is the vertical period in units of half the EDID
horizontal total, as observed with this split scanout. The change
between modes is 960 lines x 1512 units per line (0x162600).
The same delta appears at +0x1c, +0x24, +0x2c and +0x34. Relative
adjustment from the validated firmware timing preserves the
unchanged horizontal and phase offsets. This relationship is
established only for the matching geometry and sync timings of
this pair. It does not authorize changing those registers live
while either timing engine is running.

The observed source idle request writes 0x100 to LINK +0x04. The
completion appeared at AHB +0x24 as bit 3, with bit 4 acknowledging
it. Video resumes with 0x80 at LINK +0x04. The driver uses these
operations to stop the stream before updating the timing registers.
It leaves the PHY and trained link configuration in place, since
the admitted timings share a pixel clock, active size, horizontal
total, and sync positions and polarities. It snapshots the timing
registers for rollback and checks the measured frame rate and sink
status before publishing a new active timing.

On methuss, PureDarwin switched from 60 Hz to 90 Hz at 2944x1840
through Settings. The operator saw a brief blank during the stream
restart, then confirmed that the desktop returned and the Settings
confirmation timer switched the panel back to 60 Hz.

Lane status and interlane alignment are checked at DPCD 0x202 to 0x204
as described in the [AMD DisplayPort TX Subsystem Product Guide](https://docs.amd.com/r/en-US/pg299-v-dp-txss1/Training-Pattern-2/3/4-Procedure-Symbol-Recovery-Interlane-Alignment-for-8b/10b-Channel-Coding-Link-Rates).

### Brightness and panel power observations

In each recorded Linux modeset, AUX wrote `02` to DPCD `0x721`
and then `04 00` to `0x722` in a two-byte transaction. The
[VESA eDP 1.4 register definitions](https://www.scribd.com/document/759155388/VESA-E6-98-BE-E7-A4-BA-E6-8E-A5-E5-8F-A3-E6-9C-AF-E8-A7-84-E8-8C-83-VESA-Embedded-DisplayPort-eDP-Proposal-v1-4)
describe mode 2 as AUX brightness control and the two subsequent
registers as the brightness level. The trace also shows a read of
`0x600` followed by a write of `01` before training the main
link.

On the regular NixOS kernel, the internal `dp_aux_backlight`
reported a maximum of 2047. The active eDP sink returned
`05 9b 86` at `0x700` and `00 02 04 00 0b` at `0x720`.
The latter includes the two-byte level (1024) and the current
11-bit brightness range. Writing 896 through the Linux backlight
interface changed the readback at `0x722` from `04 00` to
`03 80`; the original level was restored. The sink advertises
panel power control at `0x600` but lacks the AUX backlight-enable
capability. The Linux backlight power setting produced no change
in the observed AUX display-control or brightness registers.

PureDarwin reads the active AUX brightness mode and bit count from
the sink, then exports brightness control through PDDRMFramebuffer.
Each requested level is read back before the operation is reported
as successful. The operator verified that the Settings slider
dimmed and brightened the internal panel on methuss.

The Linux DPMS observation held DRM master and the connector open
across both transitions. With DPMS Off, CRTC 110 became inactive
and AUX reads returned busy. The trace showed stream idle, DPU
timing disable, then main-link disable. The captured controller
window showed no write to DPCD `0x600` during that off interval.
At wake, the CRTC transitioned back to active. AUX wrote D0 at
`0x600`, then the controller trained at HBR2 with patterns 1
and 3 before enabling video, restoring brightness, and restarting
DPU timing. PureDarwin's refresh switching keeps the main link
trained throughout, so that path does not establish wake from
DPMS Off.

A second observation included GPIO, regulator, clock and SPMI
events. The panel's `enable-gpios` resolves to PMIC SID 3 GPIO 4.
Its `power-supply` resolves to the active-high fixed 3.3 V regulator
on TLMM GPIO 70. The transmitter's `phys` points to the PHY at
`0x0aec5a00`. PureDarwin publishes these phandle specifiers on
`PDX1E80100Display` for comparison with the firmware handoff.

On Off, the PMIC enable went low first. The trace then showed
stream idle, timing and link disable, pixel/link clock gating and
PHY host exit. The 3.3 V rail went low about 154 ms after the
PMIC enable. On wake, MDSS and AUX clocks and the eDP reference
clock resumed, then the 3.3 V rail rose. The PMIC enable rose
404 to 446 ms after the rail in the two captured cycles, following
link training and stream setup. These are observed intervals.

The PMIC writes used SID 3 and the peripheral at `0x8b00`.
For the two GPIO transitions the configuration bytes were the
same except at `0x8b44`, which was `00` at Off and `80` at On.
The PMIC GPIO should use the existing PureDarwin SPMI arbiter.
The initial observer loaded the instrumented MSM module but
autoloaded the regular PHY module. With the instrumented PHY
module loaded explicitly, two held-master DPMS cycles recorded
the same 141 PHY address/value writes in order. The writes span
the PHY control, PLL/common, and both TX register windows. They
include the transition to idle, reference-clock bring-up, PHY
initialization before link training, and TX level changes during
training. The PHY window comes from the live device tree. A
common-window read at `0x0aec51f8` progressed through `00`,
`00`, and `01` at roughly 0.5 ms intervals in both captures.
The subsequent PHY read at `0x0aec5ae0` returned `07`.
A separate capture correlated clock events with the display clock
controller's regmap writes at `0x0af00000`. These are observations
of the Yoga at the captured HBR2 link configuration, with raw
traces retained outside the repository.

The first PureDarwin power path deasserts panel enable through
PDQcomSPMI, idles the stream, stops DPU timing and the main link,
then cuts the fixed panel rail. It retains the host PHY and clock
configuration during the first tested transition. Wake raises the rail and waits
for AUX, retrains the receiver using the inherited four-lane HBR2
settings, restores panel enable and brightness, and checks link lock
and scanout. This path is exposed for controlled testing through
`sudo /usr/sbin/displaymode power 0 toggle`, which requests wake
after two seconds and retries once if the first wake fails.

With adaptive TX levels and source pattern-ready polling, the
PureDarwin wake reached lane lock and measured 60 Hz on the DPU
while the operator still saw a dark panel. The Linux wake capture
also restored downspread and channel coding at `0x107 to 0x108`
and eDP configuration at `0x10a` before training. The PureDarwin
driver snapshots those sink values before cutting the rail and
restores them as part of the training transaction. The panel
remained dark after these settings and the transmitter's saved
stream registers were restored. Before and after wake, the
receiver returned `77 77 01 01 55 55` at `0x202`, no
compression enable at `0x160`, and the same AUX brightness
configuration at `0x720`.

In the held-master SPMI capture the panel-enable write completed
before brightness restoration, and DPU timing started about
6.5 ms later. The PureDarwin wake path now follows that order
after issuing the video request.
Matching that order preserved lane lock, receiver status, and
brightness readback, while the operator still observed a dark panel.
The PMIC path also reasserts the inherited peripheral-enable
value at `0x8b46` after the level write, as seen in the SPMI trace.
The operator still observed a dark panel with that change.
The returned GPIO value, link status, brightness readback and
DPU frame counter establish that the software sequence completed,
but do not establish successful visible wake. The captured Linux
cycle also shuts down and reinitializes the host PHY and clocks,
whereas that PureDarwin test retained them.

A follow-up resolves the DPTX3 clock provider from the live tree
and cycles the pixel, link-interface, and link branches. The
observed DISPCC offsets are `0x8094`, `0x809c`, and `0x8098`.
The trace shows bit 0 requesting enable and bit 31 set while a
branch is halted. The driver checks the branch state after each
write. Wake reasserts the panel rail before training and enables
the pixel branch after training. The PHY PLL, reference, AUX,
and shared display bus clocks remain configured.
The driver resolves the DISPCC provider on the first power request.
With the dedicated branches cycled, the Yoga again reported
60 Hz and the original link and brightness state after wake but
remained visibly dark. This test did not cycle the PHY reference
clock or restart the analog PHY and PLL.

The next wake test adds the analog restart from two matching instrumented
DPMS captures. The live PHY phandle supplies the PHY, TX0, TX1, and PLL
windows. Wake pulses the display AUX reset and restores the PHY AUX setup
before raising the panel rail. After the sink acknowledges D0, the driver
programs the captured HBR2 settings and waits for the PLL and PHY ready
bits before enabling the link branches and retraining. This sequence
initially kept the reference clock running.

The first PHY restart measured 119 Hz in the 60 Hz mode. The
captured Linux sequence writes `02` to PHY offset `0x74`. The
working firmware handoff instead uses `03`. Preserving the
inherited value restored 60 Hz and four-lane lock in PureDarwin,
while the panel remained visually dark. The inherited DPCD
eDP configuration already had alternate scrambler reset enabled.
Replaying the Linux source link-control value and, separately,
starting DPU timing before asserting panel enable both left the
panel dark.

The dedicated eDP reference gate at TCSR offset `0x15130`
then read back the expected `1 -> 0 -> 1` over a power cycle.
The driver measured 60 Hz with lane lock and AUX brightness
readback after wake. The operator still saw a dark panel.

An enable-only test visibly blanked and restored the panel while
the supply and video stream remained active. A second test held
the 3.3 V rail on while cycling panel enable, the dedicated clocks,
the PHY, and the eDP link. The operator verified that the desktop
returned in that test as well. The tests below cut the panel supply as well.

A diagnostic `pdedpcoldtrace=1` boot argument enabled a full supply
cycle through the existing panel power test. The driver logged the
GPIO readback at rail-off and rail-on, sampled AUX HPD status at
`0x04` during the existing 250 ms settling interval, and recorded
the result of each DPCD D0 transaction. In one successful NixOS
capture, HPD status reached `0x40000001` about 118 ms after the
rail-on GPIO request. The GPIO readback reports the requested
power state. HPD and AUX report the sink's response.

In the failed PureDarwin capture, the timestamps put HPD at
`0x40000009` about 121 ms after the rail-on readback. The first
DPCD D0 write and readback succeeded about 217 ms after that
readback. The link then reported four locked lanes and scanout
measured 60 Hz, while the panel stayed dark. Both captures show
the receiver reaching the same high HPD status bits at similar
times. The low status bits differ between the two captures.

The Linux capture writes `0x4477` then `0x46f7` to LINK offset
`0x08` before requesting video. The firmware handoff uses
`0x45f7` at that offset. A diagnostic build confirmed it replayed
the two captured writes with four-lane lock and 60 Hz scanout
after wake. The panel remained dark. Subsequent tests preserve
the inherited stream configuration.

A subsequent cold test wrote `02` to PHY offset `0x1c` before
stopping the reference clock and held that state for 150 ms
before cutting the panel rail. The write read back as `02`.
HPD returned in 119 ms and AUX and 60 Hz scanout recovered.
The panel still stayed dark.

Moving the panel-enable write ahead of refresh measurement
reduced the interval from the video request to the acknowledged
write to 61 ms. HPD, D0, four-lane lock, and 60 Hz scanout all
returned in that test. The panel remained visibly dark.

The receiver supports the optional frame CRC test from VESA DP
Link Layer Compliance Standard 1.0, table 3-10. NixOS advanced
the receiver count on a static visible desktop. PureDarwin
also advanced it both before shutdown and after cold wake.
The last cold test sampled counts `1,4,7,9,13` before power-off
and `2,4,7,9,12` after wake. The RGB checksum changed from
`b210/5dd6/e11f` to `30fe/8a44/3d2c` and was stable within
each series. The panel was visibly dark after wake. The test
did not hold an identical known pattern across the transition,
so the checksum difference does not identify pixel corruption.

The fixed-pattern diagnostic reserves a third scanout buffer
outside the desktop's two buffers. It displays the same solid
pattern before and after cold wake. The receiver checksum was
`4b11/2e0a/5c14` before power-off and `9d3b/4d0f/e19c` after
wake. Both checksums were stable as the receiver frame count
advanced. The operator saw the solid color before power-off
and a dark panel after wake. With the source buffer held
constant, the receiver is reporting a different pixel stream
or active-pixel interpretation after wake.

Applying both captured Linux source controls together made
the receiver checksum vary across frames of the fixed pattern.
Restoring the source controls and clearing alternate scrambler
reset only at the sink also produced varying checksums.
Both configurations left the panel dark. The inherited
source and sink settings gave a repeatable checksum after
wake, so the diagnostic retains those settings.

A `pdedpstandbytrace=1` control used the same fixed buffer
and receiver sampling in ordinary standby with the rail on.
Both tested cycles displayed the solid color after wake
and recovered the exact pre-standby checksum
`4b11/2e0a/5c14`. The restored stream register values
also matched the snapshot in both cycles.

Repeating the standby sequence with a rail cycle restored the
same source stream register values and 60 Hz scanout. HPD
returned after 120 ms and the first AUX D0 transaction worked.
The fixed-pattern receiver checksum nevertheless changed from
`4b11/2e0a/5c14` to `9d3b/4d0f/e19c`, and the panel stayed
dark. That reproduces the cold-wake failure without the
experimental analog power-down write or early panel-enable
timing.

The receiver configuration comparison found that DPCD
`0x724`, the PWM bit count, reset from `0x0b` to zero
when the rail cycled. Restoring `0x0b` within the panel's
advertised range made the sampled brightness configuration
match the before-power-off capture. It did not change the
receiver checksum or restore the visible image.

The working NixOS link also used `0x10` for DPCD `0x107`,
where the firmware handoff used zero. A cold test with
`0x10` trained successfully and read back the requested
value. Its fixed-pattern checksum remained `9d3b/4d0f/e19c`,
and the panel stayed dark. The driver preserves the
inherited downspread configuration.

The successful held-master capture performs two training passes
before requesting video. An additional PureDarwin training pass
completed successfully twice. The receiver checksum stayed at
`9d3b/4d0f/e19c` and the image stayed dark. PureDarwin retains
its single training pass.

Two fixed patterns differed only in the green source byte.
Before power-off, the receiver checksum changed from
`4b11/2e0a/5c14` to `4b11/721e/5c14`, affecting only
green. After cold wake the same source change changed all
three receiver checksums, from `9d3b/4d0f/e19c` to
`f303/3476/bc6e`. Both values repeated on a second cycle.
The operator saw both colors before power-off and only
black after wake. The sink responds to framebuffer content
after cold wake, but the mapping from source pixel components
to receiver checksum components has changed.

A dump of every nonzero word in the link block (0xc00 bytes) and
the first stream block (0x400 bytes) gave the same values before
power-off and after cold wake, except the ready status at link
`+0x40`. The sink DPCD at `0x300`, `0x400`, `0x500`, `0x2200`
and `0x2210` also did not change. The sink reports `0x08` at
`0x2210`, so it supports VSC SDP colorimetry.

The firmware writes `0x4021` at link `+0x2c`. The Linux wake capture
writes `0x41` at that offset and reports 18 bpp. The firmware value
sets bit 6 of MISC1, which tells the sink to read the pixel format
from a VSC SDP and not from the stream attributes. A cold test that
wrote `0x21` at `+0x2c` before the video request restored the visible
image. The receiver checksums after wake were `4b11/2e0a/5c14` and
`4b11/721e/5c14` for the two fixed patterns. These are the values
from before power-off. PureDarwin clears the bit when it saves the
stream registers before power-off.

The driver now cuts the panel rail at every power-off and restores
the PWM bit count at wake. The diagnostic boot arguments and the
third scanout buffer were removed after this result.

## PureDarwin attachment

The running tree reports `qcom,adreno-43050c01` and `qcom,adreno` for
`/proc/device-tree/soc@0/gpu@3d00000`. In the current PureDarwin tree,
`pd_msm_fb_register()` runs from the GPU probe, whose match table covers
Adreno 306 and 690. The Yoga display probe needs an attachment path
independent of GPU initialization so that scanout can be tested with a
CPU-filled buffer.

`PDX1E80100Display` attaches to `qcom,x1e80100-mdss` without a boot
argument and does not need the GPU. It requires DPU revision 0x90020000
and the inherited split scanout from the GOP handoff. It then takes
scanout through its own SMMU context bank with two CPU-filled buffers.

Before it uses that context bank, the driver compares the MMU-500 global
IDs, the stream-match and routing words, and the bank configuration with
the inherited state. It rejects a bank that another valid stream-match
entry also selects. The register layout comes from the existing PureDarwin MMU-500
implementation and the X13s observations in `sc8280xp-display.md` section 20.1.
