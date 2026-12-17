// CoreLocation.h - CoreLocation public declarations
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#pragma once

#import <Foundation/Foundation.h>

typedef double CLLocationDegrees;
typedef double CLLocationAccuracy;
typedef double CLLocationSpeed;
typedef double CLLocationDirection;
typedef double CLLocationDistance;

typedef struct {
    CLLocationDegrees latitude;
    CLLocationDegrees longitude;
} CLLocationCoordinate2D;

extern const CLLocationAccuracy kCLLocationAccuracyBestForNavigation;
extern const CLLocationAccuracy kCLLocationAccuracyBest;
extern const CLLocationAccuracy kCLLocationAccuracyNearestTenMeters;
extern const CLLocationAccuracy kCLLocationAccuracyHundredMeters;
extern const CLLocationAccuracy kCLLocationAccuracyKilometer;
extern const CLLocationAccuracy kCLLocationAccuracyThreeKilometers;
extern const CLLocationDistance kCLDistanceFilterNone;
extern NSString *const kCLErrorDomain;

typedef NS_ENUM(NSInteger, CLError) {
    kCLErrorLocationUnknown = 0,
    kCLErrorDenied = 1,
    kCLErrorNetwork = 2,
};

typedef NS_ENUM(int, CLAuthorizationStatus) {
    kCLAuthorizationStatusNotDetermined = 0,
    kCLAuthorizationStatusRestricted = 1,
    kCLAuthorizationStatusDenied = 2,
    kCLAuthorizationStatusAuthorizedAlways = 3,
    kCLAuthorizationStatusAuthorizedWhenInUse = 4,
};

@class CLLocationManager;

@interface CLLocation : NSObject
@property (readonly) CLLocationCoordinate2D coordinate;
@property (readonly) CLLocationDistance altitude;
@property (readonly) CLLocationAccuracy horizontalAccuracy;
@property (readonly) CLLocationAccuracy verticalAccuracy;
@property (readonly) CLLocationDirection course;
@property (readonly) CLLocationSpeed speed;
@property (readonly, copy) NSDate *timestamp;
@end

@protocol CLLocationManagerDelegate <NSObject>
@optional
- (void)locationManager:(CLLocationManager *)manager didUpdateLocations:(NSArray<CLLocation *> *)locations;
- (void)locationManager:(CLLocationManager *)manager didFailWithError:(NSError *)error;
- (void)locationManager:(CLLocationManager *)manager didChangeAuthorizationStatus:(CLAuthorizationStatus)status;
- (void)locationManagerDidChangeAuthorization:(CLLocationManager *)manager;
@end

@interface CLLocationManager : NSObject {
    id _delegate;
    CLLocationAccuracy _accuracy;
    CLLocationDistance _distanceFilter;
}
+ (BOOL)locationServicesEnabled;
+ (CLAuthorizationStatus)authorizationStatus;
+ (BOOL)significantLocationChangeMonitoringAvailable;
+ (BOOL)headingAvailable;

@property (assign) id<CLLocationManagerDelegate> delegate;
@property (readonly) CLAuthorizationStatus authorizationStatus;
@property (assign) CLLocationAccuracy desiredAccuracy;
@property (assign) CLLocationDistance distanceFilter;
@property (readonly, copy) CLLocation *location;

- (void)requestWhenInUseAuthorization;
- (void)requestAlwaysAuthorization;
- (void)startUpdatingLocation;
- (void)requestLocation;
- (void)stopUpdatingLocation;
- (void)startUpdatingHeading;
- (void)stopUpdatingHeading;
- (void)startMonitoringSignificantLocationChanges;
- (void)stopMonitoringSignificantLocationChanges;
@end
