/*
 * Raw HID event queue, shared by the USB and PS/2 drivers because there can
 * only be one /dev node per queue. The node names keep their "usb_" prefix
 * because that is what the X input driver and the wlroots backend open.
 */
#include "PDHIDEventQueue.h"

#include <IOKit/IOLib.h>
#include <libkern/OSAtomic.h>
#include <IOKit/IOService.h>
#include <kern/thread_call.h>
#include <pexpert/pexpert.h>
#include <miscfs/devfs/devfs.h>
#include <sys/conf.h>
#include <sys/errno.h>
#include <sys/fcntl.h>
#include <sys/select.h>
#include <sys/uio.h>

extern "C" int devfs_is_ready(void);
extern "C" void cons_cinput(char ch);
extern "C" int cdevsw_setkqueueok(int, const struct cdevsw *, int);
#ifndef CDEVSW_SELECT_KQUEUE
#define CDEVSW_SELECT_KQUEUE 0x01
#endif

#define DEADKEY kPDHIDNoADBCode

static const UInt8 gUSBToADB[] = {
    DEADKEY, DEADKEY, DEADKEY, DEADKEY,
    0x00, 0x0b, 0x08, 0x02, 0x0e, 0x03, 0x05, 0x04, 0x22, 0x26, 0x28, 0x25,
    0x2e, 0x2d, 0x1f, 0x23, 0x0c, 0x0f, 0x01, 0x11, 0x20, 0x09, 0x0d, 0x07,
    0x10, 0x06, 0x12, 0x13, 0x14, 0x15, 0x17, 0x16, 0x1a, 0x1c, 0x19, 0x1d,
    0x24, 0x35, 0x33, 0x30, 0x31, 0x1b, 0x18, 0x21, 0x1e, 0x2a, 0x2a, 0x29,
    0x27, 0x32, 0x2b, 0x2f, 0x2c, 0x39, 0x7a, 0x78, 0x63, 0x76, 0x60, 0x61,
    0x62, 0x64, 0x65, 0x6d, 0x67, 0x6f, 0x69, 0x6b, 0x71, 0x72, 0x73, 0x74,
    0x75, 0x77, 0x79, 0x7c, 0x7b, 0x7d, 0x7e, 0x47, 0x4b, 0x43, 0x4e, 0x45,
    0x4c, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5b, 0x5c, 0x52, 0x41,
    0x0a, 0x6e, 0x7f, 0x51, 0x69, 0x6b, 0x71, 0x6a, 0x40, 0x4f, 0x50, 0x5a,
    DEADKEY, DEADKEY, DEADKEY, DEADKEY, DEADKEY, 0x72,
};

/* Usages 0xE0-0xE7: L/R control, shift, alt, gui. */
static const UInt8 gUSBModToADB[8] = {
    0x3b, 0x38, 0x3a, 0x37, 0x3e, 0x3c, 0x3d, 0x36
};

UInt8
PDHIDUsageToADB(UInt8 usage)
{
    if (usage >= 0xE0 && usage <= 0xE7)
        return gUSBModToADB[usage - 0xE0];
    if (usage >= sizeof(gUSBToADB) / sizeof(gUSBToADB[0]))
        return kPDHIDNoADBCode;
    return gUSBToADB[usage];
}

static IOLock *gKbdLock;
static UInt32 gKbdSequence;
static UInt32 gKbdReadIndex;
static UInt32 gKbdWriteIndex;
static PDHIDKbdEvent gKbdEvents[64];
static struct selinfo gKbdSel;

// console side, guarded by gKbdLock and drained by gConsoleCall
static thread_call_t gConsoleCall;
static UInt8 gModifiers;
static UInt8 gLockLEDs;
static bool gLEDsDirty;
static UInt32 gConsReadIndex;
static UInt32 gConsWriteIndex;
static char gConsBytes[256];

struct PDHIDLEDEntry {
    PDHIDLEDHandler handler;
    void *target;
};

static IOLock *gLEDLock;
static PDHIDLEDEntry gLEDHandlers[8];

static UInt8 gNextMouseIndex;

static IOLock *gMouseLock;
static UInt32 gMouseSequence;
static UInt32 gMouseReadIndex;
static UInt32 gMouseWriteIndex;
static PDHIDMouseEvent gMouseEvents[64];
static struct selinfo gMouseSel;

static IOLock *gNodeLock;
static thread_call_t gNodeCall;

static void pd_hid_console_work(thread_call_param_t, thread_call_param_t);
static void pd_hid_nodes_work(thread_call_param_t, thread_call_param_t);

// made as the kext loads, before any driver can call in from its own thread
static struct PDHIDInit {
    PDHIDInit()
    {
        gNodeLock = IOLockAlloc();
        gKbdLock = IOLockAlloc();
        gLEDLock = IOLockAlloc();
        gMouseLock = IOLockAlloc();
        gConsoleCall = thread_call_allocate(pd_hid_console_work, NULL);
        gNodeCall = thread_call_allocate(pd_hid_nodes_work, NULL);
    }
} gInit;

static int pd_hid_open(dev_t, int, int, struct proc *) { return 0; }
static int pd_hid_close(dev_t, int, int, struct proc *) { return 0; }

/* spec_open() calls d_open on every open but spec_close() only reaches d_close
 * once vcount() drops to zero, so this tracks "somebody has it open" rather
 * than a balanced count. */
static volatile bool gKbdGrabbed;

static int
pd_hid_kbd_open(dev_t, int, int, struct proc *)
{
    gKbdGrabbed = true;
    return 0;
}

static int
pd_hid_kbd_close(dev_t, int, int, struct proc *)
{
    gKbdGrabbed = false;
    return 0;
}

bool
PDHIDKeyboardIsGrabbed(void)
{
    return gKbdGrabbed;
}

static int
pd_hid_kbd_read(dev_t, struct uio *uio, int)
{
    PDHIDKbdEvent event;
    int error = 0;

    if (uio_resid(uio) < (user_ssize_t)sizeof(event)) return EINVAL;

    IOLockLock(gKbdLock);
    if (gKbdReadIndex == gKbdWriteIndex) {
        error = EAGAIN;
    } else {
        event = gKbdEvents[gKbdReadIndex % (UInt32)(sizeof(gKbdEvents) / sizeof(gKbdEvents[0]))];
        gKbdReadIndex++;
    }
    IOLockUnlock(gKbdLock);

    if (error) return error;
    return uiomove((const char *)&event, (int)sizeof(event), uio);
}

static int
pd_hid_mouse_read(dev_t, struct uio *uio, int)
{
    PDHIDMouseEvent event;
    int error = 0;

    if (uio_resid(uio) < (user_ssize_t)sizeof(event)) return EINVAL;

    IOLockLock(gMouseLock);
    if (gMouseReadIndex == gMouseWriteIndex) {
        error = EAGAIN;
    } else {
        event = gMouseEvents[gMouseReadIndex % (UInt32)(sizeof(gMouseEvents) / sizeof(gMouseEvents[0]))];
        gMouseReadIndex++;
    }
    IOLockUnlock(gMouseLock);

    if (error) return error;
    return uiomove((const char *)&event, (int)sizeof(event), uio);
}

// lets the compositor wake on an event instead of polling the queue on a timer. With
// CDEVSW_SELECT_KQUEUE the return is the byte count ready
static int
pd_hid_select(IOLock *lock, UInt32 *readIndex, UInt32 *writeIndex, size_t eventSize,
              struct selinfo *sel, int which, void *wql, struct proc *p)
{
    int ready = 0;

    if (which != FREAD || !lock) return 0;
    IOLockLock(lock);
    if (*readIndex != *writeIndex)
        ready = (int)((*writeIndex - *readIndex) * eventSize);
    else
        selrecord(p, sel, wql);
    IOLockUnlock(lock);
    return ready;
}

static int
pd_hid_kbd_select(dev_t, int which, void *wql, struct proc *p)
{
    return pd_hid_select(gKbdLock, &gKbdReadIndex, &gKbdWriteIndex, sizeof(PDHIDKbdEvent),
                         &gKbdSel, which, wql, p);
}

static int
pd_hid_mouse_select(dev_t, int which, void *wql, struct proc *p)
{
    return pd_hid_select(gMouseLock, &gMouseReadIndex, &gMouseWriteIndex, sizeof(PDHIDMouseEvent),
                         &gMouseSel, which, wql, p);
}

static struct cdevsw pd_hid_kbd_cdevsw = {
    pd_hid_kbd_open, pd_hid_kbd_close, pd_hid_kbd_read, eno_rdwrt,
    eno_ioctl, eno_stop, eno_reset, 0, pd_hid_kbd_select, eno_mmap,
    eno_strat, eno_getc, eno_putc, 0
};

static struct cdevsw pd_hid_mouse_cdevsw = {
    pd_hid_open, pd_hid_close, pd_hid_mouse_read, eno_rdwrt,
    eno_ioctl, eno_stop, eno_reset, 0, pd_hid_mouse_select, eno_mmap,
    eno_strat, eno_getc, eno_putc, 0
};

// a node is made for the first driver that wants it and removed with the last one, all under gNodeLock,
// so drivers that start together share it. ps2_kbd and ps2_mouse are second names for the same queues
struct PDHIDNode {
    const char *name;
    struct cdevsw *sw;
    int *major;
    IOLock **lock;
    struct selinfo *sel;
    void *node;
    unsigned users;
};

enum { kKbdNode, kMouseNode, kPS2KbdNode, kPS2MouseNode, kNodeCount };

static int gKbdMajor = -1;
static int gMouseMajor = -1;
static PDHIDNode gNodes[kNodeCount] = {
    { "usb_hid_kbd", &pd_hid_kbd_cdevsw, &gKbdMajor, &gKbdLock, &gKbdSel, NULL, 0 },
    { "usb_hid_mouse", &pd_hid_mouse_cdevsw, &gMouseMajor, &gMouseLock, &gMouseSel, NULL, 0 },
    { "ps2_kbd", &pd_hid_kbd_cdevsw, &gKbdMajor, &gKbdLock, &gKbdSel, NULL, 0 },
    { "ps2_mouse", &pd_hid_mouse_cdevsw, &gMouseMajor, &gMouseLock, &gMouseSel, NULL, 0 },
};

// gNodeLock held
static void
pd_hid_nodes_update(void)
{
    // input drivers start before the root is mounted, look again until devfs is up
    if (!devfs_is_ready()) {
        AbsoluteTime deadline;
        clock_interval_to_deadline(100, kMillisecondScale, &deadline);
        thread_call_enter_delayed(gNodeCall, deadline);
        return;
    }
    for (unsigned i = 0; i < kNodeCount; i++) {
        PDHIDNode &n = gNodes[i];

        if (n.users && !n.node) {
            // a failure is not retried here, the next driver to start tries again
            if (*n.major < 0) {
                *n.major = cdevsw_add(-1, n.sw);
                if (*n.major >= 0) cdevsw_setkqueueok(*n.major, n.sw, CDEVSW_SELECT_KQUEUE);
            }
            if (*n.major >= 0) n.node = devfs_make_node(makedev(*n.major, 0), DEVFS_CHAR, 0, 0, 0666, "%s", n.name);
            IOLog("PDHIDEventQueue: %s /dev/%s\n", n.node ? "published" : "could not make", n.name);
        } else if (!n.users && n.node) {
            // a reader that has it open keeps its descriptor, and the next node leads to the same queue. The queue, its
            // lock and its selinfo are never freed. Who waits in select or kqueue wakes up and looks again
            devfs_remove(n.node);
            n.node = NULL;
            IOLockLock(*n.lock);
            selwakeup(n.sel);
            IOLockUnlock(*n.lock);
            IOLog("PDHIDEventQueue: removed /dev/%s\n", n.name);
        }
    }
}

static void
pd_hid_nodes_work(thread_call_param_t, thread_call_param_t)
{
    IOLockLock(gNodeLock);
    pd_hid_nodes_update();
    IOLockUnlock(gNodeLock);
}

static void pd_hid_watch_panel(void);

static void
pd_hid_node_use(unsigned node, bool use)
{
    pd_hid_watch_panel();
    IOLockLock(gNodeLock);
    if (use)
        gNodes[node].users++;
    else if (gNodes[node].users)
        gNodes[node].users--;
    pd_hid_nodes_update();
    IOLockUnlock(gNodeLock);
}

void
PDHIDPublishKeyboardDevice(void)
{
    pd_hid_node_use(kKbdNode, true);
}

void
PDHIDUnpublishKeyboardDevice(void)
{
    pd_hid_node_use(kKbdNode, false);
}

void
PDHIDPublishPS2KeyboardDevice(void)
{
    pd_hid_node_use(kKbdNode, true);
    pd_hid_node_use(kPS2KbdNode, true);
}

void
PDHIDUnpublishPS2KeyboardDevice(void)
{
    pd_hid_node_use(kPS2KbdNode, false);
    pd_hid_node_use(kKbdNode, false);
}

void
PDHIDPublishMouseDevice(void)
{
    pd_hid_node_use(kMouseNode, true);
}

void
PDHIDUnpublishMouseDevice(void)
{
    pd_hid_node_use(kMouseNode, false);
}

void
PDHIDPublishPS2MouseDevice(void)
{
    pd_hid_node_use(kMouseNode, true);
    pd_hid_node_use(kPS2MouseNode, true);
}

void
PDHIDUnpublishPS2MouseDevice(void)
{
    pd_hid_node_use(kPS2MouseNode, false);
    pd_hid_node_use(kMouseNode, false);
}

UInt8
PDHIDAllocateMouseIndex(void)
{
    IOLockLock(gNodeLock);
    UInt8 index = gNextMouseIndex++;
    IOLockUnlock(gNodeLock);
    return index;
}

// US layout for keyboard page usages 0x04-0x38 (HID Usage Tables 1.12, section 10)
static const char gUsageToASCII[2][0x39] = {
    {
        0, 0, 0, 0,
        'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l', 'm',
        'n', 'o', 'p', 'q', 'r', 's', 't', 'u', 'v', 'w', 'x', 'y', 'z',
        '1', '2', '3', '4', '5', '6', '7', '8', '9', '0',
        '\r', 0x1b, 0x7f, '\t', ' ', '-', '=', '[', ']', '\\', '#', ';', '\'', '`', ',', '.', '/',
    },
    {
        0, 0, 0, 0,
        'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M',
        'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z',
        '!', '@', '#', '$', '%', '^', '&', '*', '(', ')',
        '\r', 0x1b, 0x7f, '\t', ' ', '_', '+', '{', '}', '|', '~', ':', '"', '~', '<', '>', '?',
    },
};

// keypad usages 0x54-0x63 with Num Lock on
static const char gKeypadToASCII[] = "/*-+\r1234567890.";

// gKbdLock held
static void
pd_hid_console_put(const char *bytes, unsigned count)
{
    const UInt32 size = (UInt32)sizeof(gConsBytes);

    for (unsigned i = 0; i < count; i++) {
        if (gConsWriteIndex - gConsReadIndex >= size) return;
        gConsBytes[gConsWriteIndex % size] = bytes[i];
        gConsWriteIndex++;
    }
}

// gKbdLock held, returns true when bytes or LED changes are queued for the thread call
static bool
pd_hid_console_key(UInt8 usage, bool down)
{
    const char *esc = NULL;
    bool shift, ctrl;

    if (usage >= 0xE0 && usage <= 0xE7) {
        if (down)
            gModifiers |= (UInt8)(1U << (usage - 0xE0));
        else
            gModifiers &= (UInt8)~(1U << (usage - 0xE0));
        return false;
    }
    if (!down) return false;

    if (usage == 0x39 || usage == 0x53 || usage == 0x47) {
        gLockLEDs ^= usage == 0x39 ? kPDHIDLEDCapsLock : usage == 0x53 ? kPDHIDLEDNumLock : kPDHIDLEDScrollLock;
        gLEDsDirty = true;
        return true;
    }
    if (gKbdGrabbed) return false;

    shift = (gModifiers & 0x22) != 0;
    ctrl = (gModifiers & 0x11) != 0;

    if (usage >= 0x04 && usage < 0x39) {
        char c = gUsageToASCII[shift ? 1 : 0][usage];

        if (usage <= 0x1D && (gLockLEDs & kPDHIDLEDCapsLock))
            c = gUsageToASCII[shift ? 0 : 1][usage];
        if (ctrl) {
            if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
            if (c >= '@' && c <= '_')
                c = (char)(c & 0x1f);
            else if (c == ' ')
                c = 0;
            else if (c == '/' || c == '?')
                c = 0x1f;
        }
        pd_hid_console_put(&c, 1);
        return true;
    }
    if (usage >= 0x54 && usage <= 0x63) {
        if (usage != 0x58 && !(gLockLEDs & kPDHIDLEDNumLock)) return false;
        pd_hid_console_put(&gKeypadToASCII[usage - 0x54], 1);
        return true;
    }

    // ANSI cursor and editing sequences as xterm sends them
    switch (usage) {
    case 0x4F: esc = "\033[C"; break;
    case 0x50: esc = "\033[D"; break;
    case 0x51: esc = "\033[B"; break;
    case 0x52: esc = "\033[A"; break;
    case 0x4A: esc = "\033[H"; break;
    case 0x4D: esc = "\033[F"; break;
    case 0x49: esc = "\033[2~"; break;
    case 0x4C: esc = "\033[3~"; break;
    case 0x4B: esc = "\033[5~"; break;
    case 0x4E: esc = "\033[6~"; break;
    default: return false;
    }
    pd_hid_console_put(esc, (unsigned)strlen(esc));
    return true;
}

static void
pd_hid_console_work(thread_call_param_t, thread_call_param_t)
{
    char bytes[32];

    for (;;) {
        unsigned count = 0;
        bool leds;
        UInt8 state;

        IOLockLock(gKbdLock);
        while (count < sizeof(bytes) && gConsReadIndex != gConsWriteIndex) {
            bytes[count++] = gConsBytes[gConsReadIndex % (UInt32)sizeof(gConsBytes)];
            gConsReadIndex++;
        }
        leds = gLEDsDirty;
        gLEDsDirty = false;
        state = gLockLEDs;
        IOLockUnlock(gKbdLock);

        if (!count && !leds) break;

        // cons_cinput takes the tty mutex and echoes, so it runs here and never in a driver's path
        for (unsigned i = 0; i < count; i++) {
            cons_cinput(bytes[i]);
        }

        if (leds) {
            IOLockLock(gLEDLock);
            for (unsigned i = 0; i < sizeof(gLEDHandlers) / sizeof(gLEDHandlers[0]); i++) {
                if (gLEDHandlers[i].handler) gLEDHandlers[i].handler(gLEDHandlers[i].target, state);
            }
            IOLockUnlock(gLEDLock);
        }
    }
}

bool
PDHIDRegisterLEDHandler(PDHIDLEDHandler handler, void *target)
{
    bool ok = false;

    if (!handler) return false;

    IOLockLock(gLEDLock);
    for (unsigned i = 0; i < sizeof(gLEDHandlers) / sizeof(gLEDHandlers[0]); i++) {
        if (gLEDHandlers[i].handler) continue;
        gLEDHandlers[i].handler = handler;
        gLEDHandlers[i].target = target;
        ok = true;
        break;
    }
    IOLockUnlock(gLEDLock);

    // a keyboard plugged in later picks up the current lock state
    if (ok) {
        IOLockLock(gKbdLock);
        gLEDsDirty = true;
        IOLockUnlock(gKbdLock);
        thread_call_enter(gConsoleCall);
    }
    return ok;
}

void
PDHIDUnregisterLEDHandler(PDHIDLEDHandler handler, void *target)
{
    IOLockLock(gLEDLock);
    for (unsigned i = 0; i < sizeof(gLEDHandlers) / sizeof(gLEDHandlers[0]); i++) {
        if (gLEDHandlers[i].handler != handler || gLEDHandlers[i].target != target) continue;
        gLEDHandlers[i].handler = NULL;
        gLEDHandlers[i].target = NULL;
    }
    IOLockUnlock(gLEDLock);
}

UInt8
PDHIDKeyboardLEDState(void)
{
    return gLockLEDs;
}

// the built-in panel's nub (PDDisplayPanel). A dark screen comes back with any key or movement, and the panel's
// driver takes the brightness keys. It stays for good once it is there
static IOService *volatile gPanel;
static const OSSymbol *gPanelActivity, *gPanelKey;

static bool
pd_hid_panel_found(void *, void *, IOService *service, IONotifier *)
{
    if (gPanel == NULL) {
        service->retain();
        OSSynchronizeIO();
        gPanel = service;
    }
    return true;
}

static void
pd_hid_watch_panel(void)
{
    static UInt32 once;
    OSDictionary *match;

    if (!OSCompareAndSwap(0, 1, &once)) return;
    gPanelActivity = OSSymbol::withCStringNoCopy("PDPanelActivity");
    gPanelKey = OSSymbol::withCStringNoCopy("PDPanelBrightnessKey");
    match = IOService::serviceMatching("PDDisplayPanel");
    if (match == NULL) return;
    (void)IOService::addMatchingNotification(gIOFirstPublishNotification, match, pd_hid_panel_found, NULL);
    match->release();
}

static void
pd_hid_activity(void)
{
    IOService *panel = gPanel;

    if (panel != NULL) panel->callPlatformFunction(gPanelActivity, false, NULL, NULL, NULL, NULL);
}

void
PDHIDBrightnessKey(bool up, bool down)
{
    IOService *panel = gPanel;

    if (PDHIDKeyLog()) IOLog("PDHID: brightness %s %s\n", up ? "up" : "down", down ? "pressed" : "released");
    if (panel == NULL) return;
    panel->callPlatformFunction(gPanelKey, false, (void *)(uintptr_t)up, (void *)(uintptr_t)down, NULL, NULL);
}

bool
PDHIDKeyLog(void)
{
    static int on = -1;

    if (on < 0) {
        int value = 0;
        PE_parse_boot_argn("pdkeylog", &value, sizeof(value));
        on = value != 0;
    }
    return on != 0;
}

void
PDHIDPushKeyboardEvent(UInt8 usage, bool down)
{
    PDHIDKbdEvent event;
    UInt32 slot;
    bool kick;

    event.sequence = ++gKbdSequence;
    event.usage = usage;
    event.down = down ? 1 : 0;
    event.reserved[0] = event.reserved[1] = 0;
    pd_hid_activity();

    IOLockLock(gKbdLock);
    slot = gKbdWriteIndex % (UInt32)(sizeof(gKbdEvents) / sizeof(gKbdEvents[0]));
    gKbdEvents[slot] = event;
    gKbdWriteIndex++;
    if (gKbdWriteIndex - gKbdReadIndex > (UInt32)(sizeof(gKbdEvents) / sizeof(gKbdEvents[0])))
        gKbdReadIndex = gKbdWriteIndex - (UInt32)(sizeof(gKbdEvents) / sizeof(gKbdEvents[0]));
    kick = pd_hid_console_key(usage, down);
    selwakeup(&gKbdSel);
    IOLockUnlock(gKbdLock);

    if (kick) thread_call_enter(gConsoleCall);
}

static void
pd_hid_mouse_enqueue(PDHIDMouseEvent &event)
{
    UInt32 slot;

    pd_hid_activity();
    IOLockLock(gMouseLock);
    event.sequence = ++gMouseSequence;
    slot = gMouseWriteIndex % (UInt32)(sizeof(gMouseEvents) / sizeof(gMouseEvents[0]));
    gMouseEvents[slot] = event;
    gMouseWriteIndex++;
    if (gMouseWriteIndex - gMouseReadIndex > (UInt32)(sizeof(gMouseEvents) / sizeof(gMouseEvents[0])))
        gMouseReadIndex = gMouseWriteIndex - (UInt32)(sizeof(gMouseEvents) / sizeof(gMouseEvents[0]));
    selwakeup(&gMouseSel);
    IOLockUnlock(gMouseLock);
}

void
PDHIDPushMouseEvent(UInt8 mouseIndex, UInt8 buttons, SInt8 dx, SInt8 dy, SInt8 wheel)
{
    PDHIDMouseEvent event;

    bzero(&event, sizeof(event));
    event.mouseIndex = mouseIndex;
    event.buttons = buttons;
    event.dx = dx;
    event.dy = dy;
    event.wheel = wheel;
    pd_hid_mouse_enqueue(event);
}

void
PDHIDPushAbsoluteMouseEvent(UInt8 mouseIndex, UInt8 buttons, UInt16 x, UInt16 y, SInt8 wheel)
{
    PDHIDMouseEvent event;

    bzero(&event, sizeof(event));
    event.mouseIndex = mouseIndex;
    event.buttons = buttons;
    bcopy(&x, &event.dx, sizeof(x));
    event.wheel = wheel;
    event.flags = kPDHIDMouseAbsolute;
    event.absY = y;
    pd_hid_mouse_enqueue(event);
}
