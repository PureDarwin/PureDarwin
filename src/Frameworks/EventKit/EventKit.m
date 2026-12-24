// EventKit.m - calendar events and reminders, over a system that keeps none and grants no access to them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// events and rules are real objects an app can fill in, the store answers as it does for an app that may not use it
#import "EventKit.h"

NSString *const EKErrorDomain = @"EKErrorDomain";
NSString *const EKEventStoreChangedNotification = @"EKEventStoreChangedNotification";

static NSError *PDNotAuthorized(void)
{
    return [NSError errorWithDomain:EKErrorDomain code:EKErrorEventStoreNotAuthorized
                           userInfo:@{ NSLocalizedDescriptionKey : @"Access to calendars and reminders is not available." }];
}

static BOOL PDRefuse(NSError **error)
{
    if (error != NULL)
        *error = PDNotAuthorized();
    return NO;
}

@implementation EKObject

// nothing can be saved, so every object stays new
- (BOOL)hasChanges { return YES; }
- (BOOL)isNew { return YES; }
- (void)reset { }
- (void)rollback { }
- (BOOL)refresh { return NO; }

@end

@implementation EKStructuredLocation

+ (instancetype)locationWithTitle:(NSString *)title
{
    EKStructuredLocation *location = [[[self alloc] init] autorelease];

    [location setTitle:title];
    return location;
}

- (id)copyWithZone:(NSZone *)zone
{
    EKStructuredLocation *copy = [[[self class] alloc] init];

    [copy setTitle:[self title]];
    [copy setGeoLocation:[self geoLocation]];
    [copy setRadius:[self radius]];
    return copy;
}

- (void)dealloc
{
    [_title release];
    [_geoLocation release];
    [super dealloc];
}

@end

@implementation EKAlarm

+ (EKAlarm *)alarmWithAbsoluteDate:(NSDate *)date
{
    EKAlarm *alarm = [[[self alloc] init] autorelease];

    [alarm setAbsoluteDate:date];
    return alarm;
}

+ (EKAlarm *)alarmWithRelativeOffset:(NSTimeInterval)offset
{
    EKAlarm *alarm = [[[self alloc] init] autorelease];

    [alarm setRelativeOffset:offset];
    return alarm;
}

- (void)setRelativeOffset:(NSTimeInterval)offset
{
    _relativeOffset = offset;
    [_absoluteDate release];
    _absoluteDate = nil;
}

- (void)setAbsoluteDate:(NSDate *)date
{
    NSDate *old = _absoluteDate;

    _absoluteDate = [date copy];
    [old release];
    if (date != nil)
        _relativeOffset = 0;
}

- (id)copyWithZone:(NSZone *)zone
{
    EKAlarm *copy = [[[self class] alloc] init];

    [copy setRelativeOffset:_relativeOffset];
    [copy setAbsoluteDate:_absoluteDate];
    [copy setStructuredLocation:_structuredLocation];
    [copy setProximity:_proximity];
    [copy setEmailAddress:_emailAddress];
    [copy setSoundName:_soundName];
    return copy;
}

- (void)dealloc
{
    [_absoluteDate release];
    [_structuredLocation release];
    [_emailAddress release];
    [_soundName release];
    [super dealloc];
}

@end

@implementation EKRecurrenceEnd

+ (instancetype)recurrenceEndWithEndDate:(NSDate *)endDate
{
    EKRecurrenceEnd *end = [[[self alloc] init] autorelease];

    if (endDate == nil)
        [NSException raise:NSInvalidArgumentException format:@"a recurrence end needs a date"];
    end->_endDate = [endDate copy];
    return end;
}

+ (instancetype)recurrenceEndWithOccurrenceCount:(NSUInteger)count
{
    EKRecurrenceEnd *end = [[[self alloc] init] autorelease];

    if (count == 0)
        [NSException raise:NSInvalidArgumentException format:@"an occurrence count cannot be zero"];
    end->_occurrenceCount = count;
    return end;
}

- (id)copyWithZone:(NSZone *)zone { return [self retain]; }

- (void)dealloc
{
    [_endDate release];
    [super dealloc];
}

@end

@implementation EKRecurrenceDayOfWeek

+ (instancetype)dayOfWeek:(NSInteger)day
{
    return [self dayOfWeek:day weekNumber:0];
}

+ (instancetype)dayOfWeek:(NSInteger)day weekNumber:(NSInteger)week
{
    return [[[self alloc] initWithDayOfTheWeek:day weekNumber:week] autorelease];
}

- (instancetype)initWithDayOfTheWeek:(NSInteger)day weekNumber:(NSInteger)week
{
    if ((self = [super init]) != nil) {
        _dayOfTheWeek = day;
        _weekNumber = week;
    }
    return self;
}

- (id)copyWithZone:(NSZone *)zone { return [self retain]; }

- (BOOL)isEqual:(id)other
{
    return [other isKindOfClass:[EKRecurrenceDayOfWeek class]] && [other dayOfTheWeek] == _dayOfTheWeek && [other weekNumber] == _weekNumber;
}

- (NSUInteger)hash { return (NSUInteger)(_dayOfTheWeek * 100 + _weekNumber); }

@end

@implementation EKRecurrenceRule

- (instancetype)initRecurrenceWithFrequency:(EKRecurrenceFrequency)type interval:(NSInteger)interval end:(EKRecurrenceEnd *)end
{
    return [self initRecurrenceWithFrequency:type interval:interval daysOfTheWeek:nil daysOfTheMonth:nil monthsOfTheYear:nil weeksOfTheYear:nil
                               daysOfTheYear:nil setPositions:nil end:end];
}

- (instancetype)initRecurrenceWithFrequency:(EKRecurrenceFrequency)type interval:(NSInteger)interval daysOfTheWeek:(NSArray *)days
                             daysOfTheMonth:(NSArray *)monthDays monthsOfTheYear:(NSArray *)months weeksOfTheYear:(NSArray *)weeks
                              daysOfTheYear:(NSArray *)yearDays setPositions:(NSArray *)positions end:(EKRecurrenceEnd *)end
{
    if (interval <= 0) {
        [self release];
        [NSException raise:NSInvalidArgumentException format:@"a recurrence interval is greater than zero"];
    }
    if ((self = [super init]) == nil)
        return nil;
    _frequency = type;
    _interval = interval;
    // each list counts only for the frequencies it is documented for
    _daysOfTheWeek = type == EKRecurrenceFrequencyDaily ? nil : [days copy];
    _daysOfTheMonth = type == EKRecurrenceFrequencyMonthly ? [monthDays copy] : nil;
    if (type == EKRecurrenceFrequencyYearly) {
        _monthsOfTheYear = [months copy];
        _weeksOfTheYear = [weeks copy];
        _daysOfTheYear = [yearDays copy];
    }
    _setPositions = [positions copy];
    _recurrenceEnd = [end copy];
    return self;
}

- (id)copyWithZone:(NSZone *)zone
{
    return [[[self class] alloc] initRecurrenceWithFrequency:_frequency interval:_interval daysOfTheWeek:_daysOfTheWeek daysOfTheMonth:_daysOfTheMonth
                                             monthsOfTheYear:_monthsOfTheYear weeksOfTheYear:_weeksOfTheYear daysOfTheYear:_daysOfTheYear
                                                setPositions:_setPositions end:_recurrenceEnd];
}

- (void)dealloc
{
    [_recurrenceEnd release];
    [_daysOfTheWeek release];
    [_daysOfTheMonth release];
    [_monthsOfTheYear release];
    [_weeksOfTheYear release];
    [_daysOfTheYear release];
    [_setPositions release];
    [super dealloc];
}

@end

@implementation EKParticipant
- (id)copyWithZone:(NSZone *)zone { return [self retain]; }
@end

@implementation EKSource
- (NSSet *)calendarsForEntityType:(EKEntityType)entityType { return [NSSet set]; }
@end

@implementation EKCalendar

+ (EKCalendar *)calendarForEntityType:(EKEntityType)entityType eventStore:(EKEventStore *)eventStore
{
    EKCalendar *calendar = [[[self alloc] init] autorelease];

    calendar->_allowedEntityTypes = 1UL << entityType;
    return calendar;
}

- (instancetype)init
{
    if ((self = [super init]) != nil) {
        _calendarIdentifier = [[[NSUUID UUID] UUIDString] copy];
        _title = [@"" copy];
        _allowsContentModifications = YES;
    }
    return self;
}

- (void)setCGColor:(CGColorRef)color
{
    CGColorRetain(color);
    CGColorRelease(_CGColor);
    _CGColor = color;
}

- (void)dealloc
{
    CGColorRelease(_CGColor);
    [_color release];
    [_source release];
    [_calendarIdentifier release];
    [_title release];
    [super dealloc];
}

@end

@implementation EKCalendarItem

- (instancetype)init
{
    if ((self = [super init]) != nil)
        _calendarItemIdentifier = [[[NSUUID UUID] UUIDString] copy];
    return self;
}

- (BOOL)hasAlarms { return [_alarms count] > 0; }
- (BOOL)hasRecurrenceRules { return [_recurrenceRules count] > 0; }
- (BOOL)hasAttendees { return NO; }
- (BOOL)hasNotes { return [_notes length] > 0; }

static NSArray *PDWithout(NSArray *list, id object)
{
    NSMutableArray *rest = [NSMutableArray arrayWithArray:list ?: @[]];

    [rest removeObject:object];
    return [rest count] ? rest : nil;
}

- (void)addAlarm:(EKAlarm *)alarm
{
    if (alarm != nil)
        [self setAlarms:[_alarms ?: @[] arrayByAddingObject:alarm]];
}

- (void)removeAlarm:(EKAlarm *)alarm { [self setAlarms:PDWithout(_alarms, alarm)]; }

- (void)addRecurrenceRule:(EKRecurrenceRule *)rule
{
    if (rule != nil)
        [self setRecurrenceRules:[_recurrenceRules ?: @[] arrayByAddingObject:rule]];
}

- (void)removeRecurrenceRule:(EKRecurrenceRule *)rule { [self setRecurrenceRules:PDWithout(_recurrenceRules, rule)]; }

- (void)dealloc
{
    [_calendarItemIdentifier release];
    [_calendar release];
    [_title release];
    [_location release];
    [_notes release];
    [_URL release];
    [_timeZone release];
    [_alarms release];
    [_recurrenceRules release];
    [super dealloc];
}

@end

@implementation EKEvent

+ (EKEvent *)eventWithEventStore:(EKEventStore *)eventStore
{
    return [[[self alloc] init] autorelease];
}

- (NSDate *)occurrenceDate { return _startDate; }

- (NSComparisonResult)compareStartDateWithEvent:(EKEvent *)other
{
    return [_startDate compare:[other startDate]];
}

- (void)dealloc
{
    [_startDate release];
    [_endDate release];
    [_structuredLocation release];
    [super dealloc];
}

@end

@implementation EKReminder

+ (EKReminder *)reminderWithEventStore:(EKEventStore *)eventStore
{
    return [[[self alloc] init] autorelease];
}

// completing sets the date to now, and a completion date completes
- (void)setCompleted:(BOOL)completed
{
    [self setCompletionDate:completed ? [NSDate date] : nil];
}

- (void)setCompletionDate:(NSDate *)date
{
    NSDate *old = _completionDate;

    _completionDate = [date copy];
    _completed = date != nil;
    [old release];
}

- (void)dealloc
{
    [_startDateComponents release];
    [_dueDateComponents release];
    [_completionDate release];
    [super dealloc];
}

@end

@implementation EKEventStore

// the user has no calendars to grant and cannot change that
+ (EKAuthorizationStatus)authorizationStatusForEntityType:(EKEntityType)entityType
{
    return EKAuthorizationStatusRestricted;
}

- (instancetype)initWithAccessToEntityTypes:(NSUInteger)entityTypes { return [self init]; }
- (instancetype)initWithSources:(NSArray *)sources { return [self init]; }

- (void)_refuse:(EKEventStoreRequestAccessCompletionHandler)completion
{
    if (completion == nil)
        return;
    completion = [[completion copy] autorelease];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        @autoreleasepool {
            completion(NO, PDNotAuthorized());
        }
    });
}

- (void)requestFullAccessToEventsWithCompletion:(EKEventStoreRequestAccessCompletionHandler)completion { [self _refuse:completion]; }
- (void)requestWriteOnlyAccessToEventsWithCompletion:(EKEventStoreRequestAccessCompletionHandler)completion { [self _refuse:completion]; }
- (void)requestFullAccessToRemindersWithCompletion:(EKEventStoreRequestAccessCompletionHandler)completion { [self _refuse:completion]; }
- (void)requestAccessToEntityType:(EKEntityType)entityType completion:(EKEventStoreRequestAccessCompletionHandler)completion { [self _refuse:completion]; }

- (NSString *)eventStoreIdentifier { return @"org.puredarwin.no-event-store"; }
- (NSArray *)sources { return @[]; }
- (NSArray *)delegateSources { return @[]; }
- (EKSource *)sourceWithIdentifier:(NSString *)identifier { return nil; }
- (NSArray *)calendars { return @[]; }
- (NSArray *)calendarsForEntityType:(EKEntityType)entityType { return @[]; }
- (EKCalendar *)defaultCalendarForNewEvents { return nil; }
- (EKCalendar *)defaultCalendarForNewReminders { return nil; }
- (EKCalendar *)calendarWithIdentifier:(NSString *)identifier { return nil; }
- (EKCalendarItem *)calendarItemWithIdentifier:(NSString *)identifier { return nil; }
- (NSArray *)calendarItemsWithExternalIdentifier:(NSString *)identifier { return @[]; }
- (EKEvent *)eventWithIdentifier:(NSString *)identifier { return nil; }
- (NSArray *)eventsMatchingPredicate:(NSPredicate *)predicate { return @[]; }
- (void)enumerateEventsMatchingPredicate:(NSPredicate *)predicate usingBlock:(EKEventSearchCallback)block { }

- (BOOL)saveCalendar:(EKCalendar *)calendar commit:(BOOL)commit error:(NSError **)error { return PDRefuse(error); }
- (BOOL)removeCalendar:(EKCalendar *)calendar commit:(BOOL)commit error:(NSError **)error { return PDRefuse(error); }
- (BOOL)saveEvent:(EKEvent *)event span:(EKSpan)span error:(NSError **)error { return PDRefuse(error); }
- (BOOL)saveEvent:(EKEvent *)event span:(EKSpan)span commit:(BOOL)commit error:(NSError **)error { return PDRefuse(error); }
- (BOOL)removeEvent:(EKEvent *)event span:(EKSpan)span error:(NSError **)error { return PDRefuse(error); }
- (BOOL)removeEvent:(EKEvent *)event span:(EKSpan)span commit:(BOOL)commit error:(NSError **)error { return PDRefuse(error); }
- (BOOL)saveReminder:(EKReminder *)reminder commit:(BOOL)commit error:(NSError **)error { return PDRefuse(error); }
- (BOOL)removeReminder:(EKReminder *)reminder commit:(BOOL)commit error:(NSError **)error { return PDRefuse(error); }
- (BOOL)commit:(NSError **)error { return PDRefuse(error); }

// a store without access answers a fetch with nil
- (id)fetchRemindersMatchingPredicate:(NSPredicate *)predicate completion:(void (^)(NSArray *reminders))completion
{
    completion = [[completion copy] autorelease];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        completion(nil);
    });
    return [[[NSObject alloc] init] autorelease];
}
- (void)cancelFetchRequest:(id)fetchIdentifier { }

// they match nothing, as there is nothing to match
- (NSPredicate *)predicateForEventsWithStartDate:(NSDate *)start endDate:(NSDate *)end calendars:(NSArray *)calendars
{
    return [NSPredicate predicateWithValue:NO];
}
- (NSPredicate *)predicateForRemindersInCalendars:(NSArray *)calendars { return [NSPredicate predicateWithValue:NO]; }
- (NSPredicate *)predicateForIncompleteRemindersWithDueDateStarting:(NSDate *)start ending:(NSDate *)end calendars:(NSArray *)calendars
{
    return [NSPredicate predicateWithValue:NO];
}
- (NSPredicate *)predicateForCompletedRemindersWithCompletionDateStarting:(NSDate *)start ending:(NSDate *)end calendars:(NSArray *)calendars
{
    return [NSPredicate predicateWithValue:NO];
}

- (void)reset { }
- (void)refreshSourcesIfNecessary { }

@end
