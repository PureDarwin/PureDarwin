// EventKit.h - calendar events and reminders, over a system that keeps none and grants no access to them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/Foundation.h>
#import <CoreGraphics/CGColor.h>

@class EKEventStore, EKCalendar, EKSource, EKAlarm, EKRecurrenceRule, EKParticipant, EKReminder, CLLocation, NSColor;

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(NSInteger, EKAuthorizationStatus) {
    EKAuthorizationStatusNotDetermined = 0,
    EKAuthorizationStatusRestricted,
    EKAuthorizationStatusDenied,
    EKAuthorizationStatusFullAccess,
    EKAuthorizationStatusWriteOnly,
    EKAuthorizationStatusAuthorized = EKAuthorizationStatusFullAccess,
};
typedef NS_ENUM(NSUInteger, EKEntityType) { EKEntityTypeEvent, EKEntityTypeReminder };
typedef NS_ENUM(NSInteger, EKSpan) { EKSpanThisEvent, EKSpanFutureEvents };
typedef NS_ENUM(NSInteger, EKRecurrenceFrequency) {
    EKRecurrenceFrequencyDaily,
    EKRecurrenceFrequencyWeekly,
    EKRecurrenceFrequencyMonthly,
    EKRecurrenceFrequencyYearly,
};
typedef NS_ENUM(NSInteger, EKErrorCode) {
    EKErrorEventNotMutable,
    EKErrorNoCalendar,
    EKErrorNoStartDate,
    EKErrorNoEndDate,
    EKErrorDatesInverted,
    EKErrorInternalFailure,
    EKErrorEventStoreNotAuthorized = 29,
};

extern NSString *const EKErrorDomain;
extern NSString *const EKEventStoreChangedNotification;

typedef void (^EKEventStoreRequestAccessCompletionHandler)(BOOL granted, NSError *_Nullable error);
typedef void (^EKEventSearchCallback)(id event, BOOL *stop);

@interface EKObject : NSObject
@property(readonly) BOOL hasChanges;
@property(readonly, getter=isNew) BOOL new;
- (void)reset;
- (void)rollback;
- (BOOL)refresh;
@end

@interface EKStructuredLocation : EKObject <NSCopying>
+ (instancetype)locationWithTitle:(NSString *)title;
@property(nullable, copy) NSString *title;
@property(nullable, strong) CLLocation *geoLocation;
@property double radius;
@end

@interface EKAlarm : EKObject <NSCopying>
+ (EKAlarm *)alarmWithAbsoluteDate:(NSDate *)date;
+ (EKAlarm *)alarmWithRelativeOffset:(NSTimeInterval)offset;
@property NSTimeInterval relativeOffset;
@property(nullable, copy) NSDate *absoluteDate;
@property(nullable, copy) EKStructuredLocation *structuredLocation;
@property NSInteger proximity;
@property(nullable, copy) NSString *emailAddress;
@property(nullable, copy) NSString *soundName;
@end

@interface EKRecurrenceEnd : NSObject <NSCopying>
+ (instancetype)recurrenceEndWithEndDate:(NSDate *)endDate;
+ (instancetype)recurrenceEndWithOccurrenceCount:(NSUInteger)occurrenceCount;
@property(nullable, readonly) NSDate *endDate;
@property(readonly) NSUInteger occurrenceCount;
@end

@interface EKRecurrenceDayOfWeek : NSObject <NSCopying>
+ (instancetype)dayOfWeek:(NSInteger)dayOfTheWeek;
+ (instancetype)dayOfWeek:(NSInteger)dayOfTheWeek weekNumber:(NSInteger)weekNumber;
- (instancetype)initWithDayOfTheWeek:(NSInteger)dayOfTheWeek weekNumber:(NSInteger)weekNumber;
@property(readonly) NSInteger dayOfTheWeek;
@property(readonly) NSInteger weekNumber;
@end

@interface EKRecurrenceRule : EKObject <NSCopying>
- (nullable instancetype)initRecurrenceWithFrequency:(EKRecurrenceFrequency)type interval:(NSInteger)interval end:(nullable EKRecurrenceEnd *)end;
- (nullable instancetype)initRecurrenceWithFrequency:(EKRecurrenceFrequency)type interval:(NSInteger)interval
                                       daysOfTheWeek:(nullable NSArray *)days daysOfTheMonth:(nullable NSArray *)monthDays
                                     monthsOfTheYear:(nullable NSArray *)months weeksOfTheYear:(nullable NSArray *)weeksOfTheYear
                                       daysOfTheYear:(nullable NSArray *)daysOfTheYear setPositions:(nullable NSArray *)setPositions
                                                 end:(nullable EKRecurrenceEnd *)end;
@property(readonly) EKRecurrenceFrequency frequency;
@property(readonly) NSInteger interval;
@property(nullable, copy) EKRecurrenceEnd *recurrenceEnd;
@property(nullable, readonly) NSArray *daysOfTheWeek;
@property(nullable, readonly) NSArray *daysOfTheMonth;
@property(nullable, readonly) NSArray *monthsOfTheYear;
@property(nullable, readonly) NSArray *weeksOfTheYear;
@property(nullable, readonly) NSArray *daysOfTheYear;
@property(nullable, readonly) NSArray *setPositions;
@end

// attendees come from a calendar server, so none is ever made here
@interface EKParticipant : EKObject <NSCopying>
@property(readonly) NSURL *URL;
@property(nullable, readonly) NSString *name;
@property(readonly) NSInteger participantStatus;
@property(readonly) NSInteger participantRole;
@property(readonly) NSInteger participantType;
@property(readonly, getter=isCurrentUser) BOOL currentUser;
@end

// accounts that hold calendars, there are none
@interface EKSource : EKObject
@property(readonly) NSString *sourceIdentifier;
@property(readonly) NSInteger sourceType;
@property(readonly) NSString *title;
- (NSSet *)calendarsForEntityType:(EKEntityType)entityType;
@end

@interface EKCalendar : EKObject
+ (EKCalendar *)calendarForEntityType:(EKEntityType)entityType eventStore:(EKEventStore *)eventStore;
@property(nullable, strong) EKSource *source;
@property(readonly) NSString *calendarIdentifier;
@property(copy) NSString *title;
@property(readonly) NSInteger type;
@property(readonly) BOOL allowsContentModifications;
@property(readonly, getter=isSubscribed) BOOL subscribed;
@property(readonly, getter=isImmutable) BOOL immutable;
@property(nullable) CGColorRef CGColor;
@property(nullable, copy) NSColor *color;
@property(readonly) NSUInteger supportedEventAvailabilities;
@property(readonly) NSUInteger allowedEntityTypes;
@end

@interface EKCalendarItem : EKObject
@property(readonly) NSString *calendarItemIdentifier;
@property(nullable, readonly) NSString *calendarItemExternalIdentifier;
@property(nullable, strong) EKCalendar *calendar;
@property(null_unspecified, copy) NSString *title;
@property(nullable, copy) NSString *location;
@property(nullable, copy) NSString *notes;
@property(nullable, copy) NSURL *URL;
@property(nullable, readonly) NSDate *lastModifiedDate;
@property(nullable, readonly, strong) NSDate *creationDate;
@property(nullable, copy) NSTimeZone *timeZone;
@property(readonly) BOOL hasAlarms;
@property(readonly) BOOL hasRecurrenceRules;
@property(readonly) BOOL hasAttendees;
@property(readonly) BOOL hasNotes;
@property(nullable, readonly) NSArray *attendees;
@property(nullable, copy) NSArray *alarms;
@property(nullable, copy) NSArray *recurrenceRules;
- (void)addAlarm:(EKAlarm *)alarm;
- (void)removeAlarm:(EKAlarm *)alarm;
- (void)addRecurrenceRule:(EKRecurrenceRule *)rule;
- (void)removeRecurrenceRule:(EKRecurrenceRule *)rule;
@end

@interface EKEvent : EKCalendarItem
+ (EKEvent *)eventWithEventStore:(EKEventStore *)eventStore;
@property(null_unspecified, readonly) NSString *eventIdentifier;
@property(getter=isAllDay) BOOL allDay;
@property(null_unspecified, copy) NSDate *startDate;
@property(null_unspecified, copy) NSDate *endDate;
@property(nullable, copy) EKStructuredLocation *structuredLocation;
@property(nullable, readonly) EKParticipant *organizer;
@property NSInteger availability;
@property(readonly) NSInteger status;
@property(readonly) BOOL isDetached;
@property(null_unspecified, readonly) NSDate *occurrenceDate;
@property(nullable, readonly) NSString *birthdayContactIdentifier;
- (NSComparisonResult)compareStartDateWithEvent:(EKEvent *)other;
@end

@interface EKReminder : EKCalendarItem
+ (EKReminder *)reminderWithEventStore:(EKEventStore *)eventStore;
@property(nullable, copy) NSDateComponents *startDateComponents;
@property(nullable, copy) NSDateComponents *dueDateComponents;
@property(getter=isCompleted) BOOL completed;
@property(nullable, copy) NSDate *completionDate;
@property NSUInteger priority;
@end

@interface EKEventStore : NSObject
+ (EKAuthorizationStatus)authorizationStatusForEntityType:(EKEntityType)entityType;
- (instancetype)initWithAccessToEntityTypes:(NSUInteger)entityTypes;
- (instancetype)initWithSources:(NSArray *)sources;

- (void)requestFullAccessToEventsWithCompletion:(EKEventStoreRequestAccessCompletionHandler)completion;
- (void)requestWriteOnlyAccessToEventsWithCompletion:(EKEventStoreRequestAccessCompletionHandler)completion;
- (void)requestFullAccessToRemindersWithCompletion:(EKEventStoreRequestAccessCompletionHandler)completion;
- (void)requestAccessToEntityType:(EKEntityType)entityType completion:(EKEventStoreRequestAccessCompletionHandler)completion;

@property(readonly) NSString *eventStoreIdentifier;
@property(readonly) NSArray *sources;
@property(readonly) NSArray *delegateSources;
- (nullable EKSource *)sourceWithIdentifier:(NSString *)identifier;
@property(readonly) NSArray *calendars;
- (NSArray *)calendarsForEntityType:(EKEntityType)entityType;
@property(nullable, readonly) EKCalendar *defaultCalendarForNewEvents;
- (nullable EKCalendar *)defaultCalendarForNewReminders;
- (nullable EKCalendar *)calendarWithIdentifier:(NSString *)identifier;
- (BOOL)saveCalendar:(EKCalendar *)calendar commit:(BOOL)commit error:(NSError **)error;
- (BOOL)removeCalendar:(EKCalendar *)calendar commit:(BOOL)commit error:(NSError **)error;
- (nullable EKCalendarItem *)calendarItemWithIdentifier:(NSString *)identifier;
- (NSArray *)calendarItemsWithExternalIdentifier:(NSString *)externalIdentifier;

- (BOOL)saveEvent:(EKEvent *)event span:(EKSpan)span error:(NSError **)error;
- (BOOL)saveEvent:(EKEvent *)event span:(EKSpan)span commit:(BOOL)commit error:(NSError **)error;
- (BOOL)removeEvent:(EKEvent *)event span:(EKSpan)span error:(NSError **)error;
- (BOOL)removeEvent:(EKEvent *)event span:(EKSpan)span commit:(BOOL)commit error:(NSError **)error;
- (nullable EKEvent *)eventWithIdentifier:(NSString *)identifier;
- (NSArray *)eventsMatchingPredicate:(NSPredicate *)predicate;
- (void)enumerateEventsMatchingPredicate:(NSPredicate *)predicate usingBlock:(EKEventSearchCallback)block;
- (NSPredicate *)predicateForEventsWithStartDate:(NSDate *)startDate endDate:(NSDate *)endDate calendars:(nullable NSArray *)calendars;

- (BOOL)saveReminder:(EKReminder *)reminder commit:(BOOL)commit error:(NSError **)error;
- (BOOL)removeReminder:(EKReminder *)reminder commit:(BOOL)commit error:(NSError **)error;
- (id)fetchRemindersMatchingPredicate:(NSPredicate *)predicate completion:(void (^)(NSArray *_Nullable reminders))completion;
- (void)cancelFetchRequest:(id)fetchIdentifier;
- (NSPredicate *)predicateForRemindersInCalendars:(nullable NSArray *)calendars;
- (NSPredicate *)predicateForIncompleteRemindersWithDueDateStarting:(nullable NSDate *)startDate ending:(nullable NSDate *)endDate
                                                          calendars:(nullable NSArray *)calendars;
- (NSPredicate *)predicateForCompletedRemindersWithCompletionDateStarting:(nullable NSDate *)startDate ending:(nullable NSDate *)endDate
                                                                calendars:(nullable NSArray *)calendars;

- (BOOL)commit:(NSError **)error;
- (void)reset;
- (void)refreshSourcesIfNecessary;
@end

NS_ASSUME_NONNULL_END
