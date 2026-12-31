// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot test: a Foundation command-line tool. Prints the same lines natively and translated.
#import <Foundation/Foundation.h>
#include <unistd.h>

@interface Counter : NSObject
@property(atomic) NSInteger value;
@end
@implementation Counter
@end

int main(int argc, char** argv) {
  @autoreleasepool {
    NSString* s = [NSString stringWithFormat:@"%@ has %lu arguments, pi is %.3f", @"foundation", (unsigned long)(argc - 1), 3.14159];
    printf("%s\n", s.UTF8String);
    printf("uppercase: %s\n", s.uppercaseString.UTF8String);

    NSArray* words = [@"the quick brown fox jumps over the lazy dog" componentsSeparatedByString:@" "];
    NSArray* sorted = [words sortedArrayUsingSelector:@selector(compare:)];
    printf("sorted: %s\n", [sorted componentsJoinedByString:@","].UTF8String);
    NSCountedSet* counted = [NSCountedSet setWithArray:words];
    printf("'the' appears %lu times\n", (unsigned long)[counted countForObject:@"the"]);

    NSDictionary* dict = @{@"name" : @"PDPolyglot", @"threads" : @4, @"list" : @[ @1, @2, @3 ]};
    NSError* error = nil;
    NSData* json = [NSJSONSerialization dataWithJSONObject:dict options:NSJSONWritingSortedKeys error:&error];
    NSString* jsonText = [[NSString alloc] initWithData:json encoding:NSUTF8StringEncoding];
    printf("json: %s\n", jsonText.UTF8String);
    NSDictionary* back = [NSJSONSerialization JSONObjectWithData:json options:0 error:&error];
    printf("json round trip %s\n", [back isEqual:dict] ? "equal" : "different");

    NSData* plist = [NSPropertyListSerialization dataWithPropertyList:dict format:NSPropertyListXMLFormat_v1_0 options:0 error:&error];
    id plistBack = [NSPropertyListSerialization propertyListWithData:plist options:0 format:NULL error:&error];
    printf("plist round trip %s, %lu bytes\n", [plistBack isEqual:dict] ? "equal" : "different", (unsigned long)plist.length);

    NSDate* epoch = [NSDate dateWithTimeIntervalSince1970:1000000000];
    NSDateFormatter* fmt = [[NSDateFormatter alloc] init];
    fmt.timeZone = [NSTimeZone timeZoneWithName:@"UTC"];
    fmt.locale = [NSLocale localeWithLocaleIdentifier:@"en_US_POSIX"];
    fmt.dateFormat = @"yyyy-MM-dd HH:mm:ss";
    printf("date: %s\n", [fmt stringFromDate:epoch].UTF8String);

    // work on threads Foundation runs on its own
    Counter* counter = [Counter new];
    NSOperationQueue* queue = [NSOperationQueue new];
    queue.maxConcurrentOperationCount = 4;
    for (int i = 0; i < 100; i++) {
      [queue addOperationWithBlock:^{
        @synchronized(counter) {
          counter.value = counter.value + 1;
        }
      }];
    }
    [queue waitUntilAllOperationsAreFinished];
    printf("operation queue ran %ld operations\n", (long)counter.value);

    __block BOOL threadRan = NO;
    NSThread* thread = [[NSThread alloc] initWithBlock:^{
      threadRan = [NSThread currentThread] != [NSThread mainThread];
    }];
    [thread start];
    while (![thread isFinished]) {
      usleep(10000);
    }
    printf("NSThread ran off the main thread: %s\n", threadRan ? "yes" : "no");

    // a run loop timer on the main thread
    __block int fired = 0;
    [NSTimer scheduledTimerWithTimeInterval:0.05
                                    repeats:YES
                                      block:^(NSTimer* t) {
                                        if (++fired == 3) {
                                          [t invalidate];
                                        }
                                      }];
    NSDate* until = [NSDate dateWithTimeIntervalSinceNow:2];
    while (fired < 3 && [until timeIntervalSinceNow] > 0) {
      [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];
    }
    printf("run loop timer fired %d times\n", fired);
  }
  return 0;
}
