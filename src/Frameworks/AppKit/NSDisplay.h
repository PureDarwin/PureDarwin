/* Copyright (c) 2006-2007 Christopher J. W. Lloyd
   Copyright (C) 2022-2024 Zoe Knox <zoe@ravynsoft.com>

Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
of the Software, and to permit persons to whom the Software is furnished to do
so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE. */

#import <Foundation/Foundation.h>
#import <AppKit/NSModalResponse.h>
#import <AppKit/NSFont.h>
#ifdef __WSRPC
#import <WindowServer/message.h>
#endif

@class NSEvent, NSColor, NSPasteboard, NSDraggingManager, NSPrintInfo, NSView, NSSavePanel, NSOpenPanel, CGWindow;

#include <pthread.h>

@interface NSDisplay : NSObject {
    NSMutableArray *_eventQueue;
    /* -machServiceLoop: posts events from its own thread while the main thread
     * dequeues them, so every _eventQueue access is serialised. */
    pthread_mutex_t _eventQueueLock;
    NSMutableArray *_screens;
    uint32_t _depth;
    NSPoint pointerPos;
}

+ (NSDisplay *)currentDisplay;

- (NSArray<NSScreen *> *)screens;
- (NSWindowDepth)depth;

- (NSPasteboard *)pasteboardWithName:(NSString *)name;

- (NSDraggingManager *)draggingManager;

- (NSColor *)colorWithName:(NSString *)colorName;
- (void)_addSystemColor:(NSColor *)result forName:(NSString *)colorName;

- (NSTimeInterval)textCaretBlinkInterval;
- (CGFloat)doubleClickInterval;

- (void)hideCursor;
- (void)unhideCursor;

- (id)cursorWithName:(NSString *)name;
- (void)setCursor:(id)cursor;

- (NSEvent *)nextEventMatchingMask:(NSEventMask)mask untilDate:(NSDate *)untilDate inMode:(NSString *)mode dequeue:(BOOL)dequeue;

- (void)discardEventsMatchingMask:(NSEventMask)mask beforeEvent:(NSEvent *)event;

- (void)postEvent:(NSEvent *)event atStart:(BOOL)atStart;
- (void)_postMouseMotion:(NSEvent *)event;

- (BOOL)containsAndRemovePeriodicEvents;

- (NSUInteger)modifierForDefault:(NSString *)key:(NSUInteger)standard;

- (void)beep;

- (NSSet *)allFontFamilyNames;
- (NSArray *)fontTypefacesForFamilyName:(NSString *)name;

- (CGFloat)scrollerWidth;

- (NSModalResponse)runModalPageLayoutWithPrintInfo:(NSPrintInfo *)printInfo;
- (NSModalResponse)runModalPrintPanelWithPrintInfoDictionary:(NSMutableDictionary *)attributes;

- (CGContextRef)graphicsPortForPrintOperationWithView:(NSView *)view printInfo:(NSPrintInfo *)printInfo pageRange:(NSRange)pageRange;

- (NSInteger)savePanel:(NSSavePanel *)savePanel runModalForDirectory:(NSString *)directory file:(NSString *)file;
- (NSInteger)openPanel:(NSOpenPanel *)openPanel runModalForDirectory:(NSString *)directory file:(NSString *)file types:(NSArray *)types;

- (NSPoint)mouseLocation;
- (NSUInteger)currentModifierFlags;

@end
