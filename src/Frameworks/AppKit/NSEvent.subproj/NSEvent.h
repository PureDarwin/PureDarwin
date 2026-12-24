/* Copyright (c) 2006-2007 Christopher J. W. Lloyd
                 2010 Markus Hitter <mah@jump-ing.de>

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <Foundation/Foundation.h>
#import <AppKit/AppKitExport.h>
#import <CoreGraphics/CGEvent.h>

@class NSWindow, NSGraphicsContext, NSTrackingArea;

NS_ASSUME_NONNULL_BEGIN


// cocoa's NSEventType numbers (NSUInteger-sized, as Xcode-built apps read them), masks are 1 << type in 64 bits
typedef NSUInteger NSEventType;
enum {
    NSLeftMouseDown = 1,
    NSLeftMouseUp = 2,
    NSRightMouseDown = 3,
    NSRightMouseUp = 4,
    NSMouseMoved = 5,
    NSLeftMouseDragged = 6,
    NSRightMouseDragged = 7,
    NSMouseEntered = 8,
    NSMouseExited = 9,
    NSKeyDown = 10,
    NSKeyUp = 11,
    NSFlagsChanged = 12,
    NSAppKitDefined = 13,
    NSSystemDefined = 14,
    NSApplicationDefined = 15,
    NSPeriodic = 16,
    NSCursorUpdate = 17,
    NSEventTypeRotate = 18,
    NSEventTypeBeginGesture = 19,
    NSEventTypeEndGesture = 20,
    NSScrollWheel = 22,
    NSTabletPoint = 23,
    NSTabletProximity = 24,
    NSOtherMouseDown = 25,
    NSOtherMouseUp = 26,
    NSOtherMouseDragged = 27,
    NSEventTypeGesture = 29,
    NSEventTypeMagnify = 30,
    NSEventTypeSwipe = 31,
    NSEventTypeSmartMagnify = 32,
    NSEventTypeQuickLook = 33,
    NSEventTypePressure = 34,
    NSEventTypeDirectTouch = 37,
    NSEventTypeChangeMode = 38,
    // types of Cocotron's own, past every Cocoa type
    NSPlatformSpecific = 60,
    NSPlatformSpecificDisplayEvent = 61,
    NSAppKitSystem = 62
};

typedef unsigned long long NSEventMask;

enum : NSEventMask {
    NSLeftMouseDownMask = 1ULL << NSLeftMouseDown,
    NSLeftMouseUpMask = 1ULL << NSLeftMouseUp,
    NSRightMouseDownMask = 1ULL << NSRightMouseDown,
    NSRightMouseUpMask = 1ULL << NSRightMouseUp,
    NSMouseMovedMask = 1ULL << NSMouseMoved,
    NSLeftMouseDraggedMask = 1ULL << NSLeftMouseDragged,
    NSRightMouseDraggedMask = 1ULL << NSRightMouseDragged,
    NSMouseEnteredMask = 1ULL << NSMouseEntered,
    NSMouseExitedMask = 1ULL << NSMouseExited,
    NSKeyDownMask = 1ULL << NSKeyDown,
    NSKeyUpMask = 1ULL << NSKeyUp,
    NSFlagsChangedMask = 1ULL << NSFlagsChanged,
    NSAppKitDefinedMask = 1ULL << NSAppKitDefined,
    NSSystemDefinedMask = 1ULL << NSSystemDefined,
    NSApplicationDefinedMask = 1ULL << NSApplicationDefined,
    NSPeriodicMask = 1ULL << NSPeriodic,
    NSCursorUpdateMask = 1ULL << NSCursorUpdate,
    NSScrollWheelMask = 1ULL << NSScrollWheel,
    NSTabletPointMask = 1ULL << NSTabletPoint,
    NSTabletProximityMask = 1ULL << NSTabletProximity,
    NSOtherMouseDownMask = 1ULL << NSOtherMouseDown,
    NSOtherMouseUpMask = 1ULL << NSOtherMouseUp,
    NSOtherMouseDraggedMask = 1ULL << NSOtherMouseDragged,
    NSAnyEventMask = ~0ULL,

    NSPlatformSpecificDisplayMask = 1ULL << NSPlatformSpecificDisplayEvent,
};

enum : NSEventMask {
    NSEventMaskLeftMouseDown = NSLeftMouseDownMask,
    NSEventMaskLeftMouseUp = NSLeftMouseUpMask,
    NSEventMaskRightMouseDown = NSRightMouseDownMask,
    NSEventMaskRightMouseUp = NSRightMouseUpMask,
    NSEventMaskMouseMoved = NSMouseMovedMask,
    NSEventMaskLeftMouseDragged = NSLeftMouseDraggedMask,
    NSEventMaskRightMouseDragged = NSRightMouseDraggedMask,
    NSEventMaskMouseEntered = NSMouseEnteredMask,
    NSEventMaskMouseExited = NSMouseExitedMask,
    NSEventMaskKeyDown = NSKeyDownMask,
    NSEventMaskKeyUp = NSKeyUpMask,
    NSEventMaskFlagsChanged = NSFlagsChangedMask,
    NSEventMaskAppKitDefined = NSAppKitDefinedMask,
    NSEventMaskSystemDefined = NSSystemDefinedMask,
    NSEventMaskApplicationDefined = NSApplicationDefinedMask,
    NSEventMaskPeriodic = NSPeriodicMask,
    NSEventMaskCursorUpdate = NSCursorUpdateMask,
    NSEventMaskScrollWheel = NSScrollWheelMask,
    NSEventMaskOtherMouseDown = NSOtherMouseDownMask,
    NSEventMaskOtherMouseUp = NSOtherMouseUpMask,
    NSEventMaskOtherMouseDragged = NSOtherMouseDraggedMask,
    NSEventMaskAny = NSAnyEventMask
};

enum {
    NSAlphaShiftKeyMask = 1 << 16,
    NSShiftKeyMask = 1 << 17,
    NSControlKeyMask = 1 << 18,
    NSAlternateKeyMask = 1 << 19,
    NSCommandKeyMask = 1 << 20,
    NSNumericPadKeyMask = 1 << 21,
    NSHelpKeyMask = 1 << 22,
    NSFunctionKeyMask = 1 << 23,
    NSDeviceIndependentModifierFlagsMask = 0xffff0000UL
};

enum {
    NSEventTypeLeftMouseDown = NSLeftMouseDown,
    NSEventTypeLeftMouseUp = NSLeftMouseUp,
    NSEventTypeRightMouseDown = NSRightMouseDown,
    NSEventTypeRightMouseUp = NSRightMouseUp,
    NSEventTypeMouseMoved = NSMouseMoved,
    NSEventTypeLeftMouseDragged = NSLeftMouseDragged,
    NSEventTypeRightMouseDragged = NSRightMouseDragged,
    NSEventTypeMouseEntered = NSMouseEntered,
    NSEventTypeMouseExited = NSMouseExited,
    NSEventTypeKeyDown = NSKeyDown,
    NSEventTypeKeyUp = NSKeyUp,
    NSEventTypeFlagsChanged = NSFlagsChanged,
    NSEventTypeScrollWheel = NSScrollWheel,
    NSEventTypeOtherMouseDown = NSOtherMouseDown,
    NSEventTypeOtherMouseUp = NSOtherMouseUp,
    NSEventTypeOtherMouseDragged = NSOtherMouseDragged,
    NSEventTypeAppKitDefined = NSAppKitDefined,
    NSEventTypeSystemDefined = NSSystemDefined,
    NSEventTypeApplicationDefined = NSApplicationDefined,
    NSEventTypePeriodic = NSPeriodic,
    NSEventTypeCursorUpdate = NSCursorUpdate,
    NSEventTypeTabletPoint = NSTabletPoint,
    NSEventTypeTabletProximity = NSTabletProximity
};

typedef NSUInteger NSEventModifierFlags;

enum {
    NSEventModifierFlagCapsLock = NSAlphaShiftKeyMask,
    NSEventModifierFlagShift = NSShiftKeyMask,
    NSEventModifierFlagControl = NSControlKeyMask,
    NSEventModifierFlagOption = NSAlternateKeyMask,
    NSEventModifierFlagCommand = NSCommandKeyMask,
    NSEventModifierFlagNumericPad = NSNumericPadKeyMask,
    NSEventModifierFlagHelp = NSHelpKeyMask,
    NSEventModifierFlagFunction = NSFunctionKeyMask,
    NSEventModifierFlagDeviceIndependentFlagsMask = NSDeviceIndependentModifierFlagsMask
};

enum {
    NSUpArrowFunctionKey = 0xF700,
    NSDownArrowFunctionKey = 0xF701,
    NSLeftArrowFunctionKey = 0xF702,
    NSRightArrowFunctionKey = 0xF703,
    NSF1FunctionKey = 0xF704,
    NSF2FunctionKey = 0xF705,
    NSF3FunctionKey = 0xF706,
    NSF4FunctionKey = 0xF707,
    NSF5FunctionKey = 0xF708,
    NSF6FunctionKey = 0xF709,
    NSF7FunctionKey = 0xF70A,
    NSF8FunctionKey = 0xF70B,
    NSF9FunctionKey = 0xF70C,
    NSF10FunctionKey = 0xF70D,
    NSF11FunctionKey = 0xF70E,
    NSF12FunctionKey = 0xF70F,
    NSF13FunctionKey = 0xF710,
    NSF14FunctionKey = 0xF711,
    NSF15FunctionKey = 0xF712,
    NSF16FunctionKey = 0xF713,
    NSF17FunctionKey = 0xF714,
    NSF18FunctionKey = 0xF715,
    NSF19FunctionKey = 0xF716,
    NSF20FunctionKey = 0xF717,
    NSF21FunctionKey = 0xF718,
    NSF22FunctionKey = 0xF719,
    NSF23FunctionKey = 0xF71A,
    NSF24FunctionKey = 0xF71B,
    NSF25FunctionKey = 0xF71C,
    NSF26FunctionKey = 0xF71D,
    NSF27FunctionKey = 0xF71E,
    NSF28FunctionKey = 0xF71F,
    NSF29FunctionKey = 0xF720,
    NSF30FunctionKey = 0xF721,
    NSF31FunctionKey = 0xF722,
    NSF32FunctionKey = 0xF723,
    NSF33FunctionKey = 0xF724,
    NSF34FunctionKey = 0xF725,
    NSF35FunctionKey = 0xF726,
    NSInsertFunctionKey = 0xF727,
    NSDeleteFunctionKey = 0xF728,
    NSHomeFunctionKey = 0xF729,
    NSBeginFunctionKey = 0xF72A,
    NSEndFunctionKey = 0xF72B,
    NSPageUpFunctionKey = 0xF72C,
    NSPageDownFunctionKey = 0xF72D,
    NSPrintScreenFunctionKey = 0xF72E,
    NSScrollLockFunctionKey = 0xF72F,
    NSPauseFunctionKey = 0xF730,
    NSSysReqFunctionKey = 0xF731,
    NSBreakFunctionKey = 0xF732,
    NSResetFunctionKey = 0xF733,
    NSStopFunctionKey = 0xF734,
    NSMenuFunctionKey = 0xF735,
    NSUserFunctionKey = 0xF736,
    NSSystemFunctionKey = 0xF737,
    NSPrintFunctionKey = 0xF738,
    NSClearLineFunctionKey = 0xF739,
    NSClearDisplayFunctionKey = 0xF73A,
    NSInsertLineFunctionKey = 0xF73B,
    NSDeleteLineFunctionKey = 0xF73C,
    NSInsertCharFunctionKey = 0xF73D,
    NSDeleteCharFunctionKey = 0xF73E,
    NSPrevFunctionKey = 0xF73F,
    NSNextFunctionKey = 0xF740,
    NSSelectFunctionKey = 0xF741,
    NSExecuteFunctionKey = 0xF742,
    NSUndoFunctionKey = 0xF743,
    NSRedoFunctionKey = 0xF744,
    NSFindFunctionKey = 0xF745,
    NSHelpFunctionKey = 0xF746,
    NSModeSwitchFunctionKey = 0xF747
};

enum {
    NSApplicationActivated = 0,
    NSApplicationDeactivated = 1
};

@interface NSEvent : NSObject <NSCopying> {
    NSInteger _type;
    NSTimeInterval _timestamp;
    NSPoint _locationInWindow;
    NSUInteger _modifierFlags;
    NSInteger _windowNumber;
}

+ (NSPoint)mouseLocation;
+ (NSEventModifierFlags)modifierFlags;

- (instancetype)initWithType:(NSEventType)type location:(NSPoint)location modifierFlags:(NSUInteger)modifierFlags window:(NSWindow *)window;

// FIXME: get rid of
+ (NSEvent *)mouseEventWithType:(NSEventType)type location:(NSPoint)location modifierFlags:(NSUInteger)modifierFlags window:(NSWindow *)window clickCount:(NSInteger)clickCount deltaX:(float)deltaX deltaY:(float)deltaY;

// FIXME: get rid of
+ (NSEvent *)mouseEventWithType:(NSEventType)type location:(NSPoint)location modifierFlags:(NSUInteger)modifierFlags window:(NSWindow *)window deltaY:(float)deltaY;

+ (NSEvent *)enterExitEventWithType:(NSEventType)type location:(NSPoint)location modifierFlags:(NSUInteger)flags timestamp:(NSTimeInterval)timestamp windowNumber:(NSInteger)windowNumber context:(NSGraphicsContext *)context eventNumber:(NSInteger)eventNumber trackingNumber:(NSInteger)tracking userData:(void *)userData;

+ (NSEvent *)mouseEventWithType:(NSEventType)type location:(NSPoint)location modifierFlags:(NSUInteger)flags timestamp:(NSTimeInterval)timestamp windowNumber:(NSInteger)windowNumber context:(NSGraphicsContext *)context eventNumber:(NSInteger)eventNumber clickCount:(NSInteger)clickCount pressure:(float)pressure;

+ (NSEvent *)keyEventWithType:(NSEventType)type location:(NSPoint)location modifierFlags:(NSEventModifierFlags)modifierFlags timestamp:(NSTimeInterval)timestamp windowNumber:(NSInteger)windowNumber context:(NSGraphicsContext *)context characters:(NSString *)characters charactersIgnoringModifiers:(NSString *)charactersIgnoringModifiers isARepeat:(BOOL)isARepeat keyCode:(unsigned short)keyCode;

+ (NSEvent *)otherEventWithType:(NSEventType)type location:(NSPoint)location modifierFlags:(NSUInteger)flags timestamp:(NSTimeInterval)timestamp windowNumber:(NSInteger)windowNum context:(NSGraphicsContext *)context subtype:(short)subtype data1:(NSInteger)data1 data2:(NSInteger)data2;

- (NSEventType)type;
- (NSTimeInterval)timestamp;
- (NSPoint)locationInWindow;
- (NSEventModifierFlags)modifierFlags;
- (nullable NSWindow *)window;
- (NSInteger)windowNumber;

- (NSInteger)clickCount;
- (CGFloat)deltaX;
- (CGFloat)deltaY;
- (BOOL)isARepeat;
- (NSInteger)buttonNumber;
- (BOOL)hasPreciseScrollingDeltas;
- (CGFloat)scrollingDeltaX;
- (CGFloat)scrollingDeltaY;
+ (NSUInteger)pressedMouseButtons;
+ (NSTimeInterval)doubleClickInterval;
+ (NSTimeInterval)keyRepeatDelay;
+ (NSTimeInterval)keyRepeatInterval;
+ (id)addLocalMonitorForEventsMatchingMask:(NSEventMask)mask handler:(NSEvent *(^)(NSEvent *event))block;
+ (id)addGlobalMonitorForEventsMatchingMask:(NSEventMask)mask handler:(void (^)(NSEvent *event))block;
+ (void)removeMonitor:(id)monitor;
- (CGFloat)deltaZ;

- (nullable NSString *)characters;
- (nullable NSString *)charactersIgnoringModifiers;
- (NSString *)charactersByApplyingModifiers:(NSEventModifierFlags)modifiers;
- (unsigned short)keyCode;

+ (void)startPeriodicEventsAfterDelay:(NSTimeInterval)delay withPeriod:(NSTimeInterval)period;
+ (void)stopPeriodicEvents;

- (short)subtype;
- (NSInteger)data1;
- (NSInteger)data2;
- (NSInteger)trackingNumber;
- (nullable NSTrackingArea *)trackingArea;
- (nullable void *)userData;

@property (readonly, getter=isARepeat) BOOL ARepeat;
@end

// inline as in Apple's header, so code built here imports nothing for it
NS_INLINE NSEventMask NSEventMaskFromType(NSEventType type) {
    return type < 64 ? 1ULL << type : 0;
}

typedef NS_OPTIONS(NSUInteger, NSEventPhase) {
    NSEventPhaseNone = 0,
    NSEventPhaseBegan = 1 << 0,
    NSEventPhaseStationary = 1 << 1,
    NSEventPhaseChanged = 1 << 2,
    NSEventPhaseEnded = 1 << 3,
    NSEventPhaseCancelled = 1 << 4,
    NSEventPhaseMayBegin = 1 << 5,
};

typedef NS_ENUM(short, NSEventSubtype) {
    NSEventSubtypeWindowExposed = 0,
    NSEventSubtypeApplicationActivated = 1,
    NSEventSubtypeApplicationDeactivated = 2,
    NSEventSubtypeWindowMoved = 4,
    NSEventSubtypeScreenChanged = 8,
    NSEventSubtypeMouseEvent = 0,
    NSEventSubtypeTabletPoint = 1,
    NSEventSubtypeTabletProximity = 2,
    NSEventSubtypeTouch = 3,
};

@interface NSEvent (ModernEvents)
@property(readonly) NSEventPhase phase;
@property(readonly) NSEventPhase momentumPhase;
@property(readonly) NSInteger stage;
@property(readonly) CGFloat stageTransition;
@property(readonly) float tangentialPressure;
@property(readonly) NSPoint tilt;
@property(readonly) float rotation;
@property(readonly) CGFloat magnification;
@property(readonly) BOOL isEnteringProximity;
@property(readonly, getter=isDirectionInvertedFromDevice) BOOL directionInvertedFromDevice;
@property(readonly) CGEventRef CGEvent;
typedef NS_OPTIONS(NSUInteger, NSEventSwipeTrackingOptions) {
    NSEventSwipeTrackingLockDirection = 0x1UL << 0,
    NSEventSwipeTrackingClampGestureAmount = 0x1UL << 1,
};

+ (BOOL)isSwipeTrackingFromScrollEventsEnabled;
#ifdef __BLOCKS__
- (void)trackSwipeEventWithOptions:(NSEventSwipeTrackingOptions)options dampenAmountThresholdMin:(CGFloat)minDampenThreshold max:(CGFloat)maxDampenThreshold usingHandler:(void (^)(CGFloat gestureAmount, NSEventPhase phase, BOOL isComplete, BOOL *stop))trackingHandler;
#endif
+ (BOOL)isMouseCoalescingEnabled;
+ (void)setMouseCoalescingEnabled:(BOOL)enabled;
+ (NSEvent *)eventWithCGEvent:(CGEventRef)cgEvent;
@end


NS_ASSUME_NONNULL_END
