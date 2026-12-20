// PDQcomIrisSc8280xpPower.cpp - sc8280xp backend: the video clock controller, the power sequence and the firmware image (spec 2, 3, 8)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <IOKit/IOLib.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <libkern/OSByteOrder.h>
#include <kern/clock.h>
#include <sys/vnode.h>
#include <sys/uio.h>
#include <sys/fcntl.h>

#include "PDQcomIrisSc8280xp.h"

// the video clock controller, offsets from 0x0abf0000 (spec 2.1, 2.2, 8)
enum {
	kCcPll0 = 0x42c,                // PLL 0 block: +0x00 mode
	kCcPll0L = 0x430,               // +0x04, [INFER] the integer multiplier
	kCcPll0Out = 0x438,             // +0x0c, 7 while the PLL runs
	kCcPll0On = 0x464,              // +0x38, 1 while the PLL runs
	kCcPll0Frac = 0x46c,            // +0x40
	kCcPll1 = 0x7d0,
	kCcSrcMvs0Cmd = 0xb94,          // the clock source that takes part in decode
	kCcSrcMvs0Cfg = 0xb98,
	kCcSwMvs0c = 0xbf8,             // [INFER] the MVS0C ("venus") power switch
	kCcBrMvs0c = 0xc34,             // the "core" clock's branch, bit 2 its reset
	kCcDivMvs0c = 0xc54,            // read 1 in every capture
	kCcSwMvs0 = 0xd18,              // [INFER] the MVS0 ("vcodec0") power switch
	kCcBrMvs0 = 0xd34,              // the "vcodec0_core" clock's branch
	kCcDivMvs0 = 0xd54,             // read 2 in every capture

	kPllLatch = 1u << 14,           // spec 2.2 step 2: set, wait for bit 13, clear
	kPllLatchAck = 1u << 13,
	kPllLock = 1u << 31,            // spec 2.2 step 7: 0x42c reads 0x80801804 once the PLL is up
	kPllOutput = 1u << 0,
	kSwOff = 1u << 0,               // spec 2.2 step 4: cleared to switch on
	kSwHw = 1u << 1,                // spec 4.4: set after the firmware boots, [INFER] hardware control
	kSwBit11 = 1u << 11,            // spec 2.2 step 4: set once the switch is on
	kSwOn = 1u << 31,
	kBrEnable = 1u << 0,
	kBrReset = 1u << 2,             // spec 2.2 step 5
	kBrOff = 1u << 31,
	kSrcUpdate = 1u << 0,
	kSrcBit1 = 1u << 1,
};

// the codec block's registers the power sequence touches, offsets from 0x0aa00000 (spec 9)
enum {
	kCodecA0168 = 0xa0168,          // 0 at boot and resume, 3 at suspend
	kCodecB0010 = 0xb0010,          // read 0x7f, written back without bits 2 and 3
	kCodecB005c = 0xb005c,          // suspend: write 1, then 0xb0060 reads 0
	kCodecB0060 = 0xb0060,
	kCodecB0088 = 0xb0088,          // written 0
	kCodecE0000 = 0xe0000,          // suspend: write 1, then 0xe0004 reads 1
	kCodecE0004 = 0xe0004,
};

// spec 3: the secure monitor calls, a0 the function and a1 the argument descriptor
enum {
	kScmImageInit = 0x42000201,     // a1 0x82: 9, metadata address
	kScmMemSetup = 0x42000202,      // a1 0x3: 9, region, size
	kScmAuthReset = 0x42000205,     // a1 0x1: 9
	kScmC08 = 0x42000c08,           // a1 0x4: 0, 0x25800000, 0x01000000, 0x24800000, meaning not established
	kScmState = 0x4200010a,         // a1 0x2: state, 0 (spec 7, 8)
	kScmShutdown = 0x42000206,      // a1 0x1: 9, after a firmware failure (spec 6.7.1)
	kPeripheralVideo = 9,
	kScmInterrupted = 1,            // "call again to continue", a0 = 1 with a6 as returned
};

// elf32 fields, from the elf specification. the segment kind in p_flags as pd_msm_a6xx.c's loader has it
enum {
	kPtLoad = 1,
	kEhdrSize = 52,
	kPhdrSize = 32,
	kSegTypeMask = 7u << 24,
	kSegTypeHash = 2u << 24,
};

#define FW_PATH "/Library/Firmware/qcom/sc8280xp/LENOVO/21BX/qcvss8280.mbn"     // spec 1

static void
irisSmc(const uint64_t in[7], uint64_t out[4], uint64_t *out6)
{
	register uint64_t x0 __asm__("x0") = in[0];
	register uint64_t x1 __asm__("x1") = in[1];
	register uint64_t x2 __asm__("x2") = in[2];
	register uint64_t x3 __asm__("x3") = in[3];
	register uint64_t x4 __asm__("x4") = in[4];
	register uint64_t x5 __asm__("x5") = in[5];
	register uint64_t x6 __asm__("x6") = in[6];

	__asm__ volatile ("smc #0" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "+r"(x5), "+r"(x6) : :
	    "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "memory");
	out[0] = x0;
	out[1] = x1;
	out[2] = x2;
	out[3] = x3;
	*out6 = x6;
}

// spec 3: a return of 1 in a0 means interrupted. The observed driver called again with a0 = 1, the
// same a1 to a5 and the a6 the monitor returned, until a0 was no longer 1 (38 times for the image init)
static int64_t
irisScm(uint64_t fn, uint64_t info, uint64_t a, uint64_t b, uint64_t c, uint64_t d, int *resumes)
{
	uint64_t in[7] = { fn, info, a, b, c, d, 0 }, out[4], out6 = 0;

	*resumes = 0;
	irisSmc(in, out, &out6);
	while (out[0] == kScmInterrupted && *resumes < 1000) {
		in[0] = kScmInterrupted;
		in[6] = out6;
		irisSmc(in, out, &out6);
		(*resumes)++;
	}
	return (int64_t)out[0];
}

// spec 2.1, the three clock source blocks: command = read | 2, config = 0, command |= 1, wait for
// bit 0 to clear, command = 0. Spec 2.2 step 8 and spec 8 use the same steps with their own config
bool
IrisSc8280xp::parkSource(uint32_t cmd, uint32_t cfg)
{
	uint32_t v = irisRd(fCc, cmd);

	irisWr(fCc, cmd, v | kSrcBit1);
	irisWr(fCc, cmd + 4, cfg);
	v = irisRd(fCc, cmd);
	irisWr(fCc, cmd, v | kSrcUpdate);
	if (!irisPoll(fCc, cmd, kSrcUpdate, 0, 2000, &v)) {
		say("clock source 0x%03x did not take config 0x%x, command reads 0x%08x", cmd, cfg, v);
		return false;
	}
	irisWr(fCc, cmd, 0);
	return true;
}

// spec 2.2 step 4 (and 10): clear bit 0, wait for bit 31, then set bit 11. On resume bit 11 was
// still set and was not written again (observations/dec.regs.txt)
bool
IrisSc8280xp::switchOn(uint32_t reg, const char *name)
{
	uint32_t v = irisRd(fCc, reg);

	say("  0x0abf0%03x read 0x%08x, writing 0x%08x", reg, v, v & ~kSwOff);
	if (reg == kCcSwMvs0)
		clock_get_uptime(&fTsSwitch);   // spec 7's timing table counts from this write
	irisWr(fCc, reg, v & ~kSwOff);
	if (!irisPoll(fCc, reg, kSwOn, kSwOn, 5000, &v)) {
		say("power switch %s (0x%03x) did not come on, reads 0x%08x (is MMCX up?)", name, reg, v);
		return false;
	}
	if ((v & kSwBit11) == 0)
		irisWr(fCc, reg, v | kSwBit11);
	say("  0x0abf0%03x reads 0x%08x", reg, irisRd(fCc, reg));
	return true;
}

// one PLL block's configuration of spec 2.1, unless it already runs
void
IrisSc8280xp::pllConfig(uint32_t b, uint32_t l, uint32_t frac, uint32_t mode, uint32_t on)
{
	// the capture read 0 from both. a PLL that already runs is not reconfigured under its users
	if ((mode & (kPllOutput | kPllLock)) != 0 || on != 0) {
		say("  PLL at 0x%03x already runs (mode 0x%08x, +0x38 0x%x), its configuration is left alone", b, mode, on);
		return;
	}
	irisWr(fCc, b + 0x04, l);
	irisWr(fCc, b + 0x08, 0x44);
	irisWr(fCc, b + 0x40, frac);
	irisWr(fCc, b + 0x18, 0x20485699);
	irisWr(fCc, b + 0x1c, 0x2261);
	irisWr(fCc, b + 0x20, 0x2a9a699c);
	irisWr(fCc, b + 0x10, 0x805);
	irisWr(fCc, b + 0x2c, 0x01800000);
	irisWr(fCc, b + 0x00, 0x00800000);
	irisWr(fCc, b + 0x38, 0);
	irisWr(fCc, b + 0x00, 0x00800004);
	say("  PLL at 0x%03x configured, mode reads 0x%08x", b, irisRd(fCc, b));
}

// spec 2.0, 2.1, 2.2, 2.3 and 8 as numbered steps, each logged to the report before it is tried: 1 and
// 2 are spec 2.0's two bus clocks, 3 to 9 spec 2.1 (once per boot), 10 to 22 power-up (13 is step 4a
// of spec 2.2), 23 to 33 power-down. powerUp and powerDown below run them in order. Every power-down
// step is skipped unless power-up did its counterpart
bool
IrisSc8280xp::powerStep(uint32_t n)
{
	static const uint32_t switches[4] = { 0xbf8, 0xc98, 0xd18, 0xd98 };
	static const uint32_t sources[3] = { 0xbd4, 0xb94, 0xbb4 };
	uint32_t v, w;

	// spec 2.0: the boot firmware leaves 0x00128004 and 0x00128028 off, and both must run (bit 0 set,
	// bit 31 clear) before the first access to 0x0abf0000 or 0x0aa00000. They are never switched off
	if (n == 1 || n == 2) {
		uint32_t reg = n == 1 ? 0x04 : 0x28;

		v = irisRd(fGcc, reg);
		if ((v & (kBrOff | kBrEnable)) == kBrEnable) {
			say("  0x001280%02x read 0x%08x: already on, not written", reg, v);
			return true;
		}
		say("  0x001280%02x read 0x%08x, writing 0x%08x", reg, v, v | kBrEnable);
		irisWr(fGcc, reg, v | kBrEnable);
		if (!irisPoll(fGcc, reg, kBrOff, 0, 2000, &v)) {
			say("bus clock 0x001280%02x did not start, reads 0x%08x", reg, v);
			return false;
		}
		say("  0x001280%02x reads 0x%08x", reg, v);
		return true;
	}
	// spec 2.2 step 4a (spec 2.11): the pulse on bit 2 of 0x00128010, directly after the MVS0C switch
	// and directly before the 0x0abf0c34 pulse, at the first boot and at every resume. [INFER] the
	// codec's "bus" reset. bit 0 of the same register is step 6's clock enable
	if (n == kStepBusReset) {
		uint32_t a, b, c;

		v = irisRd(fGcc, 0x10);
		irisWr(fGcc, 0x10, v | kBrReset);
		a = irisRd(fGcc, 0x10);
		IODelay(500);
		b = irisRd(fGcc, 0x10);
		irisWr(fGcc, 0x10, v & ~kBrReset);
		c = irisRd(fGcc, 0x10);
		say("  0x00128010 read 0x%08x. with bit 2 set it read 0x%08x, 0x%08x after 0.5 ms. with bit 2 cleared it reads 0x%08x", v, a, b, c);
		return true;
	}
	// the cases below keep the numbers they had before step 4a and spec 2.0's two steps were added
	if (n > kStepBusReset)
		n -= 1;
	if (n > 2)
		n -= 2;
	if (n >= 3 && n <= 7 && fCcInit) {
		say("  spec 2.1 was already done this boot: skipped");
		return true;
	}
	switch (n) {
	// spec 2.1: what the clock controller's own driver did once when it started, in the same order
	case 1:         // the first contact with the video clock controller
		fPll0Mode = irisRd(fCc, kCcPll0);
		say("  0x0abf042c read 0x%08x", fPll0Mode);
		return true;
	case 2:
		fPll0On = irisRd(fCc, kCcPll0On);
		say("  0x0abf0464 read 0x%08x", fPll0On);
		return true;
	case 3:
		pllConfig(kCcPll0, 0x25, 0x8000, fPll0Mode, fPll0On);
		return true;
	case 4:
		v = irisRd(fCc, kCcPll1);
		w = irisRd(fCc, kCcPll1 + 0x38);
		say("  0x0abf07d0 read 0x%08x, 0x0abf0808 read 0x%08x", v, w);
		pllConfig(kCcPll1, 0x2b, 0xc000, v, w);
		return true;
	case 5:
		irisWr(fCc, 0xe58, 1);
		irisWr(fCc, 0xf34, 1);
		return true;
	case 6:
		for (int i = 0; i < 4; i++) {
			v = irisRd(fCc, switches[i]);
			// "left off": written only while the switch is off, as it was in the capture (read 0x00226001)
			if ((v & kSwOff) != 0 && (v & kSwOn) == 0) {
				irisWr(fCc, switches[i], 0x00282001);
				say("  0x0abf0%03x read 0x%08x, written 0x00282001", switches[i], v);
			} else {
				say("  power switch 0x%03x reads 0x%08x, not off: left as found", switches[i], v);
			}
		}
		return true;
	case 7:
		for (int i = 0; i < 3; i++)
			if (!parkSource(sources[i], 0))
				return false;
		fCcInit = true;
		return true;

	// spec 2.2. Step 1 there, the interconnect votes (cpu-cfg 1000 kbit/s, video-mem 15000000 kbit/s),
	// and the MX and MMCX votes of spec 1 cannot be done: PureDarwin has no RPMh path
	// (spec 12 item 10: on the test equipment both domains were on before its driver loaded)
	case 8: {       // spec 2.2 step 2 with spec 2.4's rate. The capture powers up at 1680 MHz, which needs
		        // the highest MMCX level. this driver cannot raise MMCX, so it uses 720 MHz (multiplier
		        // 0x25, fraction 0x8000), the one observed rate a lit display's level covers, and never
		        // raises it (spec 14.8)
		const uint32_t l = 0x25, frac = 0x8000;

		say("  MX, MMCX and the interconnect votes are left as the boot firmware set them (no RPMh path)");
		say("  PLL 0 rate 720 MHz: 0x0abf0430 = 0x%x, 0x0abf046c = 0x%x", l, frac);
		irisWr(fCc, kCcPll0L, l);
		irisWr(fCc, kCcPll0Frac, frac);
		v = irisRd(fCc, kCcPll0);
		irisWr(fCc, kCcPll0, v | kPllLatch);
		if (!irisPoll(fCc, kCcPll0, kPllLatchAck, kPllLatchAck, 2000, &v)) {
			say("PLL 0 did not take its multiplier, mode 0x%08x", v);
			irisWr(fCc, kCcPll0, v & ~kPllLatch);
			return false;
		}
		irisWr(fCc, kCcPll0, v & ~kPllLatch);
		irisPoll(fCc, kCcPll0, kPllLatchAck, 0, 2000, &v);
		IODelay(100);
		say("  0x0abf0430 reads 0x%x, 0x0abf046c reads 0x%x, PLL 0 mode reads 0x%08x", irisRd(fCc, kCcPll0L),
		    irisRd(fCc, kCcPll0Frac), v);
		return true;
	}
	case 9:         // step 3: 840 MHz and 560 MHz are 1680 / 2 and / 3. No divider was written in any
		        // capture, the registers read 1 and 2 throughout: anything else is not a known state
		v = irisRd(fCc, kCcDivMvs0c);
		w = irisRd(fCc, kCcDivMvs0);
		say("  0x0abf0c54 read 0x%x, 0x0abf0d54 read 0x%x", v, w);
		if (v != 1 || w != 2) {
			say("dividers are not the 1 and 2 of every capture: not continuing");
			return false;
		}
		return true;
	case 10:        // step 4
		fSw0c = true;
		return switchOn(kCcSwMvs0c, "MVS0C");
	case 11:        // step 5: the reset pulse
		v = irisRd(fCc, kCcBrMvs0c);
		irisWr(fCc, kCcBrMvs0c, v | kBrReset);
		(void)irisRd(fCc, kCcBrMvs0c);
		IODelay(500);
		irisWr(fCc, kCcBrMvs0c, v & ~kBrReset);
		say("  0x0abf0c34 read 0x%08x, reads 0x%08x after the pulse", v, irisRd(fCc, kCcBrMvs0c));
		return true;
	case 12:        // step 6, GCC_VIDEO_AXI0_CLK: global clock controller 0x00128010 read 0x80000220 and was
		        // written back with bit 0 set. Bit 31 means off, and the boot firmware leaves it off
		fAxi = true;
		v = irisRd(fGcc, 0x10);
		say("  0x00128010 read 0x%08x, writing 0x%08x", v, v | kBrEnable);
		irisWr(fGcc, 0x10, v | kBrEnable);
		if (!irisPoll(fGcc, 0x10, kBrOff, 0, 2000, &v)) {
			say("GCC_VIDEO_AXI0_CLK did not start, 0x00128010 reads 0x%08x", v);
			return false;
		}
		say("  0x00128010 reads 0x%08x", v);
		return true;
	case 13:        // step 7: PLL 0 on
		fPll = true;
		irisWr(fCc, kCcPll0On, 1);
		if (!irisPoll(fCc, kCcPll0, kPllLock, kPllLock, 5000, &v)) {
			say("PLL 0 did not lock, mode 0x%08x", v);
			return false;
		}
		say("  PLL 0 mode 0x%08x after lock%s", v, v != 0x80801804 ? ", the capture read 0x80801804" : "");
		irisWr(fCc, kCcPll0Out, 7);
		v = irisRd(fCc, kCcPll0);
		irisWr(fCc, kCcPll0, v | kPllOutput);
		say("  PLL 0 mode reads 0x%08x", irisRd(fCc, kCcPll0));
		return true;
	case 14:        // step 8: the clock source takes PLL 0
		fSrc = true;
		return parkSource(kCcSrcMvs0Cmd, 0x101);
	case 15:        // step 9: the "core" clock
		fClk0c = true;
		v = irisRd(fCc, kCcBrMvs0c);
		irisWr(fCc, kCcBrMvs0c, v | kBrEnable);
		if (!irisPoll(fCc, kCcBrMvs0c, kBrOff, 0, 2000, &v)) {
			say("the core clock did not start, branch reads 0x%08x", v);
			return false;
		}
		say("  0x0abf0c34 reads 0x%08x", v);
		return true;
	case 16:        // step 10
		fSw0 = true;
		return switchOn(kCcSwMvs0, "MVS0");
	case 17:        // step 11: the "vcodec0_core" clock. its branch read 0x220 while off and 0x221 once on
		fClk0 = true;
		v = irisRd(fCc, kCcBrMvs0);
		irisWr(fCc, kCcBrMvs0, v | kBrEnable);
		if (!irisPoll(fCc, kCcBrMvs0, kBrOff | kBrEnable, kBrEnable, 2000, &v)) {
			say("the vcodec0 clock did not start, branch reads 0x%08x", v);
			return false;
		}
		say("  0x0abf0d34 reads 0x%08x", v);
		return true;
	case 18:        // spec 2.3: the first write to the codec block
		fCodecOn = true;
		irisWr(fCodec, kCodecB0088, 0);
		return true;
	case 19:
		v = irisRd(fCodec, kCodecB0010);
		irisWr(fCodec, kCodecB0010, v & ~0xcu);
		say("  0x0aab0010 read 0x%x, written 0x%x", v, v & ~0xcu);
		return true;

	// spec 8, from the first clock controller write on
	case 20:        // 0x0abf0d18 written without bit 1, which switches it back on under host control
		if (!fSw0)
			break;
		v = irisRd(fCc, kCcSwMvs0);
		say("  0x0abf0d18 read 0x%08x", v);
		if ((v & kSwHw) != 0) {
			irisWr(fCc, kCcSwMvs0, v & ~kSwHw);
			if (!irisPoll(fCc, kCcSwMvs0, kSwOn, kSwOn, 5000, &v))
				say("power down: 0x0abf0d18 reads 0x%08x after bit 1 was cleared", v);
		}
		return true;
	case 21:
		if (!fClk0)
			break;
		v = irisRd(fCc, kCcBrMvs0);
		irisWr(fCc, kCcBrMvs0, v & ~kBrEnable);
		fClk0 = false;
		return true;
	case 22:
		if (!fSw0)
			break;
		v = irisRd(fCc, kCcSwMvs0);
		irisWr(fCc, kCcSwMvs0, v | kSwOff);
		say("  0x0abf0d18 read 0x%08x, reads 0x%08x now", v, irisRd(fCc, kCcSwMvs0));
		fSw0 = false;
		return true;
	case 23:
		if (!fCodecOn)
			break;
		irisWr(fCodec, kCodecA0168, 3);
		return true;
	case 24:
		if (!fCodecOn)
			break;
		irisWr(fCodec, kCodecE0000, 1);
		if (!irisPoll(fCodec, kCodecE0004, 0xffffffff, 1, 100000, &v))
			say("power down: 0x0aae0004 reads 0x%x, not 1", v);
		return true;
	case 25:
		if (!fCodecOn)
			break;
		// spec 8 as corrected in version 2.7: after the write the test equipment read 0x0aab0060 eleven
		// times over 2.1 ms, every read 0, and only then switched the clocks off. The timing is kept
		// whatever the register reads.
		irisWr(fCodec, kCodecB005c, 1);
		{
			uint32_t first = 0;
			bool same = true;

			for (int i = 0; i < 11; i++) {
				v = irisRd(fCodec, kCodecB0060);
				if (i == 0)
					first = v;
				else if (v != first) {
					say("  0x0aab0060 read %d of 11: 0x%x (the first read 0x%x)", i + 1, v, first);
					same = false;
				}
				IODelay(210);
			}
			if (same)
				say("  0x0aab0060 read 0x%x eleven times over 2.3 ms", first);
		}
		fCodecOn = false;
		return true;
	case 26:
		if (!fClk0c)
			break;
		v = irisRd(fCc, kCcBrMvs0c);
		irisWr(fCc, kCcBrMvs0c, v & ~kBrEnable);
		fClk0c = false;
		return true;
	case 27:
		if (!fSrc)
			break;
		parkSource(kCcSrcMvs0Cmd, 0);
		fSrc = false;
		return true;
	case 28:
		if (!fPll)
			break;
		v = irisRd(fCc, kCcPll0);
		irisWr(fCc, kCcPll0, v & ~kPllOutput);
		irisWr(fCc, kCcPll0Out, 0);
		irisWr(fCc, kCcPll0On, 0);
		fPll = false;
		return true;
	case 29:        // spec 8: 0x00128010 read 0x00000221, written 0x00000220
		if (!fAxi)
			break;
		v = irisRd(fGcc, 0x10);
		irisWr(fGcc, 0x10, v & ~kBrEnable);
		say("  0x00128010 read 0x%08x, reads 0x%08x now", v, irisRd(fGcc, 0x10));
		fAxi = false;
		return true;
	case 30:
		if (!fSw0c)
			break;
		v = irisRd(fCc, kCcSwMvs0c);
		irisWr(fCc, kCcSwMvs0c, v | kSwOff);
		say("  0x0abf0bf8 read 0x%08x, reads 0x%08x now", v, irisRd(fCc, kCcSwMvs0c));
		fSw0c = false;
		return true;
	default:
		say("no such step");
		return false;
	}
	say("  skipped: its power-up step has not run");
	return true;
}

// spec 2.0, spec 2.1 once per boot, then spec 2.2 and 2.3, in order
bool
IrisSc8280xp::powerUp(void)
{
	for (uint32_t n = kStepBusFirst; n <= kStepUpLast; n++) {
		if (fCcInit && n >= kStepInitFirst && n <= kStepInitLast)
			continue;
		say("power: step %u", n);
		if (!powerStep(n))
			return false;
	}
	say("power: up");
	return true;
}

// spec 8's register half. This also undoes a power-up that stopped half way
void
IrisSc8280xp::powerDown(void)
{
	if (fCc == NULL)
		return;
	for (uint32_t n = kStepDownFirst; n <= kStepDownLast; n++)
		if (fSw0 || fClk0 || fCodecOn || fClk0c || fSrc || fPll || fAxi || fSw0c)
			powerStep(n);
	say("power: down");
}

// spec 7 and 8: secure call 0x4200010a with 1, 0 on resume and 0, 0 on suspend
int64_t
IrisSc8280xp::firmwareStateCall(uint32_t state)
{
	int n;
	int64_t r = irisScm(kScmState, 0x2, state, 0, 0, 0, &n);

	if (r == 0)
		fFwActive = state != 0;
	return r;
}

// spec 6.7.1: what the test equipment did 11 ms after the failure event, before the register half of
// the power-down. [INFER] the counterpart of 0x42000205: peripheral 9 back in reset. Afterwards the
// image is loaded as at a first boot
bool
IrisSc8280xp::firmwareShutdown(void)
{
	int n = 0;
	int64_t r = irisScm(kScmShutdown, 0x1, kPeripheralVideo, 0, 0, 0, &n);

	say("firmware: 0x42000206(9) returned %lld after %d continuations", r, n);
	fFwActive = false;
	fFwLoaded = false;
	fFwInit = false;
	fFwBooted = false;
	return r == 0;
}

bool
IrisSc8280xp::firmwareState(uint32_t state)
{
	int64_t r = firmwareStateCall(state);

	say("secure call 0x4200010a(%u, 0) returned %lld", state, r);
	return r == 0;
}

bool
IrisSc8280xp::readFirmwareFile(uint8_t **data, uint32_t *size)
{
	vfs_context_t ctx = vfs_context_create(NULL);
	vnode_t vp = NULLVP;
	int err = vnode_open(FW_PATH, FREAD, 0, 0, &vp, ctx);

	if (err != 0) {
		say("%s: error %d", FW_PATH, err);
		vfs_context_rele(ctx);
		return false;
	}

	struct vnode_attr va;
	uint64_t len = 0;
	VATTR_INIT(&va);
	VATTR_WANTED(&va, va_data_size);
	if (vnode_getattr(vp, &va, ctx) == 0)
		len = va.va_data_size;
	if (len < kEhdrSize || len > 16 * 1024 * 1024) {
		say("%s: unexpected size %llu", FW_PATH, len);
		vnode_close(vp, FREAD, ctx);
		vfs_context_rele(ctx);
		return false;
	}

	uint8_t *buf = (uint8_t *)IOMallocData((vm_size_t)len);
	if (buf == NULL) {
		vnode_close(vp, FREAD, ctx);
		vfs_context_rele(ctx);
		return false;
	}
	uio_t uio = uio_create(1, 0, UIO_SYSSPACE, UIO_READ);
	uio_addiov(uio, CAST_USER_ADDR_T(buf), (user_size_t)len);
	err = VNOP_READ(vp, uio, 0, ctx);
	if (err == 0 && uio_resid(uio) != 0)
		err = EIO;
	uio_free(uio);
	vnode_close(vp, FREAD, ctx);
	vfs_context_rele(ctx);
	if (err != 0) {
		IOFreeData(buf, (vm_size_t)len);
		say("%s: read error %d", FW_PATH, err);
		return false;
	}
	*data = buf;
	*size = (uint32_t)len;
	return true;
}

void
IrisSc8280xp::fwFree(void)
{
	if (fFwData != NULL)
		IOFreeData(fFwData, fFwDataSize);
	fFwData = NULL;
	fFwDataSize = 0;
}

// spec 3, once per boot and again after a restart (spec 6.7.1), in four parts, each logged before its
// secure call is made: 0 the file and image init, 1 the segment copy and memory setup, 2 authenticate and release,
// 3 the call 0x42000c08. The metadata is laid out as the tree's loader for this SoC's GPU image has
// it (pd_msm_a6xx.c, a6xx_zap): program header 0's bytes (the elf and program headers), then the
// hash segment. Loadable segments go into the reserved region at paddr - lowest paddr
bool
IrisSc8280xp::fwStage(uint32_t part)
{
	const uint8_t *fw = fFwData;
	bool ok = false;
	int n = 0;
	int64_t r;

	if (part == 0) {
		IOBufferMemoryDescriptor *meta = NULL;

		fwFree();
		if (!readFirmwareFile(&fFwData, &fFwDataSize))
			return false;
		fw = fFwData;
		uint32_t fwSize = fFwDataSize;
		uint32_t phoff = OSReadLittleInt32(fw, 28);
		uint16_t phentsize = OSReadLittleInt16(fw, 42), phnum = OSReadLittleInt16(fw, 44);
		uint64_t minpa = ~0ull, maxpa = 0;
		int hash = 0;

		if (memcmp(fw, "\177ELF\001\001", 6) != 0 || phentsize != kPhdrSize || phnum < 2 ||
		    (uint64_t)phoff + (uint64_t)phnum * kPhdrSize > fwSize) {
			say("firmware: not a 32-bit little-endian elf");
			goto out;
		}
		for (uint16_t i = 0; i < phnum; i++) {
			const uint8_t *ph = fw + phoff + i * kPhdrSize;
			uint32_t type = OSReadLittleInt32(ph, 0), off = OSReadLittleInt32(ph, 4), pa = OSReadLittleInt32(ph, 12);
			uint32_t filesz = OSReadLittleInt32(ph, 16), memsz = OSReadLittleInt32(ph, 20), flags = OSReadLittleInt32(ph, 24);

			if ((uint64_t)off + filesz > fwSize || (type == kPtLoad && filesz > memsz)) {
				say("firmware: segment %u lies outside the file", i);
				goto out;
			}
			if ((flags & kSegTypeMask) == kSegTypeHash) {
				if (hash == 0 && i > 0)
					hash = i;
				continue;
			}
			if (type != kPtLoad || memsz == 0)
				continue;
			if (pa < minpa)
				minpa = pa;
			if ((uint64_t)pa + memsz > maxpa)
				maxpa = (uint64_t)pa + memsz;
		}
		if (hash == 0 || maxpa == 0 || maxpa - minpa > fFwSize) {
			say("firmware: hash segment %d, extent 0x%llx, reserved region 0x%llx", hash, maxpa - minpa, fFwSize);
			goto out;
		}
		fFwPhoff = phoff;
		fFwPhnum = phnum;
		fFwMinPa = minpa;

		{
			const uint8_t *ph0 = fw + phoff, *phh = fw + phoff + hash * kPhdrSize;
			uint32_t hdrOff = OSReadLittleInt32(ph0, 4), hdrSize = OSReadLittleInt32(ph0, 16);
			uint32_t hashOff = OSReadLittleInt32(phh, 4), hashSize = OSReadLittleInt32(phh, 16);
			vm_size_t metaSize = round_page(hdrSize + hashSize);

			meta = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
			    kIODirectionInOut | kIOMemoryPhysicallyContiguous, metaSize, 0x0000ffffffffc000ULL);
			if (meta == NULL || meta->prepare() != kIOReturnSuccess) {
				say("firmware: no memory for the metadata");
				OSSafeReleaseNULL(meta);
				goto out;
			}
			uint8_t *md = (uint8_t *)meta->getBytesNoCopy();
			uint64_t mdPhys = meta->getPhysicalSegment(0, NULL, kIOMemoryMapperNone);
			bzero(md, metaSize);
			memcpy(md, fw + hdrOff, hdrSize);
			memcpy(md + hdrSize, fw + hashOff, hashSize);
			// the secure world reads it from memory, not from this cpu's cache
			for (uintptr_t p = (uintptr_t)md & ~63ul; p < (uintptr_t)md + metaSize; p += 64)
				__asm__ volatile ("dc cvac, %0" : : "r"(p) : "memory");
			__asm__ volatile ("dsb sy" ::: "memory");

			say("firmware: image init, metadata %u bytes at 0x%llx", hdrSize + hashSize, mdPhys);
			r = irisScm(kScmImageInit, 0x82, kPeripheralVideo, mdPhys, 0, 0, &n);
			say("firmware: 0x42000201 returned %lld after %d continuations", r, n);
			if (r == 0)
				fFwInit = true;
			meta->complete();
			meta->release();
			ok = r == 0;
		}
	} else if (fw == NULL) {
		say("firmware: the image init part has not run");
		return false;
	} else if (part == 1) {
		// spec 3: "between the first and second call the loader copies the image segments into the
		// reserved region". The region is device memory to xnu, so single-byte stores, as a6xx_zap does
		IOMemoryDescriptor *regionDesc = IOMemoryDescriptor::withPhysicalAddress((IOPhysicalAddress)fFwPhys,
		    (IOByteCount)fFwSize, kIODirectionInOut);
		IOMemoryMap *regionMap = regionDesc != NULL ? regionDesc->createMappingInTask(kernel_task, 0,
		    kIOMapAnywhere | kIOMapInhibitCache) : NULL;

		if (regionMap == NULL) {
			say("firmware: cannot map the reserved region 0x%llx", fFwPhys);
			OSSafeReleaseNULL(regionDesc);
			goto out;
		}
		volatile uint8_t *region = (volatile uint8_t *)regionMap->getVirtualAddress();
		for (uint16_t i = 0; i < fFwPhnum; i++) {
			const uint8_t *ph = fw + fFwPhoff + i * kPhdrSize;
			uint32_t type = OSReadLittleInt32(ph, 0), off = OSReadLittleInt32(ph, 4), pa = OSReadLittleInt32(ph, 12);
			uint32_t filesz = OSReadLittleInt32(ph, 16), memsz = OSReadLittleInt32(ph, 20), flags = OSReadLittleInt32(ph, 24);

			if ((flags & kSegTypeMask) == kSegTypeHash || type != kPtLoad || memsz == 0)
				continue;
			volatile uint8_t *dst = region + (pa - fFwMinPa);
			for (uint32_t j = 0; j < memsz; j++)
				dst[j] = j < filesz ? fw[off + j] : 0;
		}
		__asm__ volatile ("dsb sy" ::: "memory");
		regionMap->release();
		regionDesc->release();
		say("firmware: segments copied to 0x%llx", fFwPhys);

		r = irisScm(kScmMemSetup, 0x3, kPeripheralVideo, fFwPhys, fFwSize, 0, &n);
		say("firmware: 0x42000202 (0x%llx, 0x%llx) returned %lld", fFwPhys, fFwSize, r);
		ok = r == 0;
	} else if (part == 2) {
		r = irisScm(kScmAuthReset, 0x1, kPeripheralVideo, 0, 0, 0, &n);
		say("firmware: 0x42000205 returned %lld after %d continuations", r, n);
		ok = r == 0;
		if (ok) {
			// the image is released: from here on power-down tells the monitor (spec 8)
			fFwLoaded = true;
			fFwActive = true;
		}
	} else {
		// spec 3: made once per boot after the image is released, the same four arguments in both boots
		// observed. What they mean is not established (spec 12 item 3), so they are passed as seen
		r = irisScm(kScmC08, 0x4, 0, 0x25800000, 0x01000000, 0x24800000, &n);
		say("firmware: 0x42000c08 returned %lld", r);
		fwFree();
		return r == 0;
	}

out:
	if (!ok)
		fwFree();
	return ok;
}
