// GameController.m - game controllers on a system with no controller service
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// no controller ever connects, so toolkits such as SDL fall back to reading HID devices through IOKit

#import "GameController.h"
#include <math.h>

NSString * const GCControllerDidConnectNotification = @"GCControllerDidConnectNotification";
NSString * const GCControllerDidDisconnectNotification = @"GCControllerDidDisconnectNotification";
NSString * const GCControllerDidBecomeCurrentNotification = @"GCControllerDidBecomeCurrentNotification";
NSString * const GCControllerDidStopBeingCurrentNotification = @"GCControllerDidStopBeingCurrentNotification";
NSString * const GCMouseDidConnectNotification = @"GCMouseDidConnectNotification";
NSString * const GCMouseDidDisconnectNotification = @"GCMouseDidDisconnectNotification";

// Mouse events are delivered through AppKit. GameController has no mouse provider.
@implementation GCMouse
+ (NSArray<GCMouse *> *)mice { return @[]; }
+ (GCMouse *)current { return nil; }
@end

NSString * const GCInputButtonA = @"Button A";
NSString * const GCInputButtonB = @"Button B";
NSString * const GCInputButtonX = @"Button X";
NSString * const GCInputButtonY = @"Button Y";
NSString * const GCInputButtonMenu = @"Button Menu";
NSString * const GCInputButtonOptions = @"Button Options";
NSString * const GCInputButtonHome = @"Button Home";
NSString * const GCInputButtonShare = @"Button Share";
NSString * const GCInputDirectionPad = @"Direction Pad";
NSString * const GCInputLeftShoulder = @"Left Shoulder";
NSString * const GCInputRightShoulder = @"Right Shoulder";
NSString * const GCInputLeftTrigger = @"Left Trigger";
NSString * const GCInputRightTrigger = @"Right Trigger";
NSString * const GCInputLeftThumbstick = @"Left Thumbstick";
NSString * const GCInputRightThumbstick = @"Right Thumbstick";
NSString * const GCInputLeftThumbstickButton = @"Left Thumbstick Button";
NSString * const GCInputRightThumbstickButton = @"Right Thumbstick Button";
NSString * const GCInputDualShockTouchpadOne = @"Touchpad 1";
NSString * const GCInputDualShockTouchpadTwo = @"Touchpad 2";
NSString * const GCInputDualShockTouchpadButton = @"Touchpad Button";
NSString * const GCInputXboxPaddleOne = @"Paddle 1";
NSString * const GCInputXboxPaddleTwo = @"Paddle 2";
NSString * const GCInputXboxPaddleThree = @"Paddle 3";
NSString * const GCInputXboxPaddleFour = @"Paddle 4";

NSString * const GCHapticsLocalityDefault = @"Default";
NSString * const GCHapticsLocalityAll = @"All";
NSString * const GCHapticsLocalityHandles = @"Handles";
NSString * const GCHapticsLocalityLeftHandle = @"Left Handle";
NSString * const GCHapticsLocalityRightHandle = @"Right Handle";
NSString * const GCHapticsLocalityTriggers = @"Triggers";
NSString * const GCHapticsLocalityLeftTrigger = @"Left Trigger";
NSString * const GCHapticsLocalityRightTrigger = @"Right Trigger";
const float GCHapticDurationInfinite = INFINITY;

@implementation GCControllerElement
- (BOOL)isAnalog { return NO; }
- (NSString *)localizedName { return nil; }
- (NSString *)sfSymbolsName { return nil; }
@end

@implementation GCControllerButtonInput
- (float)value { return 0; }
- (BOOL)isPressed { return NO; }
- (BOOL)isTouched { return NO; }
@end

@implementation GCControllerAxisInput
- (float)value { return 0; }
@end

@implementation GCColor {
    float _red, _green, _blue;
}

- (instancetype)initWithRed:(float)red green:(float)green blue:(float)blue
{
    if ((self = [super init]) != nil) {
        _red = red;
        _green = green;
        _blue = blue;
    }
    return self;
}

- (float)red { return _red; }
- (float)green { return _green; }
- (float)blue { return _blue; }
@end

@implementation GCController
@synthesize playerIndex = _playerIndex;

+ (NSArray<GCController *> *)controllers { return @[]; }
+ (GCController *)current { return nil; }
// HID game pads stay with IOKit, where SDL's own HID driver reads them
+ (BOOL)supportsHIDDevice:(void *)device { return NO; }

// discovery finds nothing and finishes straight away, on the main queue as GameController's does
+ (void)startWirelessControllerDiscoveryWithCompletionHandler:(void (^)(void))completionHandler
{
    if (completionHandler != nil)
        dispatch_async(dispatch_get_main_queue(), completionHandler);
}

+ (void)stopWirelessControllerDiscovery {}
- (NSString *)vendorName { return nil; }
- (NSString *)productCategory { return @"Unknown"; }
+ (BOOL)shouldMonitorBackgroundEvents { return NO; }
+ (void)setShouldMonitorBackgroundEvents:(BOOL)v { (void)v; }
- (GCPhysicalInputProfile *)physicalInputProfile { return nil; }
- (GCExtendedGamepad *)extendedGamepad { return nil; }
- (GCMicroGamepad *)microGamepad { return nil; }
- (GCMotion *)motion { return nil; }
- (GCDeviceBattery *)battery { return nil; }
- (GCDeviceLight *)light { return nil; }
- (GCDeviceHaptics *)haptics { return nil; }
- (BOOL)isAttachedToDevice { return NO; }
- (BOOL)isSnapshot { return NO; }
- (void)setIsSnapshot:(BOOL)v { (void)v; }
@end

// controller profiles callers test a controller's class against, no controller connects

@implementation GCControllerDirectionPad
- (GCControllerAxisInput *)xAxis { return nil; }
- (GCControllerAxisInput *)yAxis { return nil; }
- (GCControllerButtonInput *)up { return nil; }
- (GCControllerButtonInput *)down { return nil; }
- (GCControllerButtonInput *)left { return nil; }
- (GCControllerButtonInput *)right { return nil; }
@end
@implementation GCControllerTouchpad
- (GCControllerDirectionPad *)touchSurface { return nil; }
- (GCControllerButtonInput *)button { return nil; }
@end
@implementation GCDeviceBattery
- (float)batteryLevel { return 0.0f; }
- (GCDeviceBatteryState)batteryState { return GCDeviceBatteryStateUnknown; }
@end
@implementation GCDeviceLight
- (GCColor *)color { return nil; }
- (void)setColor:(GCColor *)c { (void)c; }
@end
@implementation GCDeviceHaptics
- (NSSet<GCHapticsLocality> *)supportedLocalities { return [NSSet set]; }
- (id)createEngineWithLocality:(GCHapticsLocality)l { (void)l; return nil; }
@end
@implementation GCMotion
- (GCAcceleration)gravity { GCAcceleration a = {0,0,0}; return a; }
- (GCAcceleration)userAcceleration { GCAcceleration a = {0,0,0}; return a; }
- (GCAcceleration)acceleration { GCAcceleration a = {0,0,0}; return a; }
- (BOOL)hasAttitudeAndRotationRate { return NO; }
- (BOOL)hasRotationRate { return NO; }
- (BOOL)hasGravityAndUserAcceleration { return NO; }
- (GCRotationRate)rotationRate { GCRotationRate r = {0,0,0}; return r; }
- (GCQuaternion)attitude { GCQuaternion q = {0,0,0,1}; return q; }
- (BOOL)sensorsRequireManualActivation { return NO; }
- (void)setSensorsRequireManualActivation:(BOOL)v { (void)v; }
- (BOOL)sensorsActive { return NO; }
- (void)setSensorsActive:(BOOL)v { (void)v; }
@end
@implementation GCPhysicalInputProfile
- (NSDictionary *)elements { return @{}; }
- (NSDictionary *)buttons { return @{}; }
- (NSDictionary *)axes { return @{}; }
- (NSDictionary *)dpads { return @{}; }
- (NSSet *)allElements { return [NSSet set]; }
- (NSSet *)allButtons { return [NSSet set]; }
- (NSSet *)allAxes { return [NSSet set]; }
- (NSSet *)allDpads { return [NSSet set]; }
- (NSSet *)allTouchpads { return [NSSet set]; }
- (GCControllerElement *)objectForKeyedSubscript:(NSString *)k { (void)k; return nil; }
@end
@implementation GCMicroGamepad
- (GCControllerDirectionPad *)dpad { return nil; }
- (GCControllerButtonInput *)buttonA { return nil; }
- (GCControllerButtonInput *)buttonX { return nil; }
- (GCControllerButtonInput *)buttonMenu { return nil; }
- (BOOL)reportsAbsoluteDpadValues { return NO; }
- (void)setReportsAbsoluteDpadValues:(BOOL)v { (void)v; }
- (BOOL)allowsRotation { return NO; }
- (void)setAllowsRotation:(BOOL)v { (void)v; }
@end
@implementation GCExtendedGamepad
- (GCControllerDirectionPad *)dpad { return nil; }
- (GCControllerButtonInput *)buttonA { return nil; }
- (GCControllerButtonInput *)buttonB { return nil; }
- (GCControllerButtonInput *)buttonX { return nil; }
- (GCControllerButtonInput *)buttonY { return nil; }
- (GCControllerButtonInput *)buttonMenu { return nil; }
- (GCControllerButtonInput *)buttonOptions { return nil; }
- (GCControllerButtonInput *)buttonHome { return nil; }
- (GCControllerButtonInput *)leftShoulder { return nil; }
- (GCControllerButtonInput *)rightShoulder { return nil; }
- (GCControllerButtonInput *)leftTrigger { return nil; }
- (GCControllerButtonInput *)rightTrigger { return nil; }
- (GCControllerDirectionPad *)leftThumbstick { return nil; }
- (GCControllerDirectionPad *)rightThumbstick { return nil; }
- (GCControllerButtonInput *)leftThumbstickButton { return nil; }
- (GCControllerButtonInput *)rightThumbstickButton { return nil; }
@end

@interface GCXboxGamepad : GCExtendedGamepad
@end
@implementation GCXboxGamepad
@end

@interface GCDualShockGamepad : GCExtendedGamepad
@end
@implementation GCDualShockGamepad
@end

@interface GCDualSenseGamepad : GCExtendedGamepad
@end
@implementation GCDualSenseGamepad
@end

// keyboards reach apps as AppKit key events, none is offered as a game controller device
@interface GCKeyboard : NSObject
@end
@implementation GCKeyboard
+ (GCKeyboard *)coalescedKeyboard { return nil; }
- (id)keyboardInput { return nil; }
@end
