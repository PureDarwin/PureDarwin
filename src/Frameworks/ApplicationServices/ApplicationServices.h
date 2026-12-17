#pragma once
/* Copyright (c) 2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#include <CoreServices/CoreServices.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreText/CoreText.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct OpaquePasteboardRef *PasteboardRef;
typedef OptionBits PasteboardSyncFlags;
typedef void *PasteboardItemID;
typedef CFStringRef PasteboardFlavorType;
typedef OptionBits PasteboardFlavorFlags;
typedef OSStatus (*PasteboardPromiseKeeperProcPtr)(PasteboardRef pasteboard, PasteboardItemID item, CFStringRef flavorType, void *context);

#define kPasteboardClipboard CFSTR("com.apple.pasteboard.clipboard")
#define kPasteboardFind CFSTR("com.apple.pasteboard.find")
#define kPasteboardUniqueName ((CFStringRef)NULL)
#define kPasteboardTypeFileURLPromise CFSTR("com.apple.pasteboard.promised-file-url")

enum {
    kPasteboardModified = (1 << 0),
    kPasteboardClientIsOwner = (1 << 1),
};

enum {
    kPasteboardFlavorNoFlags = 0,
    kPasteboardFlavorSenderOnly = (1 << 0),
    kPasteboardFlavorSenderTranslated = (1 << 1),
    kPasteboardFlavorNotSaved = (1 << 2),
    kPasteboardFlavorRequestOnly = (1 << 3),
    kPasteboardFlavorSystemTranslated = (1 << 8),
    kPasteboardFlavorPromised = (1 << 9),
};

enum {
    badPasteboardSyncErr = -25130,
    badPasteboardIndexErr = -25134,
    badPasteboardItemErr = -25135,
    badPasteboardFlavorErr = -25133,
    duplicatePasteboardFlavorErr = -25132,
    notPasteboardOwnerErr = -25131,
    noPasteboardPromiseKeeperErr = -25136,
    cantGetFlavorErr = -1854,
};

extern OSStatus PasteboardCreate(CFStringRef inName, PasteboardRef *outPasteboard);
extern OSStatus PasteboardCopyName(PasteboardRef inPasteboard, CFStringRef *outName);
extern PasteboardSyncFlags PasteboardSynchronize(PasteboardRef inPasteboard);
extern OSStatus PasteboardClear(PasteboardRef inPasteboard);
extern OSStatus PasteboardGetItemCount(PasteboardRef inPasteboard, ItemCount *outItemCount);
extern OSStatus PasteboardGetItemIdentifier(PasteboardRef inPasteboard, CFIndex inIndex, PasteboardItemID *outItem);
extern OSStatus PasteboardCopyItemFlavors(PasteboardRef inPasteboard, PasteboardItemID inItem, CFArrayRef *outFlavorTypes);
extern OSStatus PasteboardGetItemFlavorFlags(PasteboardRef inPasteboard, PasteboardItemID inItem, CFStringRef inFlavorType, PasteboardFlavorFlags *outFlags);
extern OSStatus PasteboardCopyItemFlavorData(PasteboardRef inPasteboard, PasteboardItemID inItem, CFStringRef inFlavorType, CFDataRef *outData);
extern OSStatus PasteboardPutItemFlavor(PasteboardRef inPasteboard, PasteboardItemID inItem, CFStringRef inFlavorType, CFDataRef inData, PasteboardFlavorFlags inFlags);
extern OSStatus PasteboardSetPromiseKeeper(PasteboardRef inPasteboard, PasteboardPromiseKeeperProcPtr inPromiseKeeper, void *inContext);
extern OSStatus PasteboardResolvePromises(PasteboardRef inPasteboard);
extern OSStatus PasteboardCopyPasteLocation(PasteboardRef inPasteboard, CFURLRef *outPasteLocation);
extern OSStatus PasteboardSetPasteLocation(PasteboardRef inPasteboard, CFURLRef inPasteLocation);

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus
extern "C" {
#endif

#ifndef _PD_RGBCOLOR_DEFINED
#define _PD_RGBCOLOR_DEFINED
typedef struct RGBColor {
    unsigned short red;
    unsigned short green;
    unsigned short blue;
} RGBColor;
#endif

typedef SInt16 IconAlignmentType;
typedef SInt16 IconTransformType;
typedef UInt32 PlotIconRefFlags;

enum {
    kAlignNone = 0x00,
    kAlignCenter = 0x0F,
    kTransformNone = 0x00,
    kPlotIconRefNormalFlags = 0,
    kPlotIconRefNoImage = (1 << 1),
    kPlotIconRefNoMask = (1 << 2),
};

enum {
    kQuestionMarkIcon = 'ques',
    kAlertNoteIcon = 'note',
    kAlertCautionIcon = 'caut',
    kAlertStopIcon = 'stop',
    kTrashIcon = 'trsh',
    kFullTrashIcon = 'ftrh',
    kComputerIcon = 'root',
    kDesktopIcon = 'desk',
    kGenericFloppyIcon = 'flpy',
    kGenericHardDiskIcon = 'hdsk',
    kGenericCDROMIcon = 'cddr',
    kGenericNetworkIcon = 'gnet',
    kGenericFolderIcon = 'fldr',
    kOpenFolderIcon = 'ofld',
    kGenericDocumentIcon = 'docu',
    kGenericApplicationIcon = 'APPL',
    kGenericPreferencesIcon = 'pref',
    kSystemFolderIcon = 'macf',
    kAliasBadgeIcon = 'abdg',
    kLockedBadgeIcon = 'lbdg',
    kToolbarCustomizeIcon = 'tcus',
    kToolbarDeleteIcon = 'tdel',
    kToolbarFavoritesIcon = 'tfav',
    kToolbarHomeIcon = 'thom',
    kToolbarDesktopFolderIcon = 'tDsk',
    kToolbarApplicationsFolderIcon = 'tAps',
    kToolbarDocumentsFolderIcon = 'tDoc',
    kToolbarDownloadsFolderIcon = 'tDwn',
    kToolbarMovieFolderIcon = 'tMov',
    kToolbarMusicFolderIcon = 'tMus',
    kToolbarPicturesFolderIcon = 'tPic',
    kToolbarPublicFolderIcon = 'tPub',
    kToolbarSitesFolderIcon = 'tSit',
    kToolbarUtilitiesFolderIcon = 'tUtl',
};

extern OSStatus PlotIconRefInContext(CGContextRef inContext, const CGRect *inRect, IconAlignmentType inAlign, IconTransformType inTransform, const RGBColor *inLabelColor, PlotIconRefFlags inFlags, IconRef inIconRef);

typedef const struct __AXTextMarker *AXTextMarkerRef;
typedef const struct __AXTextMarkerRange *AXTextMarkerRangeRef;

extern CFTypeID AXTextMarkerGetTypeID(void);
extern AXTextMarkerRef AXTextMarkerCreate(CFAllocatorRef allocator, const UInt8 *bytes, CFIndex length);
extern CFIndex AXTextMarkerGetLength(AXTextMarkerRef marker);
extern const UInt8 *AXTextMarkerGetBytePtr(AXTextMarkerRef marker);

extern CFTypeID AXTextMarkerRangeGetTypeID(void);
extern AXTextMarkerRangeRef AXTextMarkerRangeCreate(CFAllocatorRef allocator, AXTextMarkerRef startMarker, AXTextMarkerRef endMarker);
extern AXTextMarkerRef AXTextMarkerRangeCopyStartMarker(AXTextMarkerRangeRef textMarkerRange);
extern AXTextMarkerRef AXTextMarkerRangeCopyEndMarker(AXTextMarkerRangeRef textMarkerRange);

#ifdef __cplusplus
}
#endif
