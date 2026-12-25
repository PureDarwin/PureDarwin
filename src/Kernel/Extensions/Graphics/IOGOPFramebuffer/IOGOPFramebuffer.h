#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLocks.h>
#include <IOKit/graphics/IOFramebuffer.h>

class IOGOPFramebuffer : public IOFramebuffer
{
    OSDeclareDefaultStructors(IOGOPFramebuffer);

private:
    void   *fbBase;
    UInt32  width;
    UInt32  height;
    UInt32  pitch;
    UInt32  bpp;
    IONotifier   *drmNotifier;
    thread_call_t drmTimeout;
    bool          drmWaiting;
    const char   *drmName;
    int           drmChecks;
    bool          drmHandedOver;
    bool          consoleRestored;

    void restoreConsole();
    void stopDrawing();

    static bool drmPublished(void *target, void *ref, IOService *fb, IONotifier *notifier);
    static void drmTimedOut(thread_call_param_t self, thread_call_param_t);
    void waitForDrm(IOService *provider);

    // the half-size mode: the compositor draws into fScaled[], the kernel doubles each frame into vram
    IODisplayModeID           fMode;
    IOLock                   *fScaleLock;
    IOBufferMemoryDescriptor *fScaled[2];
    IOBufferMemoryDescriptor *fShown;
    IOBufferMemoryDescriptor *fScaledAperture;
    IOMemoryDescriptor       *fVRAM;
    IOMemoryMap              *fVRAMMap;
    bool                      fShownValid;
    uint64_t                  fFlips;

    void nativeGeometry(uint32_t *w, uint32_t *h, uint32_t *rowBytes);
    bool scaledAvailable();
    bool allocateScaled();
    void freeScaled();

public:
    IOService * probe(IOService * provider, SInt32 * score) override;
    virtual bool start(IOService * provider) override;
    virtual void stop(IOService * provider) override;
    virtual void * getBaseAddress();
    virtual uint32_t getWidth();
    virtual uint32_t getHeight();
    virtual uint32_t getPitch();
    virtual uint32_t getDepth();

    virtual IOReturn enableController() override;
    // "PDGOPStopDrawing": a gpu driver is about to remap the BAR the firmware framebuffer is in
    virtual IOReturn callPlatformFunction(const OSSymbol *name, bool wait, void *p1, void *p2, void *p3,
                                          void *p4) override;
    // shutdown and restart give the screen back to the text console
    virtual IOReturn setAttribute(IOSelect attribute, uintptr_t value) override;
    // refuses clients once a gpu driver's framebuffer runs the same gpu
    virtual IOReturn newUserClient(task_t owningTask, void *security_id, UInt32 type,
                                   IOUserClient **clientH) override;

    virtual const char * getPixelFormats() override;
    virtual IOReturn getCurrentDisplayMode(IODisplayModeID * displayMode,
                                           IOIndex * depth) override;

    virtual IOReturn setDisplayMode(IODisplayModeID displayMode,
                                    IOIndex depth) override;

    virtual IODeviceMemory * getApertureRange(IOPixelAperture aperture) override;
    virtual IODeviceMemory * getVRAMRange(void) override;

    virtual IOReturn getInformationForDisplayMode(
        IODisplayModeID displayMode,
        IODisplayModeInformation * info) override;

    virtual UInt64 getPixelFormatsForDisplayMode(
        IODisplayModeID displayMode,
        IOIndex depth) override;

    virtual IOReturn getPixelInformation(
        IODisplayModeID displayMode, IOIndex depth,
        IOPixelAperture aperture, IOPixelInformation * info ) override;

    virtual IOReturn getDisplayModes(IODisplayModeID * allDisplayModes) override;

    bool scaledActive();
    void scaledInfo(uint64_t *w, uint64_t *h, uint64_t *rowBytes);
    IOBufferMemoryDescriptor *scaledBuffer(uint32_t index);
    IOReturn presentScaled(uint32_t index, uint64_t *sequence);

    virtual IOItemCount getDisplayModeCount( void ) override;
};
