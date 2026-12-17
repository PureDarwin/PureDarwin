// GameController.h - game controllers, the classes SDL and other toolkits look up
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>

FOUNDATION_EXPORT NSString * const GCControllerDidConnectNotification;
FOUNDATION_EXPORT NSString * const GCControllerDidDisconnectNotification;
FOUNDATION_EXPORT NSString * const GCControllerDidBecomeCurrentNotification;
FOUNDATION_EXPORT NSString * const GCControllerDidStopBeingCurrentNotification;
FOUNDATION_EXPORT NSString * const GCMouseDidConnectNotification;
FOUNDATION_EXPORT NSString * const GCMouseDidDisconnectNotification;

@interface GCMouse : NSObject
+ (NSArray<GCMouse *> *)mice;
+ (GCMouse *)current;
@end

// the names the physical input profile files its elements under
FOUNDATION_EXPORT NSString * const GCInputButtonA;
FOUNDATION_EXPORT NSString * const GCInputButtonB;
FOUNDATION_EXPORT NSString * const GCInputButtonX;
FOUNDATION_EXPORT NSString * const GCInputButtonY;
FOUNDATION_EXPORT NSString * const GCInputButtonMenu;
FOUNDATION_EXPORT NSString * const GCInputButtonOptions;
FOUNDATION_EXPORT NSString * const GCInputButtonHome;
FOUNDATION_EXPORT NSString * const GCInputButtonShare;
FOUNDATION_EXPORT NSString * const GCInputDirectionPad;
FOUNDATION_EXPORT NSString * const GCInputLeftShoulder;
FOUNDATION_EXPORT NSString * const GCInputRightShoulder;
FOUNDATION_EXPORT NSString * const GCInputLeftTrigger;
FOUNDATION_EXPORT NSString * const GCInputRightTrigger;
FOUNDATION_EXPORT NSString * const GCInputLeftThumbstick;
FOUNDATION_EXPORT NSString * const GCInputRightThumbstick;
FOUNDATION_EXPORT NSString * const GCInputLeftThumbstickButton;
FOUNDATION_EXPORT NSString * const GCInputRightThumbstickButton;
FOUNDATION_EXPORT NSString * const GCInputDualShockTouchpadOne;
FOUNDATION_EXPORT NSString * const GCInputDualShockTouchpadTwo;
FOUNDATION_EXPORT NSString * const GCInputDualShockTouchpadButton;
FOUNDATION_EXPORT NSString * const GCInputXboxPaddleOne;
FOUNDATION_EXPORT NSString * const GCInputXboxPaddleTwo;
FOUNDATION_EXPORT NSString * const GCInputXboxPaddleThree;
FOUNDATION_EXPORT NSString * const GCInputXboxPaddleFour;

// where a controller's haptics sit
FOUNDATION_EXPORT NSString * const GCHapticsLocalityDefault;
FOUNDATION_EXPORT NSString * const GCHapticsLocalityAll;
FOUNDATION_EXPORT NSString * const GCHapticsLocalityHandles;
FOUNDATION_EXPORT NSString * const GCHapticsLocalityLeftHandle;
FOUNDATION_EXPORT NSString * const GCHapticsLocalityRightHandle;
FOUNDATION_EXPORT NSString * const GCHapticsLocalityTriggers;
FOUNDATION_EXPORT NSString * const GCHapticsLocalityLeftTrigger;
FOUNDATION_EXPORT NSString * const GCHapticsLocalityRightTrigger;
FOUNDATION_EXPORT const float GCHapticDurationInfinite;

typedef NS_ENUM(NSInteger, GCSystemGestureState) {
    GCSystemGestureStateEnabled = 0,
    GCSystemGestureStateAlwaysReceive = 1,
    GCSystemGestureStateDisabled = 2,
};

@interface GCControllerElement : NSObject
@property (nonatomic, readonly, getter=isAnalog) BOOL analog;
@property (nonatomic) GCSystemGestureState preferredSystemGestureState;
@property (nonatomic, readonly, copy) NSString *localizedName;
@property (nonatomic, readonly, copy) NSString *sfSymbolsName;
@end

@interface GCControllerButtonInput : GCControllerElement
@property (nonatomic, readonly) float value;
@property (nonatomic, readonly, getter=isPressed) BOOL pressed;
@property (nonatomic, readonly, getter=isTouched) BOOL touched;
@end

@interface GCControllerAxisInput : GCControllerElement
@property (nonatomic, readonly) float value;
@end

@interface GCColor : NSObject
- (instancetype)initWithRed:(float)red green:(float)green blue:(float)blue;
@property (nonatomic, readonly) float red;
@property (nonatomic, readonly) float green;
@property (nonatomic, readonly) float blue;
@end


typedef NSString *GCHapticsLocality;

typedef NS_ENUM(NSInteger, GCDeviceBatteryState) {
    GCDeviceBatteryStateUnknown = -1,
    GCDeviceBatteryStateDischarging = 0,
    GCDeviceBatteryStateCharging = 1,
    GCDeviceBatteryStateFull = 2,
};


typedef struct { double x, y, z; } GCAcceleration;
typedef struct { double x, y, z; } GCRotationRate;
typedef struct { double x, y, z, w; } GCQuaternion;

@interface GCControllerDirectionPad : GCControllerElement
@property (nonatomic, readonly) GCControllerAxisInput *xAxis;
@property (nonatomic, readonly) GCControllerAxisInput *yAxis;
@property (nonatomic, readonly) GCControllerButtonInput *up;
@property (nonatomic, readonly) GCControllerButtonInput *down;
@property (nonatomic, readonly) GCControllerButtonInput *left;
@property (nonatomic, readonly) GCControllerButtonInput *right;
@end

@interface GCControllerTouchpad : GCControllerElement
@property (nonatomic, readonly) GCControllerDirectionPad *touchSurface;
@property (nonatomic, readonly) GCControllerButtonInput *button;
@end

@interface GCDeviceBattery : NSObject
@property (nonatomic, readonly) float batteryLevel;
@property (nonatomic, readonly) GCDeviceBatteryState batteryState;
@end

@interface GCDeviceLight : NSObject
@property (nonatomic, copy) GCColor *color;
@end

@interface GCDeviceHaptics : NSObject
@property (nonatomic, readonly) NSSet<GCHapticsLocality> *supportedLocalities;
- (id)createEngineWithLocality:(GCHapticsLocality)locality;
@end

@interface GCMotion : NSObject
@property (nonatomic, readonly) GCAcceleration gravity;
@property (nonatomic, readonly) GCAcceleration userAcceleration;
@property (nonatomic, readonly) GCAcceleration acceleration;
@property (nonatomic, readonly) BOOL hasAttitudeAndRotationRate;
@property (nonatomic, readonly) BOOL hasRotationRate;
@property (nonatomic, readonly) BOOL hasGravityAndUserAcceleration;
@property (nonatomic, readonly) GCRotationRate rotationRate;
@property (nonatomic, readonly) GCQuaternion attitude;
@property (nonatomic) BOOL sensorsRequireManualActivation;
@property (nonatomic) BOOL sensorsActive;
@end

@interface GCPhysicalInputProfile : NSObject
@property (nonatomic, readonly) NSDictionary<NSString *, GCControllerElement *> *elements;
@property (nonatomic, readonly) NSDictionary<NSString *, GCControllerButtonInput *> *buttons;
@property (nonatomic, readonly) NSDictionary<NSString *, GCControllerAxisInput *> *axes;
@property (nonatomic, readonly) NSDictionary<NSString *, GCControllerDirectionPad *> *dpads;
@property (nonatomic, readonly) NSSet<GCControllerElement *> *allElements;
@property (nonatomic, readonly) NSSet<GCControllerButtonInput *> *allButtons;
@property (nonatomic, readonly) NSSet<GCControllerAxisInput *> *allAxes;
@property (nonatomic, readonly) NSSet<GCControllerDirectionPad *> *allDpads;
@property (nonatomic, readonly) NSSet<GCControllerTouchpad *> *allTouchpads;
- (GCControllerElement *)objectForKeyedSubscript:(NSString *)key;
@end

@interface GCExtendedGamepad : GCPhysicalInputProfile
@property (nonatomic, readonly) GCControllerDirectionPad *dpad;
@property (nonatomic, readonly) GCControllerButtonInput *buttonA;
@property (nonatomic, readonly) GCControllerButtonInput *buttonB;
@property (nonatomic, readonly) GCControllerButtonInput *buttonX;
@property (nonatomic, readonly) GCControllerButtonInput *buttonY;
@property (nonatomic, readonly) GCControllerButtonInput *buttonMenu;
@property (nonatomic, readonly) GCControllerButtonInput *buttonOptions;
@property (nonatomic, readonly) GCControllerButtonInput *buttonHome;
@property (nonatomic, readonly) GCControllerButtonInput *leftShoulder;
@property (nonatomic, readonly) GCControllerButtonInput *rightShoulder;
@property (nonatomic, readonly) GCControllerButtonInput *leftTrigger;
@property (nonatomic, readonly) GCControllerButtonInput *rightTrigger;
@property (nonatomic, readonly) GCControllerDirectionPad *leftThumbstick;
@property (nonatomic, readonly) GCControllerDirectionPad *rightThumbstick;
@property (nonatomic, readonly) GCControllerButtonInput *leftThumbstickButton;
@property (nonatomic, readonly) GCControllerButtonInput *rightThumbstickButton;
@end

@interface GCMicroGamepad : GCPhysicalInputProfile
@property (nonatomic, readonly) GCControllerDirectionPad *dpad;
@property (nonatomic, readonly) GCControllerButtonInput *buttonA;
@property (nonatomic, readonly) GCControllerButtonInput *buttonX;
@property (nonatomic, readonly) GCControllerButtonInput *buttonMenu;
@property (nonatomic) BOOL reportsAbsoluteDpadValues;
@property (nonatomic) BOOL allowsRotation;
@end

@interface GCController : NSObject
+ (NSArray<GCController *> *)controllers;
+ (GCController *)current;
+ (BOOL)supportsHIDDevice:(void *)device;
+ (void)startWirelessControllerDiscoveryWithCompletionHandler:(void (^)(void))completionHandler;
+ (void)stopWirelessControllerDiscovery;
@property (nonatomic, readonly, copy) NSString *vendorName;
@property (nonatomic, readonly, copy) NSString *productCategory;
@property (nonatomic) NSInteger playerIndex;
@property (nonatomic, readonly) GCPhysicalInputProfile *physicalInputProfile;
@property (nonatomic, readonly) GCExtendedGamepad *extendedGamepad;
@property (nonatomic, readonly) GCMicroGamepad *microGamepad;
@property (nonatomic, readonly) GCMotion *motion;
@property (nonatomic, readonly) GCDeviceBattery *battery;
@property (nonatomic, readonly) GCDeviceLight *light;
@property (nonatomic, readonly) GCDeviceHaptics *haptics;
@property (nonatomic, readonly, getter=isAttachedToDevice) BOOL attachedToDevice;
@property (nonatomic) BOOL isSnapshot;
+ (BOOL)shouldMonitorBackgroundEvents;
+ (void)setShouldMonitorBackgroundEvents:(BOOL)v;
@end
