/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#ifndef CGDirectDisplay_puredarwin_h
#define CGDirectDisplay_puredarwin_h

#import <CoreGraphics/CoreGraphicsExport.h>
#import <CoreGraphics/CGGeometry.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

COREGRAPHICS_EXPORT void CGDirectDisplaySetMainDisplayBounds(CGRect bounds);

// a display past the main one, in global top-left coordinates with the main display at 0,0: the window server
// picks the id, anything but the main display's 1, and calls again when the display moves or changes size
COREGRAPHICS_EXPORT void CGDirectDisplaySetDisplayBounds(uint32_t display, CGRect bounds);
COREGRAPHICS_EXPORT void CGDirectDisplayRemoveDisplay(uint32_t display);

// the main display's subpixel order and scale, for subpixel text: 0 unknown or vertical, 1 horizontal RGB, 2 horizontal BGR,
// 3 none at all (a chroma-subsampled link), which overrides the user's choice
COREGRAPHICS_EXPORT void CGDirectDisplaySetSubpixelLayout(int layout, int scale);
COREGRAPHICS_EXPORT int CGDirectDisplayGetSubpixelLayout(void);

// one display mode as the window server reports it
struct CGDirectDisplayModeInfo {
    size_t width;
    size_t height;
    double refresh;
    int32_t modeID;
    bool current;
};

// the window server lists and switches modes, CoreGraphics only forwards
struct CGDirectDisplayModeProvider {
    int (*copyModes)(struct CGDirectDisplayModeInfo *modes, int max);
    bool (*setMode)(int32_t modeID);
    void (*keepMode)(void); // the last mode set outlives the app
};

COREGRAPHICS_EXPORT void CGDirectDisplaySetModeProvider(const struct CGDirectDisplayModeProvider *provider);

// asked for the display before its size is known, the window server connects there and reports it
COREGRAPHICS_EXPORT void CGDirectDisplaySetDiscoverer(void (*discover)(void));

// the window server locks the pointer for mouse-look and takes warps while it is locked
struct CGDirectDisplayPointerProvider {
    bool (*associate)(bool connected);
    bool (*warp)(CGPoint point);
    // adds one hide or one show to the cursor's nesting count
    void (*hide)(bool hide);
};

COREGRAPHICS_EXPORT void CGDirectDisplaySetPointerProvider(const struct CGDirectDisplayPointerProvider *provider);

#endif /* CGDirectDisplay_puredarwin_h */
