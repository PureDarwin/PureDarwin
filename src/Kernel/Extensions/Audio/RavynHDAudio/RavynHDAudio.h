/*
 * RavynHDAudio: minimal Intel HD Audio (HDA) controller + codec driver,
 * playback-only, targeting QEMU's -device intel-hda + hda-duplex emulated
 * hardware (vendor 0x8086, device 0x2668). Written from the public Intel
 * High Definition Audio Specification register/verb layout, not derived
 * from any Apple driver.
 *
 * This is an IOAudioDevice: it owns the PCI device, the controller (CORB/RIRB),
 * the codec and the DMA ring, and hands those to RavynHDAudioEngine, which is
 * where IOAudioFamily does per-client mixing, format conversion and timing.
 *
 * The hardware is programmed for 48000 Hz / 16-bit / stereo (the one format
 * every HDA codec's default DAC is guaranteed to support). The family
 * rate-converts and mixes clients into that.
 */

#ifndef _RAVYNHDAUDIO_H
#define _RAVYNHDAUDIO_H

#include <IOKit/audio/IOAudioDevice.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <IOKit/IOTimerEventSource.h>

class RavynHDAudioEngine;

// the rings are as long as CORBSIZE/RIRBSIZE 0x02 tells the controller: it wraps its pointers at 256 entries
#define kHDACorbEntries   256
#define kHDARirbEntries   256
#define kHDABDLEntries    4
#define kHDARingBufBytes  (256 * 1024)   // ~1.37s of buffering at 48kHz/16bit/stereo

class RavynHDAudio : public IOAudioDevice
{
    OSDeclareDefaultStructors(RavynHDAudio);

public:
    bool init(OSDictionary *properties) override;
    void free() override;
    IOService *probe(IOService *provider, SInt32 *score) override;
    bool initHardware(IOService *provider) override;
    void stop(IOService *provider) override;

    // how far ahead of LPIB the controller reads a stream, clients write beyond that
    uint32_t sampleOffset(uint32_t streamIndex);
    // the engine asks for these before it is registered, so coreaudiod finds them with it
    void addControls(IOAudioEngine *engine);

private:
    IOPCIDevice        *fPCIDevice;
    IOMemoryMap        *fRegMap;
    IOMemoryDescriptor *fRegDesc;   // set only when BAR0 mapped via config fallback
    volatile uint8_t   *fRegs;

    IOBufferMemoryDescriptor *fCorbBuf;
    IOBufferMemoryDescriptor *fRirbBuf;
    volatile uint32_t  *fCorb;
    volatile uint64_t  *fRirb;    // each RIRB entry is 8 bytes: [0]=response,[1]=resp_ex
    uint16_t            fCorbWp;
    uint16_t            fRirbRp;

    IOBufferMemoryDescriptor *fBdlBuf;     // buffer descriptor list for the output stream
    IOBufferMemoryDescriptor *fPcmBuf;     // the actual PCM ring buffer, split across BDL entries
    uint8_t             *fPcmVirt;
    uint64_t             fPcmPhys;
    uint32_t             fOutStreamIndex;  // which SDn register block is our output stream
    RavynHDAudioEngine   *fEngine;
    // the capture side: its own stream descriptor, ring and engine, set up when the codec has an adc
    RavynHDAudioEngine   *fInEngine;
    IOBufferMemoryDescriptor *fInPcmBuf;
    IOBufferMemoryDescriptor *fInBdlBuf;
    uint8_t             *fInPcmVirt;
    uint32_t             fInStreamIndex;
    uint16_t             fAdcNid;
    uint32_t             fCodecVendor;

    bool  resetController();
    bool  setupCorbRirb();
    bool  setupOutputStream();
    bool  setupInputStream();
    bool  setupStream(uint32_t index, uint32_t tag, IOBufferMemoryDescriptor **pcm, IOBufferMemoryDescriptor **bdl,
                      uint8_t **virt);
    void  programInput(uint8_t codecAddr, uint16_t afgNid, uint16_t startNid, uint16_t numNodes, uint16_t outPin);
    uint32_t sendVerb(uint8_t codecAddr, uint16_t nid, uint32_t verb, uint32_t payload);
    bool  enumerateCodec(uint8_t codecAddr);
    bool  programWidgets(uint8_t codecAddr, uint16_t afgNid);
    void  unmuteOutAmp(uint8_t codecAddr, uint16_t nid, uint16_t afgNid);
    void  setDacAmp();
    // output pins from their default configuration (hda 7.3.3.31): the speaker or line out, and the headphone
    // jack, both fed by the same dac; the jack is polled on the device work loop and switches between them
    // a path from an output pin to an analog dac, through at most two mixers or selectors (hda 7.1.2)
    enum { kMaxPath = 4, kMaxConns = 32 };
    struct Path {
        uint16_t nid[kMaxPath];   // nid[0] the pin, nid[len - 1] the dac
        uint8_t  sel[kMaxPath];   // the connection index of nid[i] that leads to nid[i + 1]
        int      len;
    };
    int   connList(uint8_t codecAddr, uint16_t nid, uint16_t *out, int max);
    bool  findPath(uint8_t codecAddr, uint16_t nid, uint16_t wantDac, int depth, Path *path);
    void  programPath(uint8_t codecAddr, uint16_t afgNid, const Path *path);
    void  setEapd(uint8_t codecAddr, uint16_t pin);
    void  powerUp(uint8_t codecAddr, uint16_t afgNid, uint16_t startNid, uint16_t numNodes);
    void  dumpCodec(uint8_t codecAddr, uint16_t afgNid);
    bool  pinPresent(uint16_t pin);
    void  applyJack(bool present);
    static void jackTimerFired(OSObject *owner, IOTimerEventSource *sender);
    uint16_t            fSpkPin;
    uint16_t            fHpPin;
    int                 fHpPresent;   // -1 before the first check
    IOTimerEventSource *fJackTimer;
    static IOReturn volumeChanged(OSObject *target, IOAudioControl *control, SInt32 oldValue, SInt32 newValue);
    static IOReturn muteChanged(OSObject *target, IOAudioControl *control, SInt32 oldValue, SInt32 newValue);

    // the dac's output amp carries the device's volume and mute
    uint8_t             fCodecAddr;
    uint16_t            fDacNid;
    uint32_t            fDacAmpCaps;
    SInt32              fGain;
    bool                fMuted;

    inline uint8_t  reg8(uint32_t off)  { return fRegs[off]; }
    inline uint16_t reg16(uint32_t off) { return *(volatile uint16_t *)(fRegs + off); }
    inline uint32_t reg32(uint32_t off) { return *(volatile uint32_t *)(fRegs + off); }
    inline void wreg8(uint32_t off, uint8_t v)   { fRegs[off] = v; }
    inline void wreg16(uint32_t off, uint16_t v) { *(volatile uint16_t *)(fRegs + off) = v; }
    inline void wreg32(uint32_t off, uint32_t v) { *(volatile uint32_t *)(fRegs + off) = v; }
};

#endif /* _RAVYNHDAUDIO_H */
