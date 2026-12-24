// Carbon.c - text input sources, keyboard state, TSM documents and theme drawing
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "Carbon.h"
#include "KeyLayouts.h"
#include <stdint.h>
#include <stddef.h>
#include <dlfcn.h>
#include <math.h>
#include <objc/runtime.h>
#include <objc/message.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

const CFStringRef kTISPropertyInputSourceCategory = CFSTR("TISPropertyInputSourceCategory");
const CFStringRef kTISPropertyInputSourceType = CFSTR("TISPropertyInputSourceType");
const CFStringRef kTISPropertyInputSourceIsASCIICapable = CFSTR("TISPropertyInputSourceIsASCIICapable");
const CFStringRef kTISPropertyInputSourceIsEnableCapable = CFSTR("TISPropertyInputSourceIsEnableCapable");
const CFStringRef kTISPropertyInputSourceIsSelectCapable = CFSTR("TISPropertyInputSourceIsSelectCapable");
const CFStringRef kTISPropertyInputSourceIsEnabled = CFSTR("TISPropertyInputSourceIsEnabled");
const CFStringRef kTISPropertyInputSourceIsSelected = CFSTR("TISPropertyInputSourceIsSelected");
const CFStringRef kTISPropertyInputSourceID = CFSTR("TISPropertyInputSourceID");
const CFStringRef kTISPropertyBundleID = CFSTR("TISPropertyBundleID");
const CFStringRef kTISPropertyInputModeID = CFSTR("TISPropertyInputModeID");
const CFStringRef kTISPropertyLocalizedName = CFSTR("TISPropertyLocalizedName");
const CFStringRef kTISPropertyInputSourceLanguages = CFSTR("TISPropertyInputSourceLanguages");
const CFStringRef kTISPropertyUnicodeKeyLayoutData = CFSTR("TISPropertyUnicodeKeyLayoutData");
const CFStringRef kTISPropertyIconRef = CFSTR("TISPropertyIconRef");
const CFStringRef kTISPropertyIconImageURL = CFSTR("TISPropertyIconImageURL");

const CFStringRef kTISCategoryKeyboardInputSource = CFSTR("TISCategoryKeyboardInputSource");
const CFStringRef kTISCategoryPaletteInputSource = CFSTR("TISCategoryPaletteInputSource");
const CFStringRef kTISCategoryInkInputSource = CFSTR("TISCategoryInkInputSource");

const CFStringRef kTISTypeKeyboardLayout = CFSTR("TISTypeKeyboardLayout");
const CFStringRef kTISTypeKeyboardInputMethodWithoutModes = CFSTR("TISTypeKeyboardInputMethodWithoutModes");
const CFStringRef kTISTypeKeyboardInputMethodModeEnabled = CFSTR("TISTypeKeyboardInputMethodModeEnabled");
const CFStringRef kTISTypeKeyboardInputMode = CFSTR("TISTypeKeyboardInputMode");
const CFStringRef kTISTypeCharacterPalette = CFSTR("TISTypeCharacterPalette");
const CFStringRef kTISTypeKeyboardViewer = CFSTR("TISTypeKeyboardViewer");
const CFStringRef kTISTypeInk = CFSTR("TISTypeInk");

const CFStringRef kTISNotifySelectedKeyboardInputSourceChanged = CFSTR("AppleSelectedInputSourcesChangedNotification");
const CFStringRef kTISNotifyEnabledKeyboardInputSourcesChanged = CFSTR("AppleEnabledInputSourcesChangedNotification");

// an input source is its property dictionary, one per keyboard layout in KeyLayouts.c
static CFMutableDictionaryRef sources[kPDKeyLayoutCount];
static enum PDKeyLayout selected = kPDKeyLayoutUS;
static pthread_once_t sourcesOnce = PTHREAD_ONCE_INIT;
static pthread_mutex_t sourcesLock = PTHREAD_MUTEX_INITIALIZER;

// the selection is shared through com.apple.HIToolbox, under the keys macOS uses
#define kHIToolboxDomain CFSTR("com.apple.HIToolbox")
#define kCurrentLayoutKey CFSTR("AppleCurrentKeyboardLayoutInputSourceID")
#define kSelectedSourcesKey CFSTR("AppleSelectedInputSources")
// notify(3) name for processes without CoreFoundation, such as the compositor
#define kSelectedSourceNotifyName "com.apple.Carbon.TISNotifySelectedKeyboardInputSourceChanged"

// libnotify ships in libSystem without its header in this SDK
extern uint32_t notify_post(const char *name);
extern uint32_t notify_register_check(const char *name, int *out_token);
extern uint32_t notify_set_state(int token, uint64_t state);

static const struct {
    CFStringRef name;
    CFStringRef language;
} sourceInfo[kPDKeyLayoutCount] = {
    [kPDKeyLayoutUS] = { CFSTR("U.S."), CFSTR("en") },
    [kPDKeyLayoutGerman] = { CFSTR("German"), CFSTR("de") },
    [kPDKeyLayoutFrench] = { CFSTR("French"), CFSTR("fr") },
};

static CFStringRef CopySourceID(enum PDKeyLayout layout)
{
    return CFStringCreateWithFormat(kCFAllocatorDefault, NULL, CFSTR("com.apple.keylayout.%s"), PDKeyLayoutName(layout));
}

static enum PDKeyLayout LayoutForSourceID(CFStringRef sourceID, Boolean *found)
{
    for (int i = 0; i < kPDKeyLayoutCount; i++) {
        CFStringRef candidate = CopySourceID((enum PDKeyLayout)i);
        Boolean same = sourceID != NULL && CFEqual(candidate, sourceID);
        CFRelease(candidate);
        if (same) {
            *found = true;
            return (enum PDKeyLayout)i;
        }
    }
    *found = false;
    return kPDKeyLayoutUS;
}

// reads the selected layout the last TISSelectInputSource, in this or another process, saved
static void LoadSelection(void)
{
    CFPropertyListRef value;
    Boolean found = false;
    enum PDKeyLayout layout;

    CFPreferencesAppSynchronize(kHIToolboxDomain);
    value = CFPreferencesCopyAppValue(kCurrentLayoutKey, kHIToolboxDomain);
    if (value != NULL && CFGetTypeID(value) == CFStringGetTypeID()) {
        layout = LayoutForSourceID(value, &found);
        if (found)
            selected = layout;
    }
    if (value != NULL)
        CFRelease(value);
    for (int i = 0; i < kPDKeyLayoutCount; i++)
        CFDictionarySetValue(sources[i], kTISPropertyInputSourceIsSelected, i == (int)selected ? kCFBooleanTrue : kCFBooleanFalse);
}

// CFNotificationCenter is looked up when used, older CoreFoundation builds do not have it
static void (*addObserver)(CFNotificationCenterRef, const void *, CFNotificationCallback, CFStringRef, const void *,
                           CFNotificationSuspensionBehavior);
static void (*postNotification)(CFNotificationCenterRef, CFNotificationName, const void *, CFDictionaryRef, Boolean);

static CFNotificationCenterRef NotificationCenter(void)
{
    static CFNotificationCenterRef (*distributedCenter)(void);
    static Boolean looked;

    if (!looked) {
        distributedCenter = dlsym(RTLD_DEFAULT, "CFNotificationCenterGetDistributedCenter");
        addObserver = dlsym(RTLD_DEFAULT, "CFNotificationCenterAddObserver");
        postNotification = dlsym(RTLD_DEFAULT, "CFNotificationCenterPostNotification");
        looked = true;
    }
    return distributedCenter ? distributedCenter() : NULL;
}

static void SelectionChanged(CFNotificationCenterRef center, void *observer, CFStringRef name, const void *object, CFDictionaryRef userInfo)
{
    pthread_mutex_lock(&sourcesLock);
    LoadSelection();
    pthread_mutex_unlock(&sourcesLock);
}

static void CreateSources(void)
{
    for (int i = 0; i < kPDKeyLayoutCount; i++) {
        CFMutableDictionaryRef source = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks,
                                                                  &kCFTypeDictionaryValueCallBacks);
        CFStringRef sourceID = CopySourceID((enum PDKeyLayout)i);
        CFArrayRef languages = CFArrayCreate(kCFAllocatorDefault, (const void **)&sourceInfo[i].language, 1, &kCFTypeArrayCallBacks);
        CFDataRef layout = PDCreateKeyLayoutData((enum PDKeyLayout)i);

        CFDictionarySetValue(source, kTISPropertyInputSourceCategory, kTISCategoryKeyboardInputSource);
        CFDictionarySetValue(source, kTISPropertyInputSourceType, kTISTypeKeyboardLayout);
        CFDictionarySetValue(source, kTISPropertyInputSourceID, sourceID);
        CFDictionarySetValue(source, kTISPropertyLocalizedName, sourceInfo[i].name);
        CFDictionarySetValue(source, kTISPropertyInputSourceLanguages, languages);
        CFDictionarySetValue(source, kTISPropertyInputSourceIsASCIICapable, kCFBooleanTrue);
        CFDictionarySetValue(source, kTISPropertyInputSourceIsEnableCapable, kCFBooleanTrue);
        CFDictionarySetValue(source, kTISPropertyInputSourceIsSelectCapable, kCFBooleanTrue);
        CFDictionarySetValue(source, kTISPropertyInputSourceIsEnabled, kCFBooleanTrue);
        if (layout != NULL)
            CFDictionarySetValue(source, kTISPropertyUnicodeKeyLayoutData, layout);
        sources[i] = source;
        CFRelease(sourceID);
        CFRelease(languages);
        if (layout != NULL)
            CFRelease(layout);
    }
    LoadSelection();
    if (NotificationCenter() != NULL && addObserver != NULL)
        addObserver(NotificationCenter(), NULL, SelectionChanged, kTISNotifySelectedKeyboardInputSourceChanged, NULL,
                    CFNotificationSuspensionBehaviorDeliverImmediately);
}

static TISInputSourceRef SourceAt(int index)
{
    pthread_once(&sourcesOnce, CreateSources);
    return (TISInputSourceRef)sources[index];
}

static TISInputSourceRef CopySelectedSource(void)
{
    TISInputSourceRef source;

    pthread_once(&sourcesOnce, CreateSources);
    pthread_mutex_lock(&sourcesLock);
    source = (TISInputSourceRef)CFRetain(sources[selected]);
    pthread_mutex_unlock(&sourcesLock);
    return source;
}

static int IndexOfSource(TISInputSourceRef source)
{
    for (int i = 0; i < kPDKeyLayoutCount; i++) {
        if (SourceAt(i) == source)
            return i;
    }
    return -1;
}

CFTypeID TISInputSourceGetTypeID(void)
{
    return CFDictionaryGetTypeID();
}

void *TISGetInputSourceProperty(TISInputSourceRef inputSource, CFStringRef propertyKey)
{
    if (inputSource == NULL || propertyKey == NULL)
        return NULL;
    return (void *)CFDictionaryGetValue((CFDictionaryRef)inputSource, propertyKey);
}

// a source is listed when every property asked for has the value given
static Boolean SourceMatches(TISInputSourceRef source, CFDictionaryRef properties)
{
    CFIndex count;
    const void **keys, **values;
    Boolean matches = true;

    if (properties == NULL || (count = CFDictionaryGetCount(properties)) == 0)
        return true;
    keys = malloc(count * sizeof(void *));
    values = malloc(count * sizeof(void *));
    CFDictionaryGetKeysAndValues(properties, keys, values);
    for (CFIndex i = 0; i < count && matches; i++) {
        const void *have = CFDictionaryGetValue((CFDictionaryRef)source, keys[i]);
        matches = have != NULL && CFEqual(have, values[i]);
    }
    free(keys);
    free(values);
    return matches;
}

CFArrayRef TISCreateInputSourceList(CFDictionaryRef properties, Boolean includeAllInstalled)
{
    CFMutableArrayRef list = CFArrayCreateMutable(kCFAllocatorDefault, kPDKeyLayoutCount, &kCFTypeArrayCallBacks);

    pthread_once(&sourcesOnce, CreateSources);
    pthread_mutex_lock(&sourcesLock);
    for (int i = 0; i < kPDKeyLayoutCount; i++) {
        if (SourceMatches(SourceAt(i), properties))
            CFArrayAppendValue(list, SourceAt(i));
    }
    pthread_mutex_unlock(&sourcesLock);
    return list;
}

CFArrayRef TISCreateASCIICapableInputSourceList(void)
{
    return TISCreateInputSourceList(NULL, false);
}

// every source is a keyboard layout and ASCII capable, so all four ask for the selected one
TISInputSourceRef TISCopyCurrentKeyboardInputSource(void)
{
    return CopySelectedSource();
}

TISInputSourceRef TISCopyCurrentKeyboardLayoutInputSource(void)
{
    return CopySelectedSource();
}

TISInputSourceRef TISCopyCurrentASCIICapableKeyboardInputSource(void)
{
    return CopySelectedSource();
}

TISInputSourceRef TISCopyCurrentASCIICapableKeyboardLayoutInputSource(void)
{
    return CopySelectedSource();
}

// the layout for a language, nothing for languages without one, as on macOS
TISInputSourceRef TISCopyInputSourceForLanguage(CFStringRef language)
{
    if (language == NULL)
        return NULL;
    for (int i = 0; i < kPDKeyLayoutCount; i++) {
        if (CFStringHasPrefix(language, sourceInfo[i].language))
            return (TISInputSourceRef)CFRetain(SourceAt(i));
    }
    return NULL;
}

// no input method is active, so no layout override is in place
TISInputSourceRef TISCopyInputMethodKeyboardLayoutOverride(void)
{
    return NULL;
}

OSStatus TISSetInputMethodKeyboardLayoutOverride(TISInputSourceRef keyboardLayout)
{
    return IndexOfSource(keyboardLayout) >= 0 ? noErr : paramErr;
}

// saves the choice for every process and tells them, the compositor through notify(3)
OSStatus TISSelectInputSource(TISInputSourceRef inputSource)
{
    int index = IndexOfSource(inputSource);
    CFStringRef sourceID;
    CFMutableDictionaryRef entry;
    CFArrayRef selectedList;

    if (index < 0)
        return paramErr;
    sourceID = CopySourceID((enum PDKeyLayout)index);
    entry = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(entry, CFSTR("InputSourceKind"), CFSTR("Keyboard Layout"));
    CFDictionarySetValue(entry, CFSTR("KeyboardLayout Name"), sourceInfo[index].name);
    selectedList = CFArrayCreate(kCFAllocatorDefault, (const void **)&entry, 1, &kCFTypeArrayCallBacks);
    CFPreferencesSetAppValue(kCurrentLayoutKey, sourceID, kHIToolboxDomain);
    CFPreferencesSetAppValue(kSelectedSourcesKey, selectedList, kHIToolboxDomain);
    CFPreferencesAppSynchronize(kHIToolboxDomain);
    CFRelease(selectedList);
    CFRelease(entry);
    CFRelease(sourceID);

    pthread_mutex_lock(&sourcesLock);
    selected = (enum PDKeyLayout)index;
    for (int i = 0; i < kPDKeyLayoutCount; i++)
        CFDictionarySetValue(sources[i], kTISPropertyInputSourceIsSelected, i == index ? kCFBooleanTrue : kCFBooleanFalse);
    pthread_mutex_unlock(&sourcesLock);

    if (NotificationCenter() != NULL && postNotification != NULL)
        postNotification(NotificationCenter(), kTISNotifySelectedKeyboardInputSourceChanged, NULL, NULL, true);
    // the state carries the layout as one plus its index, the token stays open so notifyd keeps it
    static int token = -1;
    if (token >= 0 || notify_register_check(kSelectedSourceNotifyName, &token) == 0)
        notify_set_state(token, (uint64_t)index + 1);
    notify_post(kSelectedSourceNotifyName);
    return noErr;
}

// a keyboard layout stays selected until another is chosen
OSStatus TISDeselectInputSource(TISInputSourceRef inputSource)
{
    return paramErr;
}

OSStatus TISEnableInputSource(TISInputSourceRef inputSource)
{
    return IndexOfSource(inputSource) >= 0 ? noErr : paramErr;
}

OSStatus TISDisableInputSource(TISInputSourceRef inputSource)
{
    return paramErr;
}

// gestalt keyboard type 40 is the generic ANSI USB keyboard
UInt8 LMGetKbdType(void)
{
    return 40;
}

PhysicalKeyboardLayoutType KBGetLayoutType(SInt16 keyboardType)
{
    switch (keyboardType) {
    case 41:
    case 43:
        return kKeyboardISO;
    case 42:
        return kKeyboardJIS;
    }
    return kKeyboardANSI;
}

// the event system's modifier state is AppKit's, so read it there when AppKit is loaded
UInt32 GetCurrentEventKeyModifiers(void)
{
    Class event = objc_getClass("NSEvent");
    unsigned long flags;
    UInt32 modifiers = 0;

    if (event == Nil)
        return 0;
    flags = ((unsigned long (*)(id, SEL))objc_msgSend)((id)event, sel_registerName("modifierFlags"));
    if (flags & (1UL << 16))
        modifiers |= alphaLock;
    if (flags & (1UL << 17))
        modifiers |= shiftKey;
    if (flags & (1UL << 18))
        modifiers |= controlKey;
    if (flags & (1UL << 19))
        modifiers |= optionKey;
    if (flags & (1UL << 20))
        modifiers |= cmdKey;
    if (flags & (1UL << 21))
        modifiers |= kEventKeyModifierNumLockMask;
    if (flags & (1UL << 23))
        modifiers |= kEventKeyModifierFnMask;
    return modifiers;
}

UInt32 GetCurrentKeyModifiers(void)
{
    return GetCurrentEventKeyModifiers();
}

// one bit per virtual key code, code k at byte k >> 3, bit k & 7, from what AppKit has seen
void GetKeys(KeyMap theKeys)
{
    Class event = objc_getClass("NSEvent");
    SEL copy = sel_registerName("_copyPressedKeys:");

    memset(theKeys, 0, sizeof(KeyMap));
    if (event != Nil && class_respondsToSelector(object_getClass((id)event), copy))
        ((void (*)(id, SEL, UInt8 *))objc_msgSend)((id)event, copy, (UInt8 *)theKeys);
}

static pthread_mutex_t secureInputLock = PTHREAD_MUTEX_INITIALIZER;
static int secureInputCount;

// a count, as on macOS, every enable needs a matching disable
OSStatus EnableSecureEventInput(void)
{
    pthread_mutex_lock(&secureInputLock);
    secureInputCount++;
    pthread_mutex_unlock(&secureInputLock);
    return noErr;
}

OSStatus DisableSecureEventInput(void)
{
    pthread_mutex_lock(&secureInputLock);
    if (secureInputCount > 0)
        secureInputCount--;
    pthread_mutex_unlock(&secureInputLock);
    return noErr;
}

Boolean IsSecureEventInputEnabled(void)
{
    return secureInputCount > 0;
}

// one document stands for the focused text input, its properties are byte copies keyed by tag
struct OpaqueTSMDocumentID {
    CFMutableDictionaryRef properties;
};

static struct OpaqueTSMDocumentID activeDocument;
static pthread_mutex_t documentLock = PTHREAD_MUTEX_INITIALIZER;

TSMDocumentID TSMGetActiveDocument(void)
{
    return &activeDocument;
}

OSStatus TSMSetDocumentProperty(TSMDocumentID docID, OSType propertyTag, UInt32 propertySize, void *propertyData)
{
    CFNumberRef key;
    CFDataRef value;

    if (docID == NULL || (propertySize != 0 && propertyData == NULL))
        return paramErr;
    key = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &propertyTag);
    value = CFDataCreate(kCFAllocatorDefault, propertyData, propertySize);
    pthread_mutex_lock(&documentLock);
    if (docID->properties == NULL)
        docID->properties = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(docID->properties, key, value);
    pthread_mutex_unlock(&documentLock);
    CFRelease(key);
    CFRelease(value);
    return noErr;
}

OSStatus TSMGetDocumentProperty(TSMDocumentID docID, OSType propertyTag, UInt32 bufferSize, UInt32 *actualSize, void *propertyBuffer)
{
    CFNumberRef key;
    CFDataRef value = NULL;
    OSStatus status = tsmDocPropertyNotFoundErr;

    if (docID == NULL)
        return paramErr;
    key = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &propertyTag);
    pthread_mutex_lock(&documentLock);
    if (docID->properties != NULL)
        value = CFDictionaryGetValue(docID->properties, key);
    if (value != NULL) {
        UInt32 length = (UInt32)CFDataGetLength(value);
        if (actualSize != NULL)
            *actualSize = length;
        if (propertyBuffer != NULL)
            memcpy(propertyBuffer, CFDataGetBytePtr(value), length < bufferSize ? length : bufferSize);
        status = noErr;
    }
    pthread_mutex_unlock(&documentLock);
    CFRelease(key);
    return status;
}

OSStatus TSMRemoveDocumentProperty(TSMDocumentID docID, OSType propertyTag)
{
    CFNumberRef key;
    OSStatus status = tsmDocPropertyNotFoundErr;

    if (docID == NULL)
        return paramErr;
    key = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &propertyTag);
    pthread_mutex_lock(&documentLock);
    if (docID->properties != NULL && CFDictionaryContainsKey(docID->properties, key)) {
        CFDictionaryRemoveValue(docID->properties, key);
        status = noErr;
    }
    pthread_mutex_unlock(&documentLock);
    CFRelease(key);
    return status;
}

// the Aqua metrics macOS reports for regular-size controls
OSStatus GetThemeMetric(ThemeMetric metric, SInt32 *outMetric)
{
    SInt32 value;

    if (outMetric == NULL)
        return paramErr;
    switch (metric) {
    case kThemeMetricScrollBarWidth: value = 15; break;
    case kThemeMetricSmallScrollBarWidth: value = 11; break;
    case kThemeMetricCheckBoxHeight: value = 14; break;
    case kThemeMetricCheckBoxWidth: value = 14; break;
    case kThemeMetricSmallCheckBoxHeight: value = 12; break;
    case kThemeMetricSmallCheckBoxWidth: value = 12; break;
    case kThemeMetricRadioButtonHeight: value = 16; break;
    case kThemeMetricRadioButtonWidth: value = 16; break;
    case kThemeMetricSmallRadioButtonHeight: value = 13; break;
    case kThemeMetricSmallRadioButtonWidth: value = 13; break;
    case kThemeMetricEditTextWhitespace: value = 2; break;
    case kThemeMetricEditTextFrameOutset: value = 1; break;
    case kThemeMetricListBoxFrameOutset: value = 1; break;
    case kThemeMetricFocusRectOutset: value = 4; break;
    case kThemeMetricImageWellThickness: value = 3; break;
    case kThemeMetricScrollBarOverlap: value = 1; break;
    case kThemeMetricLargeTabHeight: value = 23; break;
    case kThemeMetricLargeTabCapsWidth: value = 8; break;
    case kThemeMetricSmallTabHeight: value = 19; break;
    case kThemeMetricSmallTabCapsWidth: value = 5; break;
    case kThemeMetricPushButtonHeight: value = 20; break;
    case kThemeMetricSmallPushButtonHeight: value = 17; break;
    case kThemeMetricListHeaderHeight: value = 17; break;
    case kThemeMetricDisclosureTriangleHeight: value = 13; break;
    case kThemeMetricDisclosureTriangleWidth: value = 13; break;
    case kThemeMetricLittleArrowsHeight: value = 22; break;
    case kThemeMetricLittleArrowsWidth: value = 13; break;
    case kThemeMetricPopupButtonHeight: value = 20; break;
    case kThemeMetricSmallPopupButtonHeight: value = 17; break;
    case kThemeMetricPullDownHeight: value = 20; break;
    case kThemeMetricSmallPullDownHeight: value = 17; break;
    case kThemeMetricLargeProgressBarThickness: value = 16; break;
    case kThemeMetricNormalProgressBarThickness: value = 14; break;
    case kThemeMetricProgressBarShadowOutset: value = 1; break;
    case kThemeMetricSmallProgressBarShadowOutset: value = 1; break;
    case kThemeMetricResizeControlHeight: value = 15; break;
    case kThemeMetricSmallResizeControlHeight: value = 11; break;
    case kThemeMetricLargeRoundButtonSize: value = 25; break;
    case kThemeMetricHSliderHeight: value = 15; break;
    case kThemeMetricHSliderTickHeight: value = 4; break;
    case kThemeMetricVSliderWidth: value = 15; break;
    case kThemeMetricVSliderTickWidth: value = 4; break;
    case kThemeMetricTitleBarControlsHeight: value = 14; break;
    case kThemeMetricPrimaryGroupBoxContentInset: value = 16; break;
    case kThemeMetricSecondaryGroupBoxContentInset: value = 12; break;
    case kThemeMetricMenuMarkColumnWidth: value = 16; break;
    case kThemeMetricMenuExcludedMarkColumnWidth: value = 16; break;
    case kThemeMetricMenuMarkIndent: value = 5; break;
    case kThemeMetricMenuTextLeadingEdgeMargin: value = 5; break;
    case kThemeMetricMenuTextTrailingEdgeMargin: value = 15; break;
    case kThemeMetricMenuIndentWidth: value = 12; break;
    case kThemeMetricMenuIconTrailingEdgeMargin: value = 5; break;
    default:
        *outMetric = 0;
        return paramErr;
    }
    *outMetric = value;
    return noErr;
}

static void AddRoundedRect(CGContextRef context, CGRect rect, CGFloat radius)
{
    CGFloat minX = CGRectGetMinX(rect), maxX = CGRectGetMaxX(rect);
    CGFloat minY = CGRectGetMinY(rect), maxY = CGRectGetMaxY(rect);

    if (radius > rect.size.width / 2)
        radius = rect.size.width / 2;
    if (radius > rect.size.height / 2)
        radius = rect.size.height / 2;
    CGContextMoveToPoint(context, minX + radius, minY);
    CGContextAddArcToPoint(context, maxX, minY, maxX, maxY, radius);
    CGContextAddArcToPoint(context, maxX, maxY, minX, maxY, radius);
    CGContextAddArcToPoint(context, minX, maxY, minX, minY, radius);
    CGContextAddArcToPoint(context, minX, minY, maxX, minY, radius);
    CGContextClosePath(context);
}

// a flat Aqua-style bezel: white face, grey border, accent fill when on or default, darker when pressed
OSStatus HIThemeDrawButton(const HIRect *inBounds, const HIThemeButtonDrawInfo *inDrawInfo, CGContextRef inContext,
                           HIThemeOrientation inOrientation, HIRect *outLabelRect)
{
    CGRect rect;
    CGFloat radius = 5;
    Boolean on, pressed, disabled, round = false;
    CGFloat face[4] = { 1, 1, 1, 1 };
    CGFloat border[4] = { 0.70, 0.70, 0.70, 1 };

    if (inBounds == NULL || inDrawInfo == NULL)
        return paramErr;
    rect = CGRectInset(*inBounds, 0.5, 0.5);
    on = inDrawInfo->value == kThemeButtonOn || inDrawInfo->value == kThemeButtonMixed ||
         (inDrawInfo->adornment & kThemeAdornmentDefault);
    pressed = inDrawInfo->state == kThemeStatePressed;
    disabled = inDrawInfo->state == kThemeStateUnavailable || inDrawInfo->state == kThemeStateUnavailableInactive;

    switch (inDrawInfo->kind) {
    case kThemeCheckBox:
    case kThemeSmallCheckBox:
    case kThemeMiniCheckBox:
        radius = 3;
        break;
    case kThemeRadioButton:
    case kThemeSmallRadioButton:
    case kThemeMiniRadioButton:
    case kThemeRoundButton:
    case kThemeLargeRoundButton:
        round = true;
        break;
    case kThemeBevelButton:
    case kThemeSmallBevelButton:
    case kThemeLargeBevelButton:
    case kThemeListHeaderButton:
        radius = 2;
        break;
    }
    if (on && inDrawInfo->kind != kThemeListHeaderButton) {
        face[0] = 0.0, face[1] = 0.48, face[2] = 1.0;
        border[0] = 0.0, border[1] = 0.40, border[2] = 0.85;
    }
    if (pressed) {
        for (int i = 0; i < 3; i++) {
            face[i] *= 0.85;
            border[i] *= 0.85;
        }
    }
    if (disabled)
        face[3] = border[3] = 0.5;

    CGContextSaveGState(inContext);
    if (round)
        CGContextAddEllipseInRect(inContext, rect);
    else
        AddRoundedRect(inContext, rect, radius);
    CGContextSetRGBFillColor(inContext, face[0], face[1], face[2], face[3]);
    CGContextFillPath(inContext);
    if (round)
        CGContextAddEllipseInRect(inContext, rect);
    else
        AddRoundedRect(inContext, rect, radius);
    CGContextSetRGBStrokeColor(inContext, border[0], border[1], border[2], border[3]);
    CGContextSetLineWidth(inContext, 1);
    CGContextStrokePath(inContext);
    if (inDrawInfo->adornment & kThemeAdornmentFocus) {
        AddRoundedRect(inContext, CGRectInset(*inBounds, -2, -2), radius + 2);
        CGContextSetRGBStrokeColor(inContext, 0.0, 0.48, 1.0, 0.5);
        CGContextSetLineWidth(inContext, 3);
        CGContextStrokePath(inContext);
    }
    CGContextRestoreGState(inContext);

    if (outLabelRect != NULL)
        *outLabelRect = CGRectInset(*inBounds, round ? inBounds->size.width / 4 : 8, 2);
    return noErr;
}

#ifndef MAX
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#endif

_Static_assert(sizeof(HIThemeButtonDrawInfo) == 30 && offsetof(HIThemeButtonDrawInfo, animation) == 14, "button info layout");
_Static_assert(sizeof(HIThemeGrowBoxDrawInfo) == 18 && offsetof(HIThemeGrowBoxDrawInfo, size) == 14, "grow box info layout");
_Static_assert(sizeof(HIThemeFrameDrawInfo) == 14 && offsetof(HIThemeFrameDrawInfo, isFocused) == 12, "frame info layout");
_Static_assert(sizeof(HIThemeGroupBoxDrawInfo) == 12 && offsetof(HIThemeGroupBoxDrawInfo, kind) == 8, "group box info layout");
_Static_assert(sizeof(HIThemeSeparatorDrawInfo) == 8, "separator info layout");
_Static_assert(sizeof(HIThemeTabDrawInfo) == 24 && offsetof(HIThemeTabDrawInfo, position) == 20 &&
               offsetof(HIThemeTabDrawInfo, adornment) == 12, "tab info layout");
_Static_assert(sizeof(HIThemeTabPaneDrawInfo) == 22 && offsetof(HIThemeTabPaneDrawInfo, adornment) == 18, "tab pane info layout");
_Static_assert(sizeof(HIThemeTrackDrawInfo) == 64 && offsetof(HIThemeTrackDrawInfo, bounds) == 6 &&
               offsetof(HIThemeTrackDrawInfo, min) == 38 && offsetof(HIThemeTrackDrawInfo, attributes) == 54 &&
               offsetof(HIThemeTrackDrawInfo, enableState) == 56 && offsetof(HIThemeTrackDrawInfo, trackInfo) == 58, "track info layout");
_Static_assert(sizeof(HIThemeMenuItemDrawInfo) == 8 && offsetof(HIThemeMenuItemDrawInfo, state) == 6, "menu item info layout");

// shared look: flat Aqua-style greys and the accent blue
static void ThemeColors(ThemeDrawState state, CGFloat *border, CGFloat *face)
{
    Boolean off = state == kThemeStateUnavailable || state == kThemeStateUnavailableInactive || state == kThemeStateInactive;

    border[0] = border[1] = border[2] = off ? 0.80 : 0.70;
    border[3] = 1;
    face[0] = face[1] = face[2] = 1;
    face[3] = off ? 0.6 : 1;
}

static OSStatus FillStrokeRounded(CGContextRef ctx, CGRect rect, CGFloat radius, const CGFloat *face, const CGFloat *border)
{
    AddRoundedRect(ctx, rect, radius);
    CGContextSetRGBFillColor(ctx, face[0], face[1], face[2], face[3]);
    CGContextFillPath(ctx);
    AddRoundedRect(ctx, rect, radius);
    CGContextSetRGBStrokeColor(ctx, border[0], border[1], border[2], border[3]);
    CGContextSetLineWidth(ctx, 1);
    CGContextStrokePath(ctx);
    return noErr;
}

OSStatus HIThemeDrawFrame(const HIRect *inRect, const HIThemeFrameDrawInfo *inDrawInfo, CGContextRef inContext,
                          HIThemeOrientation inOrientation)
{
    CGFloat border[4], face[4];

    if (inRect == NULL || inDrawInfo == NULL || inContext == NULL)
        return paramErr;
    ThemeColors(inDrawInfo->state, border, face);
    CGRect r = CGRectInset(*inRect, 0.5, 0.5);
    CGContextSaveGState(inContext);
    if (inDrawInfo->kind == kHIThemeFrameTextFieldSquare) {
        CGContextSetRGBFillColor(inContext, 1, 1, 1, face[3]);
        CGContextFillRect(inContext, r);
    }
    CGContextSetRGBStrokeColor(inContext, border[0], border[1], border[2], border[3]);
    CGContextSetLineWidth(inContext, 1);
    CGContextStrokeRect(inContext, r);
    if (inDrawInfo->isFocused) {
        CGContextSetRGBStrokeColor(inContext, 0.0, 0.48, 1.0, 0.5);
        CGContextSetLineWidth(inContext, 3);
        CGContextStrokeRect(inContext, CGRectInset(*inRect, -1, -1));
    }
    CGContextRestoreGState(inContext);
    return noErr;
}

OSStatus HIThemeGetWindowShape(const HIRect *inContRect, const HIThemeWindowDrawInfo *inDrawInfo, UInt16 inWinRegion, HIShapeRef *outShape)
{
    if (outShape)
        *outShape = NULL;
    return -4; /* unimpErr */
}

OSStatus HIThemeDrawWindowFrame(const HIRect *inContRect, const HIThemeWindowDrawInfo *inDrawInfo, CGContextRef inContext,
                                HIThemeOrientation inOrientation, HIRect *outTitleRect)
{
    return -4; /* unimpErr */
}

OSStatus HIThemeDrawTitleBarWidget(const HIRect *inContRect, const HIThemeWindowWidgetDrawInfo *inDrawInfo, CGContextRef inContext,
                                   HIThemeOrientation inOrientation)
{
    return -4; /* unimpErr */
}

OSStatus HIThemeDrawGroupBox(const HIRect *inRect, const HIThemeGroupBoxDrawInfo *inDrawInfo, CGContextRef inContext,
                             HIThemeOrientation inOrientation)
{
    CGFloat border[4], face[4];
    Boolean secondary = inDrawInfo != NULL && (inDrawInfo->kind == kHIThemeGroupBoxKindSecondary ||
                                               inDrawInfo->kind == kHIThemeGroupBoxKindSecondaryOpaque);

    if (inRect == NULL || inDrawInfo == NULL || inContext == NULL)
        return paramErr;
    ThemeColors(inDrawInfo->state, border, face);
    face[0] = face[1] = face[2] = secondary ? 0.97 : 0.93;
    CGContextSaveGState(inContext);
    FillStrokeRounded(inContext, CGRectInset(*inRect, 0.5, 0.5), 5, face, border);
    CGContextRestoreGState(inContext);
    return noErr;
}

OSStatus HIThemeDrawGrowBox(const HIPoint *inOrigin, const HIThemeGrowBoxDrawInfo *inDrawInfo, CGContextRef inContext,
                            HIThemeOrientation inOrientation)
{
    HIRect box;

    if (inOrigin == NULL || inDrawInfo == NULL || inContext == NULL)
        return paramErr;
    if (inDrawInfo->kind == kHIThemeGrowBoxKindNone)
        return noErr;
    HIThemeGetGrowBoxBounds(inOrigin, inDrawInfo, &box);
    CGContextSaveGState(inContext);
    CGContextSetRGBStrokeColor(inContext, 0.55, 0.55, 0.55, 1);
    CGContextSetLineWidth(inContext, 1);
    for (int i = 1; i <= 3; i++) {
        CGFloat d = box.size.width * i / 4;

        CGContextMoveToPoint(inContext, CGRectGetMaxX(box) - d, CGRectGetMaxY(box) - 1);
        CGContextAddLineToPoint(inContext, CGRectGetMaxX(box) - 1, CGRectGetMaxY(box) - d);
    }
    CGContextStrokePath(inContext);
    CGContextRestoreGState(inContext);
    return noErr;
}

OSStatus HIThemeDrawSeparator(const HIRect *inRect, const HIThemeSeparatorDrawInfo *inDrawInfo, CGContextRef inContext,
                              HIThemeOrientation inOrientation)
{
    if (inRect == NULL || inDrawInfo == NULL || inContext == NULL)
        return paramErr;
    CGContextSaveGState(inContext);
    CGContextSetRGBStrokeColor(inContext, 0.75, 0.75, 0.75, 1);
    CGContextSetLineWidth(inContext, 1);
    if (inRect->size.width >= inRect->size.height) {
        CGContextMoveToPoint(inContext, CGRectGetMinX(*inRect), CGRectGetMidY(*inRect));
        CGContextAddLineToPoint(inContext, CGRectGetMaxX(*inRect), CGRectGetMidY(*inRect));
    } else {
        CGContextMoveToPoint(inContext, CGRectGetMidX(*inRect), CGRectGetMinY(*inRect));
        CGContextAddLineToPoint(inContext, CGRectGetMidX(*inRect), CGRectGetMaxY(*inRect));
    }
    CGContextStrokePath(inContext);
    CGContextRestoreGState(inContext);
    return noErr;
}

OSStatus HIThemeDrawTab(const HIRect *inRect, const HIThemeTabDrawInfo *inDrawInfo, CGContextRef inContext,
                        HIThemeOrientation inOrientation, HIRect *outLabelRect)
{
    CGFloat border[4] = { 0.70, 0.70, 0.70, 1 }, face[4] = { 0.93, 0.93, 0.93, 1 };
    ThemeTabStyle style;

    if (inRect == NULL || inDrawInfo == NULL || inContext == NULL)
        return paramErr;
    style = inDrawInfo->style;
    if (style == kThemeTabFront || style == kThemeTabFrontInactive || style == kThemeTabFrontUnavailable) {
        face[0] = face[1] = face[2] = 1;
        if (style == kThemeTabFront) {
            border[0] = 0.0, border[1] = 0.40, border[2] = 0.85;
        }
    }
    if (style == kThemeTabNonFrontPressed)
        face[0] = face[1] = face[2] = 0.85;
    if (style == kThemeTabNonFrontUnavailable || style == kThemeTabFrontUnavailable)
        face[3] = border[3] = 0.5;
    CGContextSaveGState(inContext);
    FillStrokeRounded(inContext, CGRectInset(*inRect, 0.5, 0.5), 4, face, border);
    CGContextRestoreGState(inContext);
    if (outLabelRect != NULL)
        *outLabelRect = CGRectInset(*inRect, 8, 2);
    return noErr;
}

OSStatus HIThemeDrawTabPane(const HIRect *inRect, const HIThemeTabPaneDrawInfo *inDrawInfo, CGContextRef inContext,
                            HIThemeOrientation inOrientation)
{
    CGFloat border[4], face[4];

    if (inRect == NULL || inDrawInfo == NULL || inContext == NULL)
        return paramErr;
    ThemeColors(inDrawInfo->state, border, face);
    CGContextSaveGState(inContext);
    FillStrokeRounded(inContext, CGRectInset(*inRect, 0.5, 0.5), 4, face, border);
    CGContextRestoreGState(inContext);
    return noErr;
}

// scroll bars, sliders and progress bars: a groove and the part of it that is a thumb, knob or fill
OSStatus HIThemeDrawTrack(const HIThemeTrackDrawInfo *inDrawInfo, const HIRect *inGhostRect, CGContextRef inContext,
                          HIThemeOrientation inOrientation)
{
    const HIThemeTrackDrawInfo *t = inDrawInfo;
    Boolean horizontal, disabled;
    CGRect b, thumb;
    CGFloat span, range, pos = 0, len;

    if (t == NULL || inContext == NULL)
        return paramErr;
    b = t->bounds;
    horizontal = (t->attributes & kThemeTrackHorizontal) != 0 || t->kind == kThemeProgressBarMedium ||
                 t->kind == kThemeIndeterminateBarMedium || t->kind == kThemeRelevanceBar;
    disabled = t->enableState == kThemeTrackDisabled || t->enableState == kThemeTrackNothingToScroll;
    span = horizontal ? b.size.width : b.size.height;
    range = (CGFloat)t->max - (CGFloat)t->min;
    if (range > 0)
        pos = ((CGFloat)t->value - t->min) / range;
    if (pos < 0)
        pos = 0;
    if (pos > 1)
        pos = 1;

    CGContextSaveGState(inContext);
    if (t->kind == kThemeScrollBarMedium || t->kind == kThemeScrollBarSmall) {
        CGContextSetRGBFillColor(inContext, 0.96, 0.96, 0.96, 1);
        CGContextFillRect(inContext, b);
        if (!disabled && (t->attributes & kThemeTrackShowThumb)) {
            CGFloat view = t->trackInfo.scrollbar.viewsize;

            len = range + view > 0 ? span * view / (range + view) : span;
            if (len < 20)
                len = 20;
            if (len > span)
                len = span;
            thumb = horizontal ? CGRectMake(b.origin.x + pos * (span - len), b.origin.y, len, b.size.height)
                               : CGRectMake(b.origin.x, b.origin.y + pos * (span - len), b.size.width, len);
            AddRoundedRect(inContext, CGRectInset(thumb, 2, 2), 4);
            CGContextSetRGBFillColor(inContext, 0.60, 0.60, 0.60, 1);
            CGContextFillPath(inContext);
        }
    } else if (t->kind == kThemeSliderMedium || t->kind == kThemeSliderSmall) {
        CGRect groove = horizontal ? CGRectMake(b.origin.x, CGRectGetMidY(b) - 2, b.size.width, 4)
                                   : CGRectMake(CGRectGetMidX(b) - 2, b.origin.y, 4, b.size.height);
        CGFloat knob = 14;

        AddRoundedRect(inContext, groove, 2);
        CGContextSetRGBFillColor(inContext, 0.80, 0.80, 0.80, 1);
        CGContextFillPath(inContext);
        thumb = horizontal ? CGRectMake(b.origin.x + pos * (span - knob), CGRectGetMidY(b) - knob / 2, knob, knob)
                           : CGRectMake(CGRectGetMidX(b) - knob / 2, b.origin.y + pos * (span - knob), knob, knob);
        CGContextAddEllipseInRect(inContext, CGRectInset(thumb, 0.5, 0.5));
        CGContextSetRGBFillColor(inContext, 1, 1, 1, disabled ? 0.6 : 1);
        CGContextFillPath(inContext);
        CGContextAddEllipseInRect(inContext, CGRectInset(thumb, 0.5, 0.5));
        CGContextSetRGBStrokeColor(inContext, 0.60, 0.60, 0.60, 1);
        CGContextStrokePath(inContext);
    } else {
        CGRect groove = CGRectInset(b, 0, MAX(0, (b.size.height - 6) / 2));
        CGFloat fill = t->kind == kThemeProgressBarMedium ? pos : 0.3;
        CGFloat start = t->kind == kThemeProgressBarMedium ? 0 : ((CGFloat)(t->trackInfo.progress.phase % 8) / 8) * (1 - fill);

        AddRoundedRect(inContext, groove, 3);
        CGContextSetRGBFillColor(inContext, 0.88, 0.88, 0.88, 1);
        CGContextFillPath(inContext);
        if (fill > 0) {
            AddRoundedRect(inContext, CGRectMake(groove.origin.x + start * groove.size.width, groove.origin.y,
                                                 fill * groove.size.width, groove.size.height), 3);
            CGContextSetRGBFillColor(inContext, 0.0, 0.48, 1.0, disabled ? 0.5 : 1);
            CGContextFillPath(inContext);
        }
    }
    CGContextRestoreGState(inContext);
    return noErr;
}

// the visible bezel is the bounds, a focus ring reaches 3 points past it
OSStatus HIThemeGetButtonBackgroundBounds(const HIRect *inBounds, const HIThemeButtonDrawInfo *inDrawInfo, HIRect *outBounds)
{
    if (inBounds == NULL || inDrawInfo == NULL || outBounds == NULL)
        return paramErr;
    *outBounds = (inDrawInfo->adornment & kThemeAdornmentFocus) ? CGRectInset(*inBounds, -3, -3) : *inBounds;
    return noErr;
}

OSStatus HIThemeGetButtonContentBounds(const HIRect *inBounds, const HIThemeButtonDrawInfo *inDrawInfo, HIRect *outBounds)
{
    if (inBounds == NULL || inDrawInfo == NULL || outBounds == NULL)
        return paramErr;
    *outBounds = CGRectInset(*inBounds, 8, 2);
    return noErr;
}

// the window and list backgrounds and the two fixed colors, other brushes are not known
OSStatus HIThemeBrushCreateCGColor(ThemeBrush inBrush, CGColorRef *outColor)
{
    CGFloat c[4] = { 0, 0, 0, 1 };

    if (outColor == NULL)
        return paramErr;
    switch ((SInt16)inBrush) {
    case -1: break;                                  /* kThemeBrushBlack */
    case -2: c[0] = c[1] = c[2] = 1; break;          /* kThemeBrushWhite */
    case 1: case 3: case 5: case 7:                  /* dialog, alert, modeless and utility backgrounds, active */
        c[0] = c[1] = c[2] = 0.93; break;
    case 2: case 4: case 6: case 8:                  /* the same, inactive */
        c[0] = c[1] = c[2] = 0.96; break;
    case 10: c[0] = c[1] = c[2] = 1; break;          /* kThemeBrushListViewBackground */
    case 11: c[0] = c[1] = c[2] = 0.96; break;       /* kThemeBrushListViewStripe */
    default:
        *outColor = NULL;
        return paramErr;
    }
    CGColorSpaceRef rgb = CGColorSpaceCreateDeviceRGB();
    *outColor = CGColorCreate(rgb, c);
    CGColorSpaceRelease(rgb);
    return noErr;
}

OSStatus HIThemeSetFill(ThemeBrush inBrush, void *inInfo, CGContextRef inContext, HIThemeOrientation inOrientation)
{
    CGColorRef color;
    OSStatus err;

    if (inContext == NULL)
        return paramErr;
    err = HIThemeBrushCreateCGColor(inBrush, &color);
    if (err == noErr) {
        CGContextSetFillColorWithColor(inContext, color);
        CGColorRelease(color);
    }
    return err;
}

OSStatus HIThemeSetStroke(ThemeBrush inBrush, void *inInfo, CGContextRef inContext, HIThemeOrientation inOrientation)
{
    CGColorRef color;
    OSStatus err;

    if (inContext == NULL)
        return paramErr;
    err = HIThemeBrushCreateCGColor(inBrush, &color);
    if (err == noErr) {
        CGContextSetStrokeColorWithColor(inContext, color);
        CGColorRelease(color);
    }
    return err;
}

// theme font ids to CTFontUIFontType values, the ones controls use: the type comes back as the result, -1 (kCTFontNoFontType)
// for an id with no UI font
UInt32 HIThemeGetUIFontType(ThemeFontID inFontID)
{
    switch (inFontID) {
    case 0: return 2;       /* kThemeSystemFont: kCTFontUIFontSystem */
    case 1: return 4;       /* kThemeSmallSystemFont */
    case 2: return 5;       /* kThemeSmallEmphasizedSystemFont */
    case 3: return 9;       /* kThemeApplicationFont */
    case 4: return 10;      /* kThemeLabelFont */
    case 100: return 11;    /* kThemeMenuTitleFont */
    case 101: return 12;    /* kThemeMenuItemFont */
    case 102: return 13;    /* kThemeMenuItemMarkFont */
    case 103: return 14;    /* kThemeMenuItemCmdKeyFont */
    case 104: return 15;    /* kThemeWindowTitleFont */
    case 105: return 16;    /* kThemePushButtonFont */
    }
    return (UInt32)-1;
}

// extra room a menu item needs: a submenu arrow is 17 wide, the scroll arrows are 15 high
OSStatus GetThemeMenuItemExtra(ThemeMenuItemType inItemType, SInt16 *outHeight, SInt16 *outWidth)
{
    if (outHeight == NULL || outWidth == NULL)
        return paramErr;
    *outHeight = 0;
    *outWidth = 0;
    switch (inItemType) {
    case 1: case 4:             /* hierarchical, hierarchical-only */
        *outWidth = 17;
        break;
    case 2: case 3:             /* scroll up, scroll down */
        *outHeight = 15;
        break;
    }
    return noErr;
}

OSStatus GetThemeMenuSeparatorHeight(SInt16 *outHeight)
{
    if (outHeight == NULL)
        return paramErr;
    *outHeight = 12;
    return noErr;
}

// the Carbon Event Manager covers application handlers and hot keys. A hot key fires when the
// application itself receives the key, through a local NSEvent monitor, PD has no global hot keys yet
struct EventParameter {
    struct EventParameter *next;
    EventParamName name;
    EventParamType type;
    ByteCount size;
    unsigned char data[];
};

struct OpaqueEventRef {
    CFAllocatorRef allocator;
    _Atomic UInt32 refs;
    OSType eventClass;
    UInt32 eventKind;
    EventTime time;
    EventAttributes attributes;
    struct EventParameter *parameters;
    EventRef nextQueued;
    EventPriority priority;
    Boolean queued;
};

struct OpaqueEventQueueRef {
    EventRef head;
};

struct OpaqueEventHandlerRef {
    struct OpaqueEventHandlerRef *next;
    uint64_t serial;
    EventTargetRef target;
    EventHandlerUPP handler;
    void *userData;
    ItemCount count;
    EventTypeSpec *types;
};

struct OpaqueEventTargetRef {
    EventTargetRef parent;
};

struct OpaqueEventHandlerCallRef {
    EventTargetRef target;
    uint64_t before;
    OptionBits options;
};

struct OpaqueEventHotKeyRef {
    struct OpaqueEventHotKeyRef *next;
    UInt32 keyCode;
    UInt32 modifiers;
    EventHotKeyID hotKeyID;
};

static pthread_mutex_t gEventLock = PTHREAD_MUTEX_INITIALIZER;
static struct OpaqueEventHandlerRef *gHandlers;
static uint64_t gHandlerSerial;
static struct OpaqueEventHotKeyRef *gHotKeys;
static id gHotKeyMonitor;
static _Thread_local EventRef gCurrentEvent;

static struct OpaqueEventTargetRef gApplicationTarget;
static struct OpaqueEventTargetRef gDispatcherTarget = { &gApplicationTarget };
static struct OpaqueEventTargetRef gMonitorTarget;

EventTargetRef GetApplicationEventTarget(void)
{
    return &gApplicationTarget;
}

EventTargetRef GetEventDispatcherTarget(void)
{
    return &gDispatcherTarget;
}

EventTargetRef GetEventMonitorTarget(void)
{
    return &gMonitorTarget;
}

static Boolean isEventTarget(EventTargetRef target)
{
    return target == &gApplicationTarget || target == &gDispatcherTarget || target == &gMonitorTarget;
}

EventHandlerUPP NewEventHandlerUPP(EventHandlerProcPtr userRoutine)
{
    return userRoutine;
}

void DisposeEventHandlerUPP(EventHandlerUPP userUPP)
{
    (void)userUPP;
}

OSStatus InstallEventHandler(EventTargetRef inTarget, EventHandlerUPP inHandler, ItemCount inNumTypes,
                             const EventTypeSpec *inList, void *inUserData, EventHandlerRef *outRef)
{
    if (!isEventTarget(inTarget) || !inHandler || (inNumTypes && !inList)) return paramErr;

    struct OpaqueEventHandlerRef *h = calloc(1, sizeof(*h));
    if (!h) return memFullErr;
    h->types = calloc(inNumTypes ? inNumTypes : 1, sizeof(EventTypeSpec));
    if (!h->types) {
        free(h);
        return memFullErr;
    }
    if (inNumTypes) memcpy(h->types, inList, inNumTypes * sizeof(EventTypeSpec));
    h->count = inNumTypes;
    h->target = inTarget;
    h->handler = inHandler;
    h->userData = inUserData;
    pthread_mutex_lock(&gEventLock);
    h->serial = ++gHandlerSerial;
    h->next = gHandlers;
    gHandlers = h;
    pthread_mutex_unlock(&gEventLock);
    if (outRef) *outRef = h;
    return noErr;
}

static Boolean hasEventType(const EventTypeSpec *types, ItemCount count, EventTypeSpec type)
{
    for (ItemCount i = 0; i < count; i++) {
        if (types[i].eventClass == type.eventClass && types[i].eventKind == type.eventKind)
            return 1;
    }
    return 0;
}

static OSStatus changeEventTypes(EventHandlerRef ref, ItemCount count, const EventTypeSpec *list, Boolean add)
{
    if (!ref || (count && !list)) return paramErr;
    OSStatus result = paramErr;
    pthread_mutex_lock(&gEventLock);
    for (EventHandlerRef h = gHandlers; h; h = h->next) {
        if (h != ref) continue;
        if (add && count) {
            size_t limit = SIZE_MAX / sizeof(*h->types);
            EventTypeSpec *types = count <= limit - h->count ?
                realloc(h->types, (h->count + count) * sizeof(*types)) : NULL;
            if (!types) {
                result = memFullErr;
                break;
            }
            h->types = types;
            for (ItemCount i = 0; i < count; i++) {
                if (!hasEventType(h->types, h->count, list[i]))
                    h->types[h->count++] = list[i];
            }
        } else if (!add) {
            ItemCount kept = 0;
            for (ItemCount i = 0; i < h->count; i++) {
                if (!hasEventType(list, count, h->types[i]))
                    h->types[kept++] = h->types[i];
            }
            h->count = kept;
        }
        result = noErr;
        break;
    }
    pthread_mutex_unlock(&gEventLock);
    return result;
}

OSStatus AddEventTypesToHandler(EventHandlerRef ref, ItemCount count, const EventTypeSpec *list)
{
    return changeEventTypes(ref, count, list, 1);
}

OSStatus RemoveEventTypesFromHandler(EventHandlerRef ref, ItemCount count, const EventTypeSpec *list)
{
    return changeEventTypes(ref, count, list, 0);
}

OSStatus RemoveEventHandler(EventHandlerRef inHandlerRef)
{
    OSStatus ret = paramErr;

    pthread_mutex_lock(&gEventLock);
    for (struct OpaqueEventHandlerRef **p = &gHandlers; *p; p = &(*p)->next) {
        if (*p == inHandlerRef) {
            *p = inHandlerRef->next;
            free(inHandlerRef->types);
            free(inHandlerRef);
            ret = noErr;
            break;
        }
    }
    pthread_mutex_unlock(&gEventLock);
    return ret;
}

OSType GetEventClass(EventRef inEvent)
{
    return inEvent ? inEvent->eventClass : 0;
}

UInt32 GetEventKind(EventRef inEvent)
{
    return inEvent ? inEvent->eventKind : 0;
}

EventTime GetEventTime(EventRef inEvent)
{
    pthread_mutex_lock(&gEventLock);
    EventTime time = inEvent ? inEvent->time : 0;
    pthread_mutex_unlock(&gEventLock);
    return time;
}

// seconds since startup
EventTime GetCurrentEventTime(void)
{
    return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9;
}

void SetEventTime(EventRef inEvent, EventTime inTime)
{
    if (!inEvent) return;
    pthread_mutex_lock(&gEventLock);
    inEvent->time = inTime;
    pthread_mutex_unlock(&gEventLock);
}

OSStatus CreateEvent(CFAllocatorRef inAllocator, UInt32 inClass, UInt32 inKind,
                     EventTime inTime, EventAttributes inAttributes, EventRef *outEvent)
{
    if (!outEvent) return paramErr;
    *outEvent = NULL;
    CFAllocatorRef allocator = inAllocator ? inAllocator : CFAllocatorGetDefault();
    EventRef event = CFAllocatorAllocate(allocator, sizeof(*event), 0);
    if (!event) return memFullErr;
    memset(event, 0, sizeof(*event));
    event->allocator = CFRetain(allocator);
    atomic_init(&event->refs, 1);
    event->eventClass = inClass;
    event->eventKind = inKind;
    event->time = inTime;
    event->attributes = inAttributes;
    *outEvent = event;
    return noErr;
}

EventRef RetainEvent(EventRef inEvent)
{
    if (inEvent) atomic_fetch_add(&inEvent->refs, 1);
    return inEvent;
}

void ReleaseEvent(EventRef inEvent)
{
    if (!inEvent || atomic_fetch_sub(&inEvent->refs, 1) != 1)
        return;
    struct EventParameter *parameter = inEvent->parameters;
    while (parameter) {
        struct EventParameter *next = parameter->next;
        free(parameter);
        parameter = next;
    }
    CFAllocatorRef allocator = inEvent->allocator;
    CFAllocatorDeallocate(allocator, inEvent);
    CFRelease(allocator);
}

static struct EventParameter *createEventParameter(EventParamName name, EventParamType type,
                                                   ByteCount size, const void *data)
{
    if (size > SIZE_MAX - sizeof(struct EventParameter)) return NULL;
    struct EventParameter *parameter = malloc(sizeof(*parameter) + size);
    if (!parameter) return NULL;
    parameter->next = NULL;
    parameter->name = name;
    parameter->type = type;
    parameter->size = size;
    if (size) memcpy(parameter->data, data, size);
    return parameter;
}

EventRef CopyEvent(EventRef inEvent)
{
    if (!inEvent) return NULL;
    EventRef copy;
    OSStatus result = CreateEvent(inEvent->allocator, inEvent->eventClass, inEvent->eventKind,
                                  GetEventTime(inEvent), inEvent->attributes, &copy);
    if (result != noErr) return NULL;
    pthread_mutex_lock(&gEventLock);
    struct EventParameter **slot = &copy->parameters;
    for (const struct EventParameter *p = inEvent->parameters; p; p = p->next) {
        *slot = createEventParameter(p->name, p->type, p->size, p->data);
        if (!*slot) {
            pthread_mutex_unlock(&gEventLock);
            ReleaseEvent(copy);
            return NULL;
        }
        slot = &(*slot)->next;
    }
    pthread_mutex_unlock(&gEventLock);
    return copy;
}

EventRef GetCurrentEvent(void)
{
    return gCurrentEvent;
}

OSStatus SetEventParameter(EventRef inEvent, EventParamName inName, EventParamType inType,
                           ByteCount inSize, const void *inData)
{
    if (!inEvent || (inSize && !inData)) return paramErr;
    struct EventParameter *parameter = createEventParameter(inName, inType, inSize, inData);
    if (!parameter) return memFullErr;
    pthread_mutex_lock(&gEventLock);
    struct EventParameter **slot = &inEvent->parameters;
    while (*slot && (*slot)->name != inName)
        slot = &(*slot)->next;
    struct EventParameter *previous = *slot;
    if (previous) parameter->next = previous->next;
    *slot = parameter;
    pthread_mutex_unlock(&gEventLock);
    free(previous);
    return noErr;
}

OSStatus GetEventParameter(EventRef inEvent, EventParamName inName, EventParamType inDesiredType,
                           EventParamType *outActualType, ByteCount inBufferSize, ByteCount *outActualSize, void *outData)
{
    if (!inEvent) return paramErr;
    OSStatus result = eventParameterNotFoundErr;
    pthread_mutex_lock(&gEventLock);
    for (const struct EventParameter *p = inEvent->parameters; p; p = p->next) {
        if (p->name != inName) continue;
        if (inDesiredType != '****' && inDesiredType != p->type) break;
        if (outActualType) *outActualType = p->type;
        if (outActualSize) *outActualSize = p->size;
        result = noErr;
        if (outData && inBufferSize < p->size)
            result = paramErr;
        else if (outData && p->size)
            memcpy(outData, p->data, p->size);
        break;
    }
    pthread_mutex_unlock(&gEventLock);
    return result;
}

static OSStatus dispatchEventHandlers(EventHandlerCallRef call, EventRef event)
{
    OSStatus result = eventNotHandledErr;
    EventTypeSpec type = { event->eventClass, event->eventKind };
    while (call->target) {
        EventHandlerUPP handler = NULL;
        void *data = NULL;
        // The cursor holds a serial number so a callback can remove itself or
        // other handlers while dispatch is unlocked.
        pthread_mutex_lock(&gEventLock);
        for (EventHandlerRef h = gHandlers; h; h = h->next) {
            if (h->target != call->target || h->serial >= call->before ||
                !hasEventType(h->types, h->count, type))
                continue;
            call->before = h->serial;
            handler = h->handler;
            data = h->userData;
            break;
        }
        pthread_mutex_unlock(&gEventLock);
        if (!handler) {
            call->target = call->options & kEventTargetDontPropagate ? NULL : call->target->parent;
            call->before = UINT64_MAX;
            continue;
        }
        EventRef previous = gCurrentEvent;
        gCurrentEvent = event;
        OSStatus status = handler(call, event, data);
        gCurrentEvent = previous;
        if (status != eventNotHandledErr) {
            if (!(call->options & kEventTargetSendToAllHandlers))
                return status;
            if (result == eventNotHandledErr)
                result = status;
        }
    }
    return result;
}

OSStatus SendEventToEventTargetWithOptions(EventRef event, EventTargetRef target, OptionBits options)
{
    if (!event || !isEventTarget(target)) return paramErr;
    struct OpaqueEventHandlerCallRef call = { target, UINT64_MAX, options };
    return dispatchEventHandlers(&call, event);
}

OSStatus CallNextEventHandler(EventHandlerCallRef inCallRef, EventRef inEvent)
{
    if (!inCallRef || !inEvent) return paramErr;
    return dispatchEventHandlers(inCallRef, inEvent);
}

// NSEvent modifier flags to the Carbon modifier bits hot keys are registered with
static UInt32 carbonModifiers(unsigned long flags)
{
    UInt32 mods = 0;

    if (flags & (1UL << 17)) mods |= shiftKey;
    if (flags & (1UL << 18)) mods |= controlKey;
    if (flags & (1UL << 19)) mods |= optionKey;
    if (flags & (1UL << 20)) mods |= cmdKey;
    return mods;
}

static void installHotKeyMonitor(void)
{
    Class eventClass = objc_getClass("NSEvent");

    if (gHotKeyMonitor || !eventClass) return;
    // NSEventMaskKeyDown | NSEventMaskKeyUp
    unsigned long long mask = (1ULL << 10) | (1ULL << 11);
    id (^block)(id) = ^id(id nsevent) {
        unsigned short keyCode = ((unsigned short (*)(id, SEL))objc_msgSend)(nsevent, sel_registerName("keyCode"));
        unsigned long flags = ((unsigned long (*)(id, SEL))objc_msgSend)(nsevent, sel_registerName("modifierFlags"));
        unsigned long type = ((unsigned long (*)(id, SEL))objc_msgSend)(nsevent, sel_registerName("type"));
        double time = ((double (*)(id, SEL))objc_msgSend)(nsevent, sel_registerName("timestamp"));
        UInt32 mods = carbonModifiers(flags);
        EventHotKeyID hotKeyID;
        BOOL found = NO;

        pthread_mutex_lock(&gEventLock);
        for (struct OpaqueEventHotKeyRef *k = gHotKeys; k; k = k->next) {
            if (k->keyCode == keyCode && k->modifiers == mods) {
                hotKeyID = k->hotKeyID;
                found = YES;
                break;
            }
        }
        pthread_mutex_unlock(&gEventLock);
        if (!found) return nsevent;

        EventRef event;
        if (CreateEvent(NULL, kEventClassKeyboard, type == 10 ? kEventHotKeyPressed : kEventHotKeyReleased,
                        time, 0, &event) != noErr)
            return nsevent;
        OSStatus result = SetEventParameter(event, kEventParamDirectObject, typeEventHotKeyID,
                                            sizeof(hotKeyID), &hotKeyID);
        if (result == noErr)
            result = SendEventToEventTargetWithOptions(event, GetApplicationEventTarget(), 0);
        ReleaseEvent(event);
        return result == noErr ? nil : nsevent;
    };
    gHotKeyMonitor = ((id (*)(id, SEL, unsigned long long, id))objc_msgSend)(
        (id)eventClass, sel_registerName("addLocalMonitorForEventsMatchingMask:handler:"), mask, (id)block);
    if (gHotKeyMonitor) ((id (*)(id, SEL))objc_msgSend)(gHotKeyMonitor, sel_registerName("retain"));
}

OSStatus RegisterEventHotKey(UInt32 inHotKeyCode, UInt32 inHotKeyModifiers, EventHotKeyID inHotKeyID,
                             EventTargetRef inTarget, OptionBits inOptions, EventHotKeyRef *outRef)
{
    (void)inOptions;
    if (inTarget != GetApplicationEventTarget() || !outRef) return paramErr;

    UInt32 mods = inHotKeyModifiers & (cmdKey | shiftKey | optionKey | controlKey);
    pthread_mutex_lock(&gEventLock);
    for (struct OpaqueEventHotKeyRef *k = gHotKeys; k; k = k->next) {
        if (k->keyCode == inHotKeyCode && k->modifiers == mods) {
            pthread_mutex_unlock(&gEventLock);
            return eventHotKeyExistsErr;
        }
    }
    struct OpaqueEventHotKeyRef *k = calloc(1, sizeof(*k));
    if (!k) {
        pthread_mutex_unlock(&gEventLock);
        return memFullErr;
    }
    k->keyCode = inHotKeyCode;
    k->modifiers = mods;
    k->hotKeyID = inHotKeyID;
    k->next = gHotKeys;
    gHotKeys = k;
    pthread_mutex_unlock(&gEventLock);
    installHotKeyMonitor();
    *outRef = k;
    return noErr;
}

OSStatus UnregisterEventHotKey(EventHotKeyRef inHotKey)
{
    OSStatus ret = eventHotKeyInvalidErr;

    pthread_mutex_lock(&gEventLock);
    for (struct OpaqueEventHotKeyRef **p = &gHotKeys; *p; p = &(*p)->next) {
        if (*p == inHotKey) {
            *p = inHotKey->next;
            free(inHotKey);
            ret = noErr;
            break;
        }
    }
    pthread_mutex_unlock(&gEventLock);
    return ret;
}

// the grow box is the 15 point square (11 for small windows) that grows away from the origin in each direction
OSStatus HIThemeGetGrowBoxBounds(const HIPoint *inOrigin, const HIThemeGrowBoxDrawInfo *inDrawInfo, HIRect *outBounds)
{
    if (!inOrigin || !inDrawInfo || !outBounds) return paramErr;

    CGFloat side = inDrawInfo->kind == kHIThemeGrowBoxKindNone ? 0 :
                   inDrawInfo->size == kHIThemeGrowBoxSizeSmall ? 11 : 15;
    CGFloat x = (inDrawInfo->direction & kThemeGrowLeft) ? inOrigin->x - side : inOrigin->x;
    CGFloat y = (inDrawInfo->direction & kThemeGrowUp) ? inOrigin->y - side : inOrigin->y;

    *outBounds = CGRectMake(x, y, side, side);
    return noErr;
}

// Carbon queues carry explicitly posted events. Window-server input is delivered by AppKit.
static struct OpaqueEventQueueRef gMainEventQueue;
static pthread_mutex_t gEventQueueLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gEventQueueChanged = PTHREAD_COND_INITIALIZER;
static pthread_key_t gEventQueueKey;
static pthread_once_t gEventQueueOnce = PTHREAD_ONCE_INIT;
static int gEventQueueKeyError;

static void destroyEventQueue(void *value)
{
    EventQueueRef queue = value;
    pthread_mutex_lock(&gEventQueueLock);
    while (queue->head) {
        EventRef event = queue->head;
        queue->head = event->nextQueued;
        event->nextQueued = NULL;
        event->queued = 0;
        pthread_mutex_unlock(&gEventQueueLock);
        ReleaseEvent(event);
        pthread_mutex_lock(&gEventQueueLock);
    }
    pthread_mutex_unlock(&gEventQueueLock);
    free(queue);
}

static void createEventQueueKey(void)
{
    gEventQueueKeyError = pthread_key_create(&gEventQueueKey, destroyEventQueue);
}

EventQueueRef GetMainEventQueue(void)
{
    return &gMainEventQueue;
}

EventQueueRef GetCurrentEventQueue(void)
{
    if (pthread_main_np()) return GetMainEventQueue();
    pthread_once(&gEventQueueOnce, createEventQueueKey);
    if (gEventQueueKeyError) return NULL;
    EventQueueRef queue = pthread_getspecific(gEventQueueKey);
    if (queue) return queue;
    queue = calloc(1, sizeof(*queue));
    if (queue && pthread_setspecific(gEventQueueKey, queue) != 0) {
        free(queue);
        return NULL;
    }
    return queue;
}

OSStatus PostEventToQueue(EventQueueRef inQueue, EventRef inEvent, EventPriority inPriority)
{
    if (!inQueue || !inEvent || inPriority < kEventPriorityLow || inPriority > kEventPriorityHigh)
        return paramErr;
    pthread_mutex_lock(&gEventQueueLock);
    if (inEvent->queued) {
        pthread_mutex_unlock(&gEventQueueLock);
        return eventAlreadyPostedErr;
    }
    EventRef *slot = &inQueue->head;
    while (*slot && (*slot)->priority >= inPriority)
        slot = &(*slot)->nextQueued;
    inEvent->priority = inPriority;
    inEvent->queued = 1;
    inEvent->nextQueued = *slot;
    *slot = RetainEvent(inEvent);
    pthread_cond_broadcast(&gEventQueueChanged);
    pthread_mutex_unlock(&gEventQueueLock);
    return noErr;
}

static void unlockEventQueue(void *mutex)
{
    pthread_mutex_unlock(mutex);
}

OSStatus ReceiveNextEvent(ItemCount inNumTypes, const EventTypeSpec *inList,
                          EventTimeout inTimeout, Boolean inPullEvent, EventRef *outEvent)
{
    if (!outEvent) return paramErr;
    *outEvent = NULL;
    if ((inNumTypes && !inList) || !isfinite(inTimeout)) return paramErr;
    EventQueueRef queue = GetCurrentEventQueue();
    if (!queue) return memFullErr;
    struct timespec deadline = { 0 };
    if (inTimeout > 0) {
        if (clock_gettime(CLOCK_REALTIME, &deadline) != 0) return paramErr;
        // Bound the conversion so very large finite timeouts cannot overflow time_t.
        EventTimeout duration = fmin(inTimeout, (EventTimeout)INT32_MAX);
        time_t seconds = (time_t)duration;
        deadline.tv_sec += seconds;
        deadline.tv_nsec += (long)((duration - seconds) * 1000000000);
        if (deadline.tv_nsec >= 1000000000) {
            deadline.tv_sec++;
            deadline.tv_nsec -= 1000000000;
        }
    }

    OSStatus status = eventLoopTimedOutErr;
    pthread_mutex_lock(&gEventQueueLock);
    pthread_cleanup_push(unlockEventQueue, &gEventQueueLock);
    for (;;) {
        EventRef *slot = &queue->head;
        while (*slot && inNumTypes &&
               !hasEventType(inList, inNumTypes, (EventTypeSpec){ (*slot)->eventClass, (*slot)->eventKind }))
            slot = &(*slot)->nextQueued;
        EventRef event = *slot;
        if (event) {
            if (inPullEvent) {
                *slot = event->nextQueued;
                event->nextQueued = NULL;
                event->queued = 0;
            }
            *outEvent = event;
            status = noErr;
            break;
        }
        if (inTimeout == 0) break;
        int error = inTimeout < 0 ? pthread_cond_wait(&gEventQueueChanged, &gEventQueueLock) :
            pthread_cond_timedwait(&gEventQueueChanged, &gEventQueueLock, &deadline);
        if (error) break;
    }
    pthread_cleanup_pop(1);
    return status;
}

OSErr AEProcessEvent(const void *theEventRecord)
{
    return errAEEventNotHandled;
}

// the virtual key code of the last key pressed, none tracked
UInt8 LMGetKbdLast(void)
{
    return 0;
}

// there are no global hot keys to suspend, so the mode stack has no effect, the token only pairs the calls
void *PushSymbolicHotKeyMode(OptionBits inOptions)
{
    return (void *)1;
}

void PopSymbolicHotKeyMode(void *inToken)
{
}

// the focus ring is drawn by the controls themselves here, so the begin and end calls only bracket the graphics state
OSStatus HIThemeBeginFocus(CGContextRef inContext, UInt32 inRing, void *inReserved)
{
    if (inContext == NULL)
        return paramErr;
    CGContextSaveGState(inContext);
    return noErr;
}

OSStatus HIThemeEndFocus(CGContextRef inContext)
{
    if (inContext == NULL)
        return paramErr;
    CGContextRestoreGState(inContext);
    return noErr;
}

// EventQueue search/removal and AppleEvent stubs
EventRef FindSpecificEventInQueue(EventQueueRef inQueue, EventComparatorUPP inComparator, void *inCompareData)
{
    if (!inQueue || !inComparator)
        return NULL;
    pthread_mutex_lock(&gEventQueueLock);
    EventRef cur = inQueue->head;
    while (cur) {
        if (inComparator(cur, inCompareData)) {
            pthread_mutex_unlock(&gEventQueueLock);
            return cur;
        }
        cur = cur->nextQueued;
    }
    pthread_mutex_unlock(&gEventQueueLock);
    return NULL;
}

OSStatus RemoveEventFromQueue(EventQueueRef inQueue, EventRef inEvent)
{
    if (!inQueue || !inEvent)
        return paramErr;
    pthread_mutex_lock(&gEventQueueLock);
    EventRef *pp = &inQueue->head;
    while (*pp) {
        if (*pp == inEvent) {
            *pp = inEvent->nextQueued;
            inEvent->nextQueued = NULL;
            pthread_mutex_unlock(&gEventQueueLock);
            ReleaseEvent(inEvent);
            return noErr;
        }
        pp = &(*pp)->nextQueued;
    }
    pthread_mutex_unlock(&gEventQueueLock);
    return eventNotHandledErr;
}

Size AEGetDescDataSize(const AEDesc *theAEDesc)
{
    (void)theAEDesc;
    return 0;
}

OSErr AEGetDescData(const AEDesc *theAEDesc, void *dataPtr, Size maximumSize)
{
    (void)theAEDesc; (void)dataPtr; (void)maximumSize;
    return errAEDescNotFound;
}

OSErr AEDisposeDesc(AEDesc *theAEDesc)
{
    if (theAEDesc) {
        theAEDesc->descriptorType = typeNull;
        theAEDesc->dataHandle = NULL;
    }
    return noErr;
}

OSErr AEGetParamDesc(const AppleEvent *theAppleEvent, AEKeyword theAEKeyword, DescType desiredType, AEDesc *result)
{
    (void)theAppleEvent; (void)theAEKeyword; (void)desiredType;
    if (result) {
        result->descriptorType = typeNull;
        result->dataHandle = NULL;
    }
    return errAEDescNotFound;
}

OSErr AECountItems(const AEDescList *theAEDescList, long *theCount)
{
    (void)theAEDescList;
    if (theCount) *theCount = 0;
    return noErr;
}

OSErr AEGetNthDesc(const AEDescList *theAEDescList, long index, DescType desiredType, AEKeyword *theAEKeyword, AEDesc *result)
{
    (void)theAEDescList; (void)index; (void)desiredType;
    if (theAEKeyword) *theAEKeyword = 0;
    if (result) {
        result->descriptorType = typeNull;
        result->dataHandle = NULL;
    }
    return errAEDescNotFound;
}

AEEventHandlerUPP NewAEEventHandlerUPP(AEEventHandlerProcPtr userRoutine)
{
    return userRoutine;
}

void DisposeAEEventHandlerUPP(AEEventHandlerUPP userUPP)
{
    (void)userUPP;
}

OSErr AEInstallEventHandler(AEEventClass theAEEventClass, AEEventID theAEEventID, AEEventHandlerUPP handler, SRefCon handlerRefcon, Boolean isSysHandler)
{
    (void)theAEEventClass; (void)theAEEventID; (void)handler; (void)handlerRefcon; (void)isSysHandler;
    return noErr;
}

OSErr AERemoveEventHandler(AEEventClass theAEEventClass, AEEventID theAEEventID, AEEventHandlerUPP handler, Boolean isSysHandler)
{
    (void)theAEEventClass; (void)theAEEventID; (void)handler; (void)isSysHandler;
    return noErr;
}

// a plain light panel, the info only says pull-down or pop-up, which look the same
OSStatus HIThemeDrawMenuBackground(const HIRect *inMenuRect, const void *inMenuDrawInfo, CGContextRef inContext,
                                   HIThemeOrientation inOrientation)
{
    if (inMenuRect == NULL || inMenuDrawInfo == NULL || inContext == NULL)
        return paramErr;
    CGContextSaveGState(inContext);
    CGContextSetRGBFillColor(inContext, 0.96, 0.96, 0.96, 1);
    CGContextFillRect(inContext, *inMenuRect);
    CGContextRestoreGState(inContext);
    return noErr;
}
