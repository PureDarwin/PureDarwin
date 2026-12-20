#include "RavynHDAudio.h"
#include "RavynHDAudioEngine.h"

#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/audio/IOAudioDefines.h>
#include <IOKit/audio/IOAudioLevelControl.h>
#include <IOKit/audio/IOAudioToggleControl.h>
#include <IOKit/audio/IOAudioTypes.h>

#define super IOAudioDevice
OSDefineMetaClassAndStructors(RavynHDAudio, IOAudioDevice);

// ---------------------------------------------------------------------
// HDA controller register offsets (Intel HD Audio spec, byte offsets from
// BAR0). Matches the layout Linux's sound/pci/hda/hda_controller.h
// (AZX_REG_*) uses; written from public spec knowledge, not derived from
// any Apple/Linux source.
// ---------------------------------------------------------------------
#define HDA_GCAP        0x00   // 16-bit RO: [15:12]=OSS [11:8]=ISS [7:3]=BSS [2:1]=NSDO [0]=64OK
#define HDA_VMIN        0x02
#define HDA_VMAJ        0x03
#define HDA_GCTL        0x08   // 32-bit: bit0=CRST
#define HDA_WAKEEN      0x0C
#define HDA_STATESTS    0x0E   // 16-bit RWC: bit per codec address present
#define HDA_INTCTL      0x20   // 32-bit: bit31=GIE bit30=CIE
#define HDA_INTSTS      0x24
#define HDA_CORBLBASE   0x40
#define HDA_CORBUBASE   0x44
#define HDA_CORBWP      0x48   // 16-bit
#define HDA_CORBRP      0x4A   // 16-bit, bit15=reset
#define HDA_CORBCTL     0x4C   // 8-bit: bit0=CMEIE bit1=CORBRUN (HDA spec 3.3.22)
#define HDA_CORBSTS     0x4D
#define HDA_CORBSIZE    0x4E   // 8-bit: [1:0]=size select
#define HDA_RIRBLBASE   0x50
#define HDA_RIRBUBASE   0x54
#define HDA_RIRBWP      0x58   // 16-bit, write bit15=1 to reset
#define HDA_RINTCNT     0x5A   // 16-bit: N responses before an interrupt
#define HDA_RINTCNT     0x5A
#define HDA_RIRBCTL     0x5C   // 8-bit: bit0=RINTCTL bit1=RIRBDMAEN
#define HDA_RIRBSTS     0x5D
#define HDA_RIRBSIZE    0x5E
#define HDA_SD_BASE     0x80
#define HDA_SD_SIZE     0x20

// Per-stream-descriptor offsets (relative to HDA_SD_BASE + n*HDA_SD_SIZE)
#define SD_CTL_STS      0x00   // 32-bit: [23:0]=CTL [31:24]=STS
#define SD_LPIB         0x04
#define SD_CBL          0x08
#define SD_LVI          0x0C   // 16-bit
#define SD_FIFOS        0x10   // 16-bit
#define SD_FORMAT       0x12   // 16-bit
#define SD_BDPL         0x18
#define SD_BDPU         0x1C

#define SD_CTL_SRST     (1u << 0)
#define SD_CTL_RUN      (1u << 1)
#define SD_CTL_IOCE     (1u << 2)
#define SD_CTL_STRM_SHIFT 20

// Codec verbs (see Intel HDA spec section 7.3). 12-bit-ID verbs carry an
// 8-bit payload in the low byte; 4-bit-ID verbs carry a 16-bit payload.
#define VERB_GET_PARAM              0xF00
#define VERB_SET_CONNECT_SELECT     0x701
#define VERB_SET_CHANNEL_STREAMID   0x706
#define VERB_SET_PIN_WIDGET_CTL     0x707
#define VERB_SET_POWER_STATE        0x705
#define VERB_SET_EAPD_BTL           0x70C
#define VERB_SET_STREAM_FORMAT_ID4  0x2   // 4-bit form: (0x2<<16)|format16
#define VERB_SET_AMP_GAIN_MUTE_ID4  0x3   // 4-bit form: (0x3<<16)|payload16

#define VERB_GET_CONFIG_DEFAULT     0xF1C
#define VERB_GET_CONNECT_SELECT     0xF01
#define VERB_GET_POWER_STATE        0xF05
#define VERB_GET_PIN_WIDGET_CTL     0xF07
#define VERB_GET_EAPD_BTL           0xF0C
#define VERB_GET_GPIO_DATA          0xF15
#define VERB_SET_GPIO_DATA          0x715
#define VERB_GET_GPIO_ENABLE        0xF16
#define VERB_SET_GPIO_ENABLE        0x716
#define VERB_GET_GPIO_DIR           0xF17
#define VERB_SET_GPIO_DIR           0x717
#define VERB_GET_SUBSYSTEM_ID       0xF20
#define VERB_GET_AMP_GAIN_MUTE_ID4  0xB   // 4-bit form: 15 output, 13 left, 3:0 the input index
#define PARAM_SUPP_POWER_STATES 0x0F
#define PARAM_GPIO_COUNT       0x11
#define AW_TYPE_MIXER    0x2
#define AW_TYPE_SELECTOR 0x3
#define VERB_GET_CONNECT_LIST       0xF02
#define VERB_GET_PIN_SENSE          0xF09
#define VERB_SET_PIN_SENSE          0x709
#define VERB_SET_UNSOLICITED        0x708
#define PARAM_CONN_LIST_LEN    0x0E
#define PARAM_NODE_COUNT       0x04
#define PARAM_FUNCTION_GROUP   0x05
#define PARAM_AUDIO_WIDGET_CAP 0x09
#define PARAM_PIN_CAP          0x0C
#define PARAM_IN_AMP_CAP       0x0D
#define PARAM_OUT_AMP_CAP      0x12

#define AW_TYPE_OUTPUT   0x0   // DAC
#define AW_TYPE_INPUT    0x1   // ADC
#define AW_TYPE_PIN      0x4   // Pin Complex

extern "C" boolean_t PE_parse_boot_argn(const char *arg_string, void *arg_ptr, int max_arg);

// hda_debug=1 logs every widget of the codec it uses (dumpCodec), hda_gpio=<mask> drives those afg gpios high as
// outputs, for a board whose speaker amplifier hangs off a codec gpio instead of a pin's eapd
static uint32_t gHdaDebug;
static uint32_t gHdaGpio;
static uint32_t gHdaHeadroom = 6;

// widget caps bit 9 (hda 7.3.4.6): a digital converter or pin, the hdmi and display port functions of a gpu
// or a chipset display codec. Pin caps bit 7 is hdmi, bit 24 display port (hda 7.3.4.9). This driver plays
// analog pcm only, so it never picks one of those as its output
static inline bool isDigitalWidget(uint32_t caps) { return (caps >> 9) & 1; }
static inline bool isDigitalPin(uint32_t caps, uint32_t pincap)
{
    return isDigitalWidget(caps) || (pincap & ((1u << 7) | (1u << 24)));
}

// 48000 Hz / 16-bit / stereo. Format field encoding (16-bit):
//   bit14: base (0=48kHz, 1=44.1kHz)
//   bits[13:11]: multiplier, bits[10:8]: divisor (000 = x1/rn1)
//   bits[6:4]: bits per sample (001=16-bit)
//   bits[3:0]: number of channels - 1
#define HDA_FORMAT_48K_16BIT_STEREO  0x0011

bool RavynHDAudio::init(OSDictionary *properties)
{
    if (!super::init(properties))
        return false;
    fPCIDevice = 0;
    fRegMap = 0;
    fRegDesc = 0;
    fRegs = 0;
    fCorbBuf = fRirbBuf = fBdlBuf = fPcmBuf = 0;
    fCorb = 0;
    fRirb = 0;
    fCorbWp = 0;
    fRirbRp = 0;
    fPcmVirt = 0;
    fPcmPhys = 0;
    fOutStreamIndex = 0;
    fEngine = 0;
    fCodecAddr = 0;
    fDacNid = 0;
    fDacAmpCaps = 0;
    fGain = 0;
    fMuted = false;
    fSpkPin = fHpPin = 0;
    fHpPresent = -1;
    fJackTimer = 0;
    return true;
}

void RavynHDAudio::free()
{
    super::free();
}

IOService *RavynHDAudio::probe(IOService *provider, SInt32 *score)
{
    IOPCIDevice *pci = OSDynamicCast(IOPCIDevice, provider);
    if (!pci)
        return NULL;

    uint16_t vendor = pci->configRead16(kIOPCIConfigVendorID);
    uint16_t device = pci->configRead16(kIOPCIConfigDeviceID);

    // QEMU's "-device intel-hda" (ICH6, 8086:2668) and "-device
    // ich9-intel-hda" (8086:293e). Also match by class code (Multimedia,
    // HD Audio Controller = 0x040300) so real Intel HDA silicon works too.
    bool knownId = (vendor == 0x8086 && (device == 0x2668 || device == 0x293E));
    uint32_t classCode = pci->configRead32(kIOPCIConfigRevisionID) >> 8;
    bool classMatch = (classCode == 0x040300);

    if (!knownId && !classMatch)
        return NULL;

    if (score)
        *score = 5000;
    return this;
}

uint32_t RavynHDAudio::sendVerb(uint8_t codecAddr, uint16_t nid, uint32_t verb, uint32_t payload)
{
    uint32_t cmd;
    if (verb <= 0xF)
        cmd = ((uint32_t)codecAddr << 28) | ((uint32_t)nid << 20) | (verb << 16) | (payload & 0xFFFF);
    else
        cmd = ((uint32_t)codecAddr << 28) | ((uint32_t)nid << 20) | ((verb & 0xFFF) << 8) | (payload & 0xFF);

    // Write the verb into the next CORB slot and advance CORBWP to kick
    // off the DMA fetch.
    fCorbWp = (fCorbWp + 1) % kHDACorbEntries;
    fCorb[fCorbWp] = cmd;
    wreg16(HDA_CORBWP, fCorbWp);

    // Poll RIRBWP for a new response. This is a simple synchronous
    // command interface (one outstanding verb at a time) - fine for
    // one-time enumeration/setup, not meant for a hot audio path.
    // Unsolicited responses (a jack event, say) arrive in the same ring, flagged by bit 4 of the upper
    // word (hda 4.4.2.1), and a codec another OS set up may still send them: skip them, the reply is next.
    uint16_t rirbWp;
    uint64_t entry = 0;
    int spins = 0;
    for (;;) {
        do {
            rirbWp = reg16(HDA_RIRBWP) & 0xFF;
            if (rirbWp != fRirbRp)
                break;
            IODelay(50);
        } while (++spins < 20000);
        if (rirbWp == fRirbRp)
            break;
        fRirbRp = (fRirbRp + 1) % kHDARirbEntries;
        entry = fRirb[fRirbRp];
        // RIRBSTS.RINTFL (RW1C): on QEMU this resets the response counter RINTCNT gates CORB
        // processing on (see setupCorbRirb()), else CORB fetching stops after one response
        wreg8(HDA_RIRBSTS, 0x01);
        if (!((entry >> 32) & 0x10))
            return (uint32_t)(entry & 0xFFFFFFFFu);
    }

    IOLog("RavynHDAudio: sendVerb timeout cmd=0x%08x CORBRP=0x%04x CORBWP=0x%04x "
          "RIRBWP=0x%04x CORBCTL=0x%02x RIRBCTL=0x%02x CORBSTS=0x%02x RIRBSTS=0x%02x\n",
          cmd, reg16(HDA_CORBRP), reg16(HDA_CORBWP), reg16(HDA_RIRBWP),
          reg8(HDA_CORBCTL), reg8(HDA_RIRBCTL), reg8(HDA_CORBSTS), reg8(HDA_RIRBSTS));
    return 0;   // timed out; caller should treat 0 as "unknown"
}

bool RavynHDAudio::resetController()
{
    // GCTL.CRST: write 0 then 1 to force a full controller reset, then
    // wait for the bit to read back as 1 (out of reset).
    uint32_t gctl = reg32(HDA_GCTL);
    wreg32(HDA_GCTL, gctl & ~1u);
    IODelay(1000);
    wreg32(HDA_GCTL, gctl | 1u);

    int spins = 0;
    while (!(reg32(HDA_GCTL) & 1u) && spins < 1000) {
        IODelay(100);
        spins++;
    }
    if (!(reg32(HDA_GCTL) & 1u)) {
        IOLog("RavynHDAudio: controller reset timed out\n");
        return false;
    }

    // Give codecs time to report presence in STATESTS after reset.
    IOSleep(1);
    return true;
}

bool RavynHDAudio::setupCorbRirb()
{
    // Stop any running CORB/RIRB DMA before reprogramming.
    wreg8(HDA_CORBCTL, 0);
    wreg8(HDA_RIRBCTL, 0);

    fCorbBuf = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIODirectionInOut | kIOMemoryPhysicallyContiguous,
        kHDACorbEntries * sizeof(uint32_t), 0xFFFFFFFFull);
    fRirbBuf = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIODirectionInOut | kIOMemoryPhysicallyContiguous,
        kHDARirbEntries * sizeof(uint64_t), 0xFFFFFFFFull);
    if (!fCorbBuf || !fRirbBuf)
        return false;
    fCorbBuf->prepare();
    fRirbBuf->prepare();
    fCorb = (volatile uint32_t *)fCorbBuf->getBytesNoCopy();
    fRirb = (volatile uint64_t *)fRirbBuf->getBytesNoCopy();
    bzero((void *)fCorb, kHDACorbEntries * sizeof(uint32_t));
    bzero((void *)fRirb, kHDARirbEntries * sizeof(uint64_t));

    uint64_t corbPhys = fCorbBuf->getPhysicalAddress();
    uint64_t rirbPhys = fRirbBuf->getPhysicalAddress();

    wreg32(HDA_CORBLBASE, (uint32_t)(corbPhys & 0xFFFFFFFFu));
    wreg32(HDA_CORBUBASE, (uint32_t)(corbPhys >> 32));
    wreg32(HDA_RIRBLBASE, (uint32_t)(rirbPhys & 0xFFFFFFFFu));
    wreg32(HDA_RIRBUBASE, (uint32_t)(rirbPhys >> 32));

    // Size select 0x02: 256 entries, the tier every controller we target
    // supports. The controller wraps CORBRP and RIRBWP at 256, so both
    // rings are that long (kHDACorbEntries/kHDARirbEntries): a shorter ring
    // has the controller fetch verbs from, and write responses to, the
    // memory after the buffer once our pointer wraps.
    wreg8(HDA_CORBSIZE, 0x02);
    wreg8(HDA_RIRBSIZE, 0x02);

    wreg16(HDA_CORBRP, 0x8000);   // reset read pointer
    int spins = 0;
    while (!(reg16(HDA_CORBRP) & 0x8000) && spins++ < 1000) IODelay(10);
    wreg16(HDA_CORBRP, 0);
    fCorbWp = 0;
    wreg16(HDA_CORBWP, 0);

    wreg16(HDA_RIRBWP, 0x8000);   // reset write pointer
    fRirbRp = 0;

    // QEMU's intel-hda emulation (hw/audio/intel-hda.c, intel_hda_corb_run())
    // refuses to fetch ANY command from the CORB - even with CORBRUN set -
    // once its internal response counter reaches RINTCNT (both reset to 0,
    // so 0 == 0 blocks everything until this is set at least once). Set it
    // to 1: since sendVerb() only ever has one command outstanding at a
    // time, and clears RIRBSTS (which resets that internal counter back to
    // 0 in QEMU) after every response, this keeps the DMA engine
    // unblocked indefinitely rather than only for the first RINTCNT verbs.
    wreg16(HDA_RINTCNT, 1);

    // RIRBDMAEN (bit1) + RINTCTL (bit0). We don't wire up an actual
    // interrupt handler (still polling RIRBWP), but QEMU's emulation
    // (hw/audio/intel-hda.c intel_hda_response()) only ever sets
    // RIRBSTS.RINTFL when RINTCTL is enabled - and clearing that bit is
    // what resets its internal response counter that RINTCNT gates CORB
    // processing on. Without RINTCTL set here, our RIRBSTS-clear in
    // sendVerb() is clearing a bit that was never set, so the counter
    // reset never happens and every command after the first (when
    // RINTCNT=1) stalls forever.
    wreg8(HDA_RIRBCTL, 0x03);
    wreg8(HDA_CORBCTL, 0x02);     // CORBRUN (bit1), no interrupts

    IOLog("RavynHDAudio: CORB/RIRB setup: CORBSIZE=0x%02x RIRBSIZE=0x%02x "
          "CORBCTL=0x%02x RIRBCTL=0x%02x CORBRP=0x%04x CORBWP=0x%04x RIRBWP=0x%04x "
          "CORBLBASE=0x%08x RIRBLBASE=0x%08x GCTL=0x%08x INTCTL=0x%08x\n",
          reg8(HDA_CORBSIZE), reg8(HDA_RIRBSIZE),
          reg8(HDA_CORBCTL), reg8(HDA_RIRBCTL),
          reg16(HDA_CORBRP), reg16(HDA_CORBWP), reg16(HDA_RIRBWP),
          reg32(HDA_CORBLBASE), reg32(HDA_RIRBLBASE),
          reg32(HDA_GCTL), reg32(HDA_INTCTL));

    return true;
}

// unmute a widget's output amp at its 0 dB step, gain 0 is the bottom step and silent
void RavynHDAudio::unmuteOutAmp(uint8_t codecAddr, uint16_t nid, uint16_t afgNid)
{
    uint32_t caps = sendVerb(codecAddr, nid, VERB_GET_PARAM, PARAM_AUDIO_WIDGET_CAP);

    // no amp to set, and qemu forwards the verb to the dac's stream, muting it again
    if (!(caps & (1u << 2)))
        return;

    // the widget's own amp caps count only with amp param override, else the afg's
    uint32_t amp = sendVerb(codecAddr, (caps & (1u << 3)) ? nid : afgNid,
                            VERB_GET_PARAM, PARAM_OUT_AMP_CAP);
    uint32_t offset = amp & 0x7F;
    uint32_t steps = (amp >> 8) & 0x7F;
    if (offset > steps)
        offset = steps;

    sendVerb(codecAddr, nid, VERB_SET_AMP_GAIN_MUTE_ID4, 0xB000 | offset);
    if (nid == fDacNid) {
        fDacAmpCaps = amp;
        fGain = (SInt32)offset;
    }
}

// both channels of the dac's output amp: bit 15 output, 13 and 12 left and right, 7 mute, 6:0 the step
void RavynHDAudio::setDacAmp()
{
    if (!fDacNid || !fDacAmpCaps)
        return;
    sendVerb(fCodecAddr, fDacNid, VERB_SET_AMP_GAIN_MUTE_ID4, 0xB000 | (fMuted ? 0x80 : 0) | (fGain & 0x7F));
}

// the top of the volume control: the 0 dB step less hda_headroom dB (6 by default), laptop speakers
// clip with the whole path at 0 dB and a full scale signal, hda_headroom=0 gives the full range back
static SInt32 dacMaxStep(uint32_t caps)
{
    SInt32 offset = caps & 0x7F;
    SInt32 steps = (caps >> 8) & 0x7F;
    SInt32 quarterDB = ((caps >> 16) & 0x7F) + 1;
    SInt32 maxStep = (offset > 0 && offset < steps) ? offset : steps;
    SInt32 cut = (gHdaHeadroom * 4 + quarterDB / 2) / quarterDB;

    if (cut > maxStep / 2)
        cut = maxStep / 2;
    return maxStep - cut;
}

IOReturn RavynHDAudio::volumeChanged(OSObject *target, IOAudioControl *control, SInt32 oldValue, SInt32 newValue)
{
    RavynHDAudio *self = OSDynamicCast(RavynHDAudio, target);

    if (!self)
        return kIOReturnBadArgument;
    SInt32 maxStep = dacMaxStep(self->fDacAmpCaps);
    if (newValue < 0)
        newValue = 0;
    else if (newValue > maxStep)
        newValue = maxStep;
    self->fGain = newValue;
    self->setDacAmp();
    return kIOReturnSuccess;
}

IOReturn RavynHDAudio::muteChanged(OSObject *target, IOAudioControl *control, SInt32 oldValue, SInt32 newValue)
{
    RavynHDAudio *self = OSDynamicCast(RavynHDAudio, target);

    if (!self)
        return kIOReturnBadArgument;
    self->fMuted = newValue != 0;
    self->setDacAmp();
    return kIOReturnSuccess;
}

// amp caps (HDA spec 7.3.4.10): 6:0 the 0 dB step, 14:8 the last step, 22:16 the step size in 0.25 dB less one, 31 mute
void RavynHDAudio::addControls(IOAudioEngine *engine)
{
    if (!fDacAmpCaps)
        return;

    SInt32 offset = fDacAmpCaps & 0x7F;
    SInt32 steps = (fDacAmpCaps >> 8) & 0x7F;
    SInt32 quarterDB = ((fDacAmpCaps >> 16) & 0x7F) + 1;

    SInt32 maxStep = dacMaxStep(fDacAmpCaps);
    if (fGain > maxStep) {
        fGain = maxStep;
        setDacAmp();
    }
    if (maxStep > 0) {
        IOFixed minDB = -(offset * quarterDB) << 14;
        IOFixed maxDB = ((maxStep - offset) * quarterDB) << 14;
        IOAudioLevelControl *volume = IOAudioLevelControl::createVolumeControl(fGain, 0, maxStep, minDB, maxDB,
            kIOAudioControlChannelIDAll, kIOAudioControlChannelNameAll, 0, kIOAudioControlUsageOutput);

        if (volume) {
            volume->setValueChangeHandler(volumeChanged, this);
            engine->addDefaultAudioControl(volume);
            volume->release();
        }
    }
    if (fDacAmpCaps & (1u << 31)) {
        IOAudioToggleControl *mute = IOAudioToggleControl::createMuteControl(false, kIOAudioControlChannelIDAll,
            kIOAudioControlChannelNameAll, 0, kIOAudioControlUsageOutput);

        if (mute) {
            mute->setValueChangeHandler(muteChanged, this);
            engine->addDefaultAudioControl(mute);
            mute->release();
        }
    }
    IOLog("RavynHDAudio: dac amp %d steps, 0 dB at %d, %d.%02d dB a step%s, top step %d (%d dB headroom)\n", (int)steps, (int)offset,
          (int)(quarterDB / 4), (int)(quarterDB % 4) * 25, (fDacAmpCaps & (1u << 31)) ? ", mute" : "", (int)maxStep, (int)gHdaHeadroom);
}

// the connection list (hda 7.3.3.3 and 7.3.4.11): four 8-bit entries a response in the short form, two 16-bit
// ones in the long form, an entry with its top bit set is the end of a range that starts at the entry before it
int RavynHDAudio::connList(uint8_t codecAddr, uint16_t nid, uint16_t *out, int max)
{
    uint32_t len = sendVerb(codecAddr, nid, VERB_GET_PARAM, PARAM_CONN_LIST_LEN);
    bool isLong = (len & 0x80) != 0;
    uint32_t count = len & 0x7F;
    uint32_t per = isLong ? 2 : 4, bits = isLong ? 16 : 8;
    uint32_t rangeBit = isLong ? 0x8000 : 0x80;
    uint32_t entries = 0;
    int n = 0;
    uint16_t prev = 0;

    for (uint32_t i = 0; i < count && n < max; i++) {
        if ((i % per) == 0)
            entries = sendVerb(codecAddr, nid, VERB_GET_CONNECT_LIST, i);
        uint32_t v = (entries >> ((i % per) * bits)) & ((1u << bits) - 1);
        uint16_t c = v & (rangeBit - 1);
        if ((v & rangeBit) && prev && c > prev) {
            for (uint16_t r = prev + 1; r <= c && n < max; r++)
                out[n++] = r;
        } else {
            out[n++] = c;
        }
        prev = c;
    }
    return n;
}

// depth-first from nid to an analog dac (wantDac when it is set), a dac straight on the list before one behind a
// mixer or selector. The index stored is the position in the list, the one the select verb takes
bool RavynHDAudio::findPath(uint8_t codecAddr, uint16_t nid, uint16_t wantDac, int depth, Path *path)
{
    uint16_t conns[kMaxConns];
    int n = connList(codecAddr, nid, conns, kMaxConns);

    path->nid[depth] = nid;
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < n; i++) {
            uint32_t caps = sendVerb(codecAddr, conns[i], VERB_GET_PARAM, PARAM_AUDIO_WIDGET_CAP);
            uint32_t type = (caps >> 20) & 0xF;
            if (pass == 0 && type == AW_TYPE_OUTPUT && !isDigitalWidget(caps) && (!wantDac || conns[i] == wantDac)) {
                path->sel[depth] = (uint8_t)i;
                path->nid[depth + 1] = conns[i];
                path->len = depth + 2;
                return true;
            }
            if (pass == 1 && (type == AW_TYPE_MIXER || type == AW_TYPE_SELECTOR) && depth + 2 < kMaxPath) {
                path->sel[depth] = (uint8_t)i;
                if (findPath(codecAddr, conns[i], wantDac, depth + 1, path))
                    return true;
            }
        }
    }
    return false;
}

// every widget on the path on: the select verb where a widget picks one input (a mixer sums them all, hda
// 7.3.3.2), the input amp of the used input on mixers and selectors, every output amp unmuted at 0 dB
void RavynHDAudio::programPath(uint8_t codecAddr, uint16_t afgNid, const Path *path)
{
    for (int k = 0; k < path->len; k++) {
        uint16_t nid = path->nid[k];
        uint32_t caps = sendVerb(codecAddr, nid, VERB_GET_PARAM, PARAM_AUDIO_WIDGET_CAP);
        uint32_t type = (caps >> 20) & 0xF;

        sendVerb(codecAddr, nid, VERB_SET_POWER_STATE, 0);
        if (k + 1 < path->len) {
            if (type != AW_TYPE_MIXER)
                sendVerb(codecAddr, nid, VERB_SET_CONNECT_SELECT, path->sel[k]);
            if ((caps & (1u << 1)) && type != AW_TYPE_PIN) {
                uint32_t amp = sendVerb(codecAddr, (caps & (1u << 3)) ? nid : afgNid, VERB_GET_PARAM, PARAM_IN_AMP_CAP);
                uint32_t offset = amp & 0x7F, steps = (amp >> 8) & 0x7F;
                if (offset > steps)
                    offset = steps;
                // bit 14 input, 13 and 12 left and right, 11:8 the input index
                uint32_t index = type == AW_TYPE_MIXER ? path->sel[k] : 0;
                sendVerb(codecAddr, nid, VERB_SET_AMP_GAIN_MUTE_ID4, 0x7000 | (index << 8) | offset);
            }
        }
        unmuteOutAmp(codecAddr, nid, afgNid);
        if (gHdaDebug)
            IOLog("RavynHDAudio:   path[%d] nid=0x%x type=%u select=%u\n", k, nid, type,
                  k + 1 < path->len ? path->sel[k] : 0);
    }
}

// the external amplifier enable (hda 7.3.3.16), on pins whose caps say they have one (pin caps bit 16). The
// verb also carries btl and l-r swap, those stay as they were
void RavynHDAudio::setEapd(uint8_t codecAddr, uint16_t pin)
{
    uint32_t pincap = sendVerb(codecAddr, pin, VERB_GET_PARAM, PARAM_PIN_CAP);
    if (!(pincap & (1u << 16)))
        return;
    uint32_t cur = sendVerb(codecAddr, pin, VERB_GET_EAPD_BTL, 0) & 0x07;
    sendVerb(codecAddr, pin, VERB_SET_EAPD_BTL, cur | 0x02);
}

// the function group and then every widget that has its own power control (widget caps bit 10) to D0 (hda
// 7.3.3.10). A widget follows the group's state unless it is set lower, and a codec the firmware left in D3
// keeps its analog side powered down
void RavynHDAudio::powerUp(uint8_t codecAddr, uint16_t afgNid, uint16_t startNid, uint16_t numNodes)
{
    sendVerb(codecAddr, afgNid, VERB_SET_POWER_STATE, 0);
    for (int i = 0; i < 100; i++) {
        // 7:4 the actual state, 3:0 the one set
        if (((sendVerb(codecAddr, afgNid, VERB_GET_POWER_STATE, 0) >> 4) & 0xF) == 0)
            break;
        IODelay(100);
    }
    for (uint16_t nid = startNid; nid < startNid + numNodes; nid++) {
        uint32_t caps = sendVerb(codecAddr, nid, VERB_GET_PARAM, PARAM_AUDIO_WIDGET_CAP);
        if (caps & (1u << 10))
            sendVerb(codecAddr, nid, VERB_SET_POWER_STATE, 0);
    }
}

static const char *kWidgetType[16] = { "dac", "adc", "mixer", "selector", "pin", "power", "volume", "beep",
    "?8", "?9", "?a", "?b", "?c", "?d", "?e", "vendor" };
static const char *kPinDevice[16] = { "line-out", "speaker", "hp-out", "cd", "spdif-out", "digital-out",
    "modem-line", "modem-handset", "line-in", "aux", "mic-in", "telephony", "spdif-in", "digital-in", "?e", "other" };
static const char *kPinConn[4] = { "jack", "none", "fixed", "both" };

// everything a board's audio wiring needs to be worked out from (hda 7.3.4 parameters, 7.3.3 verbs): the
// function group's power, gpios and amp defaults, then each widget with its caps, amps, connections and pin state
void RavynHDAudio::dumpCodec(uint8_t codecAddr, uint16_t afgNid)
{
    uint32_t nc = sendVerb(codecAddr, afgNid, VERB_GET_PARAM, PARAM_NODE_COUNT);
    uint16_t startNid = (nc >> 16) & 0xFF, numNodes = nc & 0xFF;
    uint32_t gpio = sendVerb(codecAddr, afgNid, VERB_GET_PARAM, PARAM_GPIO_COUNT);

    IOLog("RavynHDAudio: dump codec %u afg 0x%x subsystem=0x%08x widgets 0x%x..0x%x\n", codecAddr, afgNid,
          sendVerb(codecAddr, afgNid, VERB_GET_SUBSYSTEM_ID, 0), startNid, startNid + numNodes - 1);
    IOLog("RavynHDAudio: afg power supported=0x%08x state=0x%02x out-amp=0x%08x in-amp=0x%08x\n",
          sendVerb(codecAddr, afgNid, VERB_GET_PARAM, PARAM_SUPP_POWER_STATES),
          sendVerb(codecAddr, afgNid, VERB_GET_POWER_STATE, 0),
          sendVerb(codecAddr, afgNid, VERB_GET_PARAM, PARAM_OUT_AMP_CAP),
          sendVerb(codecAddr, afgNid, VERB_GET_PARAM, PARAM_IN_AMP_CAP));
    // 7:0 gpios, 15:8 gpos, 23:16 gpis, 30 unsolicited, 31 wake
    IOLog("RavynHDAudio: afg gpio caps=0x%08x (%u gpio) data=0x%02x enable=0x%02x dir=0x%02x\n", gpio, gpio & 0xFF,
          sendVerb(codecAddr, afgNid, VERB_GET_GPIO_DATA, 0), sendVerb(codecAddr, afgNid, VERB_GET_GPIO_ENABLE, 0),
          sendVerb(codecAddr, afgNid, VERB_GET_GPIO_DIR, 0));

    for (uint16_t nid = startNid; nid < startNid + numNodes; nid++) {
        uint32_t caps = sendVerb(codecAddr, nid, VERB_GET_PARAM, PARAM_AUDIO_WIDGET_CAP);
        uint32_t type = (caps >> 20) & 0xF;
        IOLog("RavynHDAudio: nid 0x%02x %s caps=0x%08x%s%s%s%s power=0x%02x\n", nid, kWidgetType[type], caps,
              (caps & (1u << 9)) ? " digital" : "", (caps & 1) ? " stereo" : "", (caps & (1u << 10)) ? " pwrctl" : "",
              (caps & (1u << 7)) ? " unsol" : "", sendVerb(codecAddr, nid, VERB_GET_POWER_STATE, 0));
        if (caps & (1u << 2)) {
            uint32_t amp = sendVerb(codecAddr, (caps & (1u << 3)) ? nid : afgNid, VERB_GET_PARAM, PARAM_OUT_AMP_CAP);
            // get: bit 15 output, bit 13 left, the reply 7 mute and 6:0 the gain
            IOLog("RavynHDAudio:   out-amp caps=0x%08x (0dB %u, %u steps%s) now L=0x%02x R=0x%02x\n", amp, amp & 0x7F,
                  (amp >> 8) & 0x7F, (amp >> 31) ? ", mute" : "",
                  sendVerb(codecAddr, nid, VERB_GET_AMP_GAIN_MUTE_ID4, 0xA000) & 0xFF,
                  sendVerb(codecAddr, nid, VERB_GET_AMP_GAIN_MUTE_ID4, 0x8000) & 0xFF);
        }
        if (caps & (1u << 1)) {
            uint32_t amp = sendVerb(codecAddr, (caps & (1u << 3)) ? nid : afgNid, VERB_GET_PARAM, PARAM_IN_AMP_CAP);
            IOLog("RavynHDAudio:   in-amp caps=0x%08x (0dB %u, %u steps%s) now[0] L=0x%02x\n", amp, amp & 0x7F,
                  (amp >> 8) & 0x7F, (amp >> 31) ? ", mute" : "",
                  sendVerb(codecAddr, nid, VERB_GET_AMP_GAIN_MUTE_ID4, 0x2000) & 0xFF);
        }
        if (caps & (1u << 8)) {
            uint16_t conns[kMaxConns];
            int n = connList(codecAddr, nid, conns, kMaxConns);
            char buf[160];
            int used = 0;
            for (int i = 0; i < n && used < (int)sizeof(buf) - 8; i++)
                used += snprintf(buf + used, sizeof(buf) - used, " 0x%02x", conns[i]);
            buf[used] = 0;
            IOLog("RavynHDAudio:   conns(%d) selected=%u:%s\n", n, sendVerb(codecAddr, nid, VERB_GET_CONNECT_SELECT, 0),
                  buf);
        }
        if (type == AW_TYPE_PIN) {
            uint32_t pincap = sendVerb(codecAddr, nid, VERB_GET_PARAM, PARAM_PIN_CAP);
            uint32_t cfg = sendVerb(codecAddr, nid, VERB_GET_CONFIG_DEFAULT, 0);
            IOLog("RavynHDAudio:   pin caps=0x%08x%s%s%s%s%s%s%s\n", pincap, (pincap & (1u << 4)) ? " out" : "",
                  (pincap & (1u << 5)) ? " in" : "", (pincap & (1u << 3)) ? " hp-drive" : "",
                  (pincap & (1u << 2)) ? " presence" : "", (pincap & (1u << 16)) ? " eapd" : "",
                  (pincap & (1u << 7)) ? " hdmi" : "", (pincap & (1u << 24)) ? " dp" : "");
            // 31:30 connectivity, 29:24 location, 23:20 device, 19:16 connection type, 15:12 color,
            // 7:4 association, 3:0 sequence
            IOLog("RavynHDAudio:   pin config=0x%08x %s %s loc=0x%02x assoc=%u seq=%u ctl=0x%02x eapd=0x%02x sense=0x%08x\n",
                  cfg, kPinConn[cfg >> 30], kPinDevice[(cfg >> 20) & 0xF], (cfg >> 24) & 0x3F, (cfg >> 4) & 0xF,
                  cfg & 0xF, sendVerb(codecAddr, nid, VERB_GET_PIN_WIDGET_CTL, 0),
                  sendVerb(codecAddr, nid, VERB_GET_EAPD_BTL, 0),
                  (pincap & (1u << 2)) ? sendVerb(codecAddr, nid, VERB_GET_PIN_SENSE, 0) : 0);
        }
    }
}

// presence detect (hda 7.3.3.15): pin caps bit 2 says the pin can sense, bit 1 that it needs a trigger first
bool RavynHDAudio::pinPresent(uint16_t pin)
{
    uint32_t pincap = sendVerb(fCodecAddr, pin, VERB_GET_PARAM, PARAM_PIN_CAP);
    if (!(pincap & (1u << 2)))
        return false;
    if (pincap & (1u << 1))
        sendVerb(fCodecAddr, pin, VERB_SET_PIN_SENSE, 0);
    return (sendVerb(fCodecAddr, pin, VERB_GET_PIN_SENSE, 0) >> 31) & 1;
}

// headphones in: the jack on, the speaker off. Out: the other way round
void RavynHDAudio::applyJack(bool present)
{
    if (!fHpPin || fHpPresent == (int)present)
        return;
    fHpPresent = present;
    sendVerb(fCodecAddr, fHpPin, VERB_SET_PIN_WIDGET_CTL, present ? 0xC0 : 0x00);
    sendVerb(fCodecAddr, fSpkPin, VERB_SET_PIN_WIDGET_CTL, present ? 0x00 : 0x40);
    IOLog("RavynHDAudio: headphones %s, output on pin nid=0x%x\n", present ? "in" : "out",
          present ? fHpPin : fSpkPin);
}

// runs on the device work loop, the same one the volume and mute controls use, so verbs never overlap
void RavynHDAudio::jackTimerFired(OSObject *owner, IOTimerEventSource *sender)
{
    RavynHDAudio *self = OSDynamicCast(RavynHDAudio, owner);
    if (!self || !self->fHpPin || !self->fRegs)
        return;
    self->applyJack(self->pinPresent(self->fHpPin));
    sender->setTimeoutMS(500);
}

bool RavynHDAudio::programWidgets(uint8_t codecAddr, uint16_t afgNid)
{
    uint32_t nc = sendVerb(codecAddr, afgNid, VERB_GET_PARAM, PARAM_NODE_COUNT);
    uint16_t startNid = (nc >> 16) & 0xFF;
    uint16_t numNodes = nc & 0xFF;
    if (numNodes == 0) {
        IOLog("RavynHDAudio: AFG 0x%x reports no widgets\n", afgNid);
        return false;
    }

    // the state the firmware left behind, before this driver changes anything
    if (gHdaDebug)
        dumpCodec(codecAddr, afgNid);
    powerUp(codecAddr, afgNid, startNid, numNodes);

    // the pins the board wired up, by their default configuration: port connectivity 31:30 (1 is no connection,
    // 2 a fixed internal device), default device 23:20 (0 line out, 1 speaker, 2 headphone). An internal
    // speaker wins over one that is only a jack (a dock's)
    uint16_t spkNid = 0, lineNid = 0, hpNid = 0;
    bool spkFixed = false;
    for (uint16_t nid = startNid; nid < startNid + numNodes; nid++) {
        uint32_t caps = sendVerb(codecAddr, nid, VERB_GET_PARAM, PARAM_AUDIO_WIDGET_CAP);
        if (((caps >> 20) & 0xF) != AW_TYPE_PIN)
            continue;
        uint32_t pincap = sendVerb(codecAddr, nid, VERB_GET_PARAM, PARAM_PIN_CAP);
        if (!(pincap & (1u << 4)) || isDigitalPin(caps, pincap))
            continue;
        uint32_t cfg = sendVerb(codecAddr, nid, VERB_GET_CONFIG_DEFAULT, 0);
        uint32_t conn = cfg >> 30;
        if (conn == 1)
            continue;
        uint32_t dev = (cfg >> 20) & 0xF;
        if (dev == 1 && (!spkNid || (!spkFixed && conn == 2))) {
            spkNid = nid;
            spkFixed = conn == 2;
        } else if (dev == 2 && !hpNid) {
            hpNid = nid;
        } else if (dev == 0 && !lineNid) {
            lineNid = nid;
        }
    }

    Path main = {}, hp = {};
    uint16_t dacNid = 0, pinNid = 0;
    uint16_t mainNid = spkNid ? spkNid : lineNid;
    if (!mainNid && hpNid) {
        mainNid = hpNid;   // headphones are the only output
        hpNid = 0;
    }
    if (mainNid && findPath(codecAddr, mainNid, 0, 0, &main)) {
        pinNid = mainNid;
        dacNid = main.nid[main.len - 1];
    }
    if (pinNid && hpNid && !findPath(codecAddr, hpNid, dacNid, 0, &hp))
        hpNid = 0;   // the jack can't reach the same dac, it stays off
    if (!pinNid) {
        // no usable pin configuration (qemu's codecs): the first analog output-capable pin with a path to a dac
        hpNid = 0;
        for (uint16_t nid = startNid; nid < startNid + numNodes && !pinNid; nid++) {
            uint32_t caps = sendVerb(codecAddr, nid, VERB_GET_PARAM, PARAM_AUDIO_WIDGET_CAP);
            if (((caps >> 20) & 0xF) != AW_TYPE_PIN)
                continue;
            uint32_t pincap = sendVerb(codecAddr, nid, VERB_GET_PARAM, PARAM_PIN_CAP);
            if ((pincap & (1u << 4)) && !isDigitalPin(caps, pincap) && findPath(codecAddr, nid, 0, 0, &main)) {
                pinNid = nid;
                dacNid = main.nid[main.len - 1];
            }
        }
    }

    if (!dacNid || !pinNid) {
        // an hdmi-only codec ends here, initHardware tries the next codec and gives up when none is analog
        IOLog("RavynHDAudio: no analog DAC/output-pin pair found (dac=0x%x pin=0x%x)\n", dacNid, pinNid);
        return false;
    }

    IOLog("RavynHDAudio: using DAC nid=0x%x -> pin nid=0x%x (%d widgets on the path)\n", dacNid, pinNid, main.len);
    if (hpNid)
        IOLog("RavynHDAudio: headphone jack pin nid=0x%x (%d widgets on the path)\n", hpNid, hp.len);

    // a board whose speaker amplifier sits on a codec gpio: enable, output, high (hda 7.3.3.20 to 7.3.3.22)
    uint32_t gpioCount = sendVerb(codecAddr, afgNid, VERB_GET_PARAM, PARAM_GPIO_COUNT) & 0xFF;
    uint32_t gpioMask = gHdaGpio & ((1u << gpioCount) - 1);
    if (gpioMask) {
        sendVerb(codecAddr, afgNid, VERB_SET_GPIO_ENABLE, sendVerb(codecAddr, afgNid, VERB_GET_GPIO_ENABLE, 0) | gpioMask);
        sendVerb(codecAddr, afgNid, VERB_SET_GPIO_DIR, sendVerb(codecAddr, afgNid, VERB_GET_GPIO_DIR, 0) | gpioMask);
        sendVerb(codecAddr, afgNid, VERB_SET_GPIO_DATA, sendVerb(codecAddr, afgNid, VERB_GET_GPIO_DATA, 0) | gpioMask);
        IOLog("RavynHDAudio: afg gpio 0x%02x driven high (%u gpios)\n", gpioMask, gpioCount);
    }

    fCodecAddr = codecAddr;
    fDacNid = dacNid;
    programPath(codecAddr, afgNid, &main);

    // out enable (pin widget control bit 6, hda 7.3.3.13), the external amp on every analog output pin that has
    // one: the speaker amp of a laptop codec is usually the speaker pin's eapd, and a dock's line out shares it
    sendVerb(codecAddr, pinNid, VERB_SET_PIN_WIDGET_CTL, 0x40);
    for (uint16_t nid = startNid; nid < startNid + numNodes; nid++) {
        uint32_t caps = sendVerb(codecAddr, nid, VERB_GET_PARAM, PARAM_AUDIO_WIDGET_CAP);
        if (((caps >> 20) & 0xF) != AW_TYPE_PIN)
            continue;
        uint32_t pincap = sendVerb(codecAddr, nid, VERB_GET_PARAM, PARAM_PIN_CAP);
        if ((pincap & (1u << 4)) && !isDigitalPin(caps, pincap))
            setEapd(codecAddr, nid);
    }

    fSpkPin = pinNid;
    fHpPin = hpNid;
    // the driver polls the jack itself, so no unsolicited responses from these pins or the function group
    sendVerb(codecAddr, afgNid, VERB_SET_UNSOLICITED, 0);
    sendVerb(codecAddr, pinNid, VERB_SET_UNSOLICITED, 0);
    if (hpNid) {
        sendVerb(codecAddr, hpNid, VERB_SET_UNSOLICITED, 0);
        programPath(codecAddr, afgNid, &hp);
        // the headphone pin was set up after the speaker, a shared selector on its path points the right way
        // for both only when the paths agree, and they reach the same dac so they do
        applyJack(pinPresent(hpNid));
    }

    // Route stream tag 1 (matches SD_CTL's stream number field, set in
    // setupOutputStream) / channel 0 to the DAC, and program its format.
    sendVerb(codecAddr, dacNid, VERB_SET_CHANNEL_STREAMID, 0x10);   // stream=1, channel=0
    sendVerb(codecAddr, dacNid, VERB_SET_STREAM_FORMAT_ID4, HDA_FORMAT_48K_16BIT_STEREO);

    programInput(codecAddr, afgNid, startNid, numNodes, pinNid);
    if (gHdaDebug) {
        IOLog("RavynHDAudio: codec state after setup\n");
        dumpCodec(codecAddr, afgNid);
    }
    return true;
}

// an adc and an input-capable pin (hda 7.3.4.6 and 7.3.4.9): the pin set to input, the adc reading it on
// stream tag 2 and its input amp at 0 dB
void RavynHDAudio::programInput(uint8_t codecAddr, uint16_t afgNid, uint16_t startNid, uint16_t numNodes, uint16_t outPin)
{
    uint16_t adcNid = 0, pinNid = 0;
    uint32_t adcCaps = 0;

    for (uint16_t nid = startNid; nid < startNid + numNodes; nid++) {
        uint32_t caps = sendVerb(codecAddr, nid, VERB_GET_PARAM, PARAM_AUDIO_WIDGET_CAP);
        uint32_t type = (caps >> 20) & 0xF;
        if (type == AW_TYPE_INPUT && !adcNid) {
            adcNid = nid;
            adcCaps = caps;
        } else if (type == AW_TYPE_PIN && !pinNid && nid != outPin) {
            uint32_t pincap = sendVerb(codecAddr, nid, VERB_GET_PARAM, PARAM_PIN_CAP);
            if (pincap & (1u << 5))   // input capable
                pinNid = nid;
        }
    }
    if (!adcNid || !pinNid) {
        IOLog("RavynHDAudio: no input (adc=0x%x pin=0x%x)\n", adcNid, pinNid);
        return;
    }
    sendVerb(codecAddr, adcNid, VERB_SET_POWER_STATE, 0);
    sendVerb(codecAddr, pinNid, VERB_SET_POWER_STATE, 0);
    sendVerb(codecAddr, pinNid, VERB_SET_PIN_WIDGET_CTL, 0x20);
    sendVerb(codecAddr, adcNid, VERB_SET_CONNECT_SELECT, 0);
    // bit 1 of the widget caps is an input amp, its caps are the widget's own with amp override (bit 3)
    if (adcCaps & (1u << 1)) {
        uint32_t amp = sendVerb(codecAddr, (adcCaps & (1u << 3)) ? adcNid : afgNid, VERB_GET_PARAM, PARAM_IN_AMP_CAP);
        uint32_t offset = amp & 0x7F, steps = (amp >> 8) & 0x7F;
        if (offset > steps)
            offset = steps;
        // bit 14 input amp, 13 and 12 left and right, index 0
        sendVerb(codecAddr, adcNid, VERB_SET_AMP_GAIN_MUTE_ID4, 0x7000 | offset);
    }
    sendVerb(codecAddr, adcNid, VERB_SET_CHANNEL_STREAMID, 0x20);   // stream=2, channel=0
    sendVerb(codecAddr, adcNid, VERB_SET_STREAM_FORMAT_ID4, HDA_FORMAT_48K_16BIT_STEREO);
    fAdcNid = adcNid;
    IOLog("RavynHDAudio: using pin nid=0x%x -> ADC nid=0x%x for input\n", pinNid, adcNid);
}

bool RavynHDAudio::enumerateCodec(uint8_t codecAddr)
{
    uint32_t vendorId = sendVerb(codecAddr, 0, VERB_GET_PARAM, 0x00);
    fCodecVendor = vendorId;
    uint32_t nc = sendVerb(codecAddr, 0, VERB_GET_PARAM, PARAM_NODE_COUNT);
    uint16_t startNid = (nc >> 16) & 0xFF;
    uint16_t numNodes = nc & 0xFF;
    IOLog("RavynHDAudio: codec %u vendorId=0x%08x root nodeCountRaw=0x%08x start=0x%x count=%u\n",
          codecAddr, vendorId, nc, startNid, numNodes);

    for (uint16_t nid = startNid; nid < startNid + numNodes; nid++) {
        uint32_t fg = sendVerb(codecAddr, nid, VERB_GET_PARAM, PARAM_FUNCTION_GROUP);
        IOLog("RavynHDAudio:   nid=0x%x functionGroupRaw=0x%08x\n", nid, fg);
        if ((fg & 0xFF) == 0x01) {   // Audio Function Group
            IOLog("RavynHDAudio: codec %u AFG nid=0x%x\n", codecAddr, nid);
            if (programWidgets(codecAddr, nid))
                return true;
        }
    }
    return false;
}

// SDnFIFOS is the bytes the controller fetches ahead (hda 3.3.40), QEMU's controller (codec vendor 0x1af4)
// reads up to 60 ms ahead of LPIB when a stream starts
uint32_t RavynHDAudio::sampleOffset(uint32_t streamIndex)
{
    uint32_t fifo = reg16(HDA_SD_BASE + streamIndex * HDA_SD_SIZE + SD_FIFOS) / 4;

    if ((fCodecVendor >> 16) == 0x1af4)
        return fifo + 3072;
    return fifo + 32;
}

// one stream descriptor with its ring and buffer descriptor list, tagged for the converter it feeds or drains
bool RavynHDAudio::setupStream(uint32_t index, uint32_t tag, IOBufferMemoryDescriptor **pcmOut,
                               IOBufferMemoryDescriptor **bdlOut, uint8_t **virtOut)
{
    uint32_t sdBase = HDA_SD_BASE + index * HDA_SD_SIZE;

    // Reset the stream descriptor: set SRST, wait for it to latch, clear
    // it, wait for it to clear.
    uint32_t ctl = *(volatile uint32_t *)(fRegs + sdBase + SD_CTL_STS);
    *(volatile uint32_t *)(fRegs + sdBase + SD_CTL_STS) = ctl | SD_CTL_SRST;
    int spins = 0;
    while (!(*(volatile uint32_t *)(fRegs + sdBase + SD_CTL_STS) & SD_CTL_SRST) && spins++ < 1000)
        IODelay(10);
    *(volatile uint32_t *)(fRegs + sdBase + SD_CTL_STS) &= ~SD_CTL_SRST;
    spins = 0;
    while ((*(volatile uint32_t *)(fRegs + sdBase + SD_CTL_STS) & SD_CTL_SRST) && spins++ < 1000)
        IODelay(10);

    // PCM ring buffer, split into kHDABDLEntries equal chunks so the
    // controller raises a buffer-completion interrupt (which we don't
    // currently service - the engine polls LPIB instead) each time
    // it finishes one chunk.
    IOBufferMemoryDescriptor *pcm = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIODirectionInOut | kIOMemoryPhysicallyContiguous,
        kHDARingBufBytes, 0xFFFFFFFFull);
    if (!pcm)
        return false;
    *pcmOut = pcm;
    pcm->prepare();
    uint8_t *virt = (uint8_t *)pcm->getBytesNoCopy();
    uint64_t phys = pcm->getPhysicalAddress();
    bzero(virt, kHDARingBufBytes);
    *virtOut = virt;

    IOBufferMemoryDescriptor *bdlBuf = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, kIODirectionInOut | kIOMemoryPhysicallyContiguous,
        kHDABDLEntries * 16, 0xFFFFFFFFull);
    if (!bdlBuf)
        return false;
    *bdlOut = bdlBuf;
    bdlBuf->prepare();
    uint8_t *bdl = (uint8_t *)bdlBuf->getBytesNoCopy();
    bzero(bdl, kHDABDLEntries * 16);

    uint32_t chunk = kHDARingBufBytes / kHDABDLEntries;
    for (uint32_t i = 0; i < kHDABDLEntries; i++) {
        uint64_t addr = phys + i * chunk;
        uint8_t *e = bdl + i * 16;
        *(volatile uint64_t *)(e + 0)  = addr;
        *(volatile uint32_t *)(e + 8)  = chunk;
        *(volatile uint32_t *)(e + 12) = 1;   // IOC: interrupt on completion
    }

    uint64_t bdlPhys = bdlBuf->getPhysicalAddress();
    *(volatile uint32_t *)(fRegs + sdBase + SD_BDPL) = (uint32_t)(bdlPhys & 0xFFFFFFFFu);
    *(volatile uint32_t *)(fRegs + sdBase + SD_BDPU) = (uint32_t)(bdlPhys >> 32);
    *(volatile uint32_t *)(fRegs + sdBase + SD_CBL)  = kHDARingBufBytes;
    *(volatile uint16_t *)(fRegs + sdBase + SD_LVI)  = kHDABDLEntries - 1;
    *(volatile uint16_t *)(fRegs + sdBase + SD_FORMAT) = HDA_FORMAT_48K_16BIT_STEREO;

    // Set stream number (tag) = 1 in CTL bits[23:20], leave RUN clear -
    // playback starts when IOAudioFamily starts the engine.
    ctl = *(volatile uint32_t *)(fRegs + sdBase + SD_CTL_STS);
    ctl &= ~(0xFu << SD_CTL_STRM_SHIFT);
    ctl |= (tag << SD_CTL_STRM_SHIFT);
    *(volatile uint32_t *)(fRegs + sdBase + SD_CTL_STS) = ctl;

    return true;
}

bool RavynHDAudio::setupOutputStream()
{
    uint16_t gcap = reg16(HDA_GCAP);
    uint32_t iss = (gcap >> 8) & 0xF;
    uint32_t oss = (gcap >> 12) & 0xF;
    if (oss == 0) {
        IOLog("RavynHDAudio: controller reports zero output streams\n");
        return false;
    }
    fOutStreamIndex = iss;   // first output stream follows all input streams
    if (!setupStream(fOutStreamIndex, 1, &fPcmBuf, &fBdlBuf, &fPcmVirt))
        return false;
    fPcmPhys = fPcmBuf->getPhysicalAddress();
    return true;
}

// the first input stream descriptor, tag 2, the one the adc is routed to
bool RavynHDAudio::setupInputStream()
{
    uint32_t iss = (reg16(HDA_GCAP) >> 8) & 0xF;

    if (iss == 0 || !fAdcNid)
        return false;
    fInStreamIndex = 0;
    return setupStream(fInStreamIndex, 2, &fInPcmBuf, &fInBdlBuf, &fInPcmVirt);
}

// Read a 32/64-bit memory BAR's base and size directly from config space
// using the standard sizing dance (write all-ones, read back the mask,
// restore). Needed because QEMU's IODeviceMemory ranges are often
// mis-tagged or absent - same fallback PDE1000/RavynAHCIPort use.
static bool readMemoryBAR(IOPCIDevice *pci, UInt8 reg, uint64_t *outBase, uint64_t *outSize)
{
    if (!pci || !outBase || !outSize) return false;

    const uint16_t savedCmd = pci->configRead16(kIOPCIConfigCommand);
    const uint32_t savedLo  = pci->configRead32(reg);
    uint32_t savedHi = 0;

    if (savedLo & 0x1)              // I/O space BAR, not memory
        return false;

    const bool is64 = ((savedLo & 0x6) == 0x4);
    if (is64) {
        if (reg > kIOPCIConfigBaseAddress4) return false;
        savedHi = pci->configRead32(reg + 4);
    }

    pci->configWrite16(kIOPCIConfigCommand, savedCmd & ~(uint16_t)0x3);
    pci->configWrite32(reg, 0xffffffffU);
    if (is64) pci->configWrite32(reg + 4, 0xffffffffU);

    const uint32_t maskLo = pci->configRead32(reg);
    const uint32_t maskHi = is64 ? pci->configRead32(reg + 4) : 0xffffffffU;

    pci->configWrite32(reg, savedLo);
    if (is64) pci->configWrite32(reg + 4, savedHi);
    pci->configWrite16(kIOPCIConfigCommand, savedCmd);

    uint64_t base = savedLo & ~0x0fULL;
    uint64_t sizeMask = maskLo & ~0x0fULL;
    if (is64) {
        base |= ((uint64_t)savedHi << 32);
        sizeMask |= ((uint64_t)maskHi << 32);
    }
    if (!base || !sizeMask) return false;

    uint64_t size = (~sizeMask) + 1;
    if (!is64) size &= 0xffffffffULL;
    if (size < 0x1000) size = 0x1000;
    if (size > 0x1000000ULL) return false;   // implausible; bail

    *outBase = base;
    *outSize = size;
    return true;
}

bool RavynHDAudio::initHardware(IOService *provider)
{
    if (!super::initHardware(provider))
        return false;

    fPCIDevice = OSDynamicCast(IOPCIDevice, provider);
    if (!fPCIDevice)
        return false;

    fPCIDevice->retain();
    setDeviceName("HD Audio Output");
    setDeviceShortName("HDA");
    setManufacturerName("Intel");

    if (!fPCIDevice->open(this)) {
        IOLog("RavynHDAudio: failed to open PCI device\n");
        return false;
    }
    fPCIDevice->setBusMasterEnable(true);
    fPCIDevice->setMemoryEnable(true);

    // Map BAR0 (register space). Two paths, mirroring RavynAHCIPort/PDE1000:
    //  1. The provider's IODeviceMemory range (must map kIOMapAnywhere; map()
    //     with no options attempts a fixed mapping at 0 and always fails).
    //  2. QEMU frequently mis-tags / omits the IODeviceMemory ranges, so fall
    //     back to reading BAR0 straight from config space (standard sizing
    //     dance) and building the descriptor with withPhysicalAddress.
    IODeviceMemory *bar0 = fPCIDevice->getDeviceMemoryWithRegister(kIOPCIConfigBaseAddress0);
    if (bar0 && bar0->getLength())
        fRegMap = bar0->map(kIOMapAnywhere);

    if (!fRegMap) {
        uint64_t base = 0, size = 0;
        if (readMemoryBAR(fPCIDevice, kIOPCIConfigBaseAddress0, &base, &size)) {
            fRegDesc = IOMemoryDescriptor::withPhysicalAddress(
                (IOPhysicalAddress)base, (IOByteCount)size,
                kIODirectionNone | kIOMemoryMapperNone);
            if (fRegDesc)
                fRegMap = fRegDesc->map(kIOMapAnywhere);
            IOLog("RavynHDAudio: BAR0 config fallback base=0x%llx size=0x%llx map=%p\n",
                (unsigned long long)base, (unsigned long long)size, fRegMap);
        }
    }
    if (!fRegMap) {
        IOLog("RavynHDAudio: failed to map BAR0\n");
        return false;
    }
    fRegs = (volatile uint8_t *)fRegMap->getVirtualAddress();

    PE_parse_boot_argn("hda_debug", &gHdaDebug, sizeof(gHdaDebug));
    PE_parse_boot_argn("hda_gpio", &gHdaGpio, sizeof(gHdaGpio));
    PE_parse_boot_argn("hda_headroom", &gHdaHeadroom, sizeof(gHdaHeadroom));
    if (!resetController())
        return false;
    if (!setupCorbRirb())
        return false;

    uint16_t statests = reg16(HDA_STATESTS);
    bool codecFound = false;
    for (int addr = 0; addr < 15; addr++) {
        if (!(statests & (1u << addr)))
            continue;
        if (enumerateCodec((uint8_t)addr)) {
            codecFound = true;
            break;
        }
    }
    if (!codecFound) {
        // a gpu's display audio function, or a controller with only hdmi codecs: nothing to play on. Stop the
        // ring dma and leave the controller in reset so nothing writes to the rings after this object goes
        IOLog("RavynHDAudio: no analog codec found (STATESTS=0x%x), not attaching\n", statests);
        wreg8(HDA_CORBCTL, 0);
        wreg8(HDA_RIRBCTL, 0);
        wreg32(HDA_GCTL, reg32(HDA_GCTL) & ~1u);
        return false;
    }

    if (!setupOutputStream())
        return false;

    // the engine borrows the register mapping and the DMA ring, this object stays their owner
    fEngine = new RavynHDAudioEngine;
    if (!fEngine)
        return false;
    if (!fEngine->initWithHDA(this, fRegs, fOutStreamIndex, fPcmVirt, kHDARingBufBytes)) {
        IOLog("RavynHDAudio: audio engine init failed\n");
        fEngine->release();
        fEngine = 0;
        return false;
    }
    // the engine's unique id carries this location, so two controllers stay two devices
    if (fPCIDevice->getLocation())
        fEngine->setLocation(fPCIDevice->getLocation());
    if (activateAudioEngine(fEngine) != kIOReturnSuccess) {
        IOLog("RavynHDAudio: audio engine init failed\n");
        fEngine->release();
        fEngine = 0;
        return false;
    }
    IOLog("RavynHDAudio: IOAudioFamily engine active\n");

    if (fHpPin) {
        IOWorkLoop *wl = getWorkLoop();
        fJackTimer = IOTimerEventSource::timerEventSource(this, jackTimerFired);
        if (wl && fJackTimer && wl->addEventSource(fJackTimer) == kIOReturnSuccess) {
            fJackTimer->setTimeoutMS(500);
        } else if (fJackTimer) {
            fJackTimer->release();
            fJackTimer = 0;
        }
    }

    registerService();
    IOLog("RavynHDAudio: ready\n");
    return true;
}

void RavynHDAudio::stop(IOService *provider)
{
    if (fJackTimer) {
        fJackTimer->cancelTimeout();
        if (getWorkLoop())
            getWorkLoop()->removeEventSource(fJackTimer);
        fJackTimer->release();
        fJackTimer = 0;
    }
    if (fEngine) { fEngine->release(); fEngine = 0; }
    if (fInEngine) { fInEngine->release(); fInEngine = 0; }
    if (fRegs) {
        uint32_t sdBase = HDA_SD_BASE + fOutStreamIndex * HDA_SD_SIZE;
        *(volatile uint32_t *)(fRegs + sdBase + SD_CTL_STS) &= ~SD_CTL_RUN;
        if (fInPcmBuf)
            *(volatile uint32_t *)(fRegs + HDA_SD_BASE + fInStreamIndex * HDA_SD_SIZE + SD_CTL_STS) &= ~SD_CTL_RUN;
        wreg8(HDA_CORBCTL, 0);
        wreg8(HDA_RIRBCTL, 0);
        wreg32(HDA_GCTL, reg32(HDA_GCTL) & ~1u);
    }
    if (fPcmBuf) { fPcmBuf->complete(); fPcmBuf->release(); fPcmBuf = 0; }
    if (fBdlBuf) { fBdlBuf->complete(); fBdlBuf->release(); fBdlBuf = 0; }
    if (fInPcmBuf) { fInPcmBuf->complete(); fInPcmBuf->release(); fInPcmBuf = 0; }
    if (fInBdlBuf) { fInBdlBuf->complete(); fInBdlBuf->release(); fInBdlBuf = 0; }
    if (fCorbBuf) { fCorbBuf->complete(); fCorbBuf->release(); fCorbBuf = 0; }
    if (fRirbBuf) { fRirbBuf->complete(); fRirbBuf->release(); fRirbBuf = 0; }
    if (fRegMap) { fRegMap->release(); fRegMap = 0; }
    if (fRegDesc) { fRegDesc->release(); fRegDesc = 0; }
    if (fPCIDevice) {
        fPCIDevice->close(this);
        fPCIDevice->release();
        fPCIDevice = 0;
    }
    super::stop(provider);
}
