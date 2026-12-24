// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// fnddoc_test.m - Foundation methods as Apple documents them. A missing method raises, so its check fails
#import <Foundation/Foundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <objc/runtime.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/xattr.h>
static int failed, passed, index_, only = -1;
#define T(name, ...)                                                                                                   \
    do {                                                                                                               \
        if (only >= 0 && index_++ != only)                                                                             \
            break;                                                                                                     \
        if (only >= 0) {                                                                                               \
            printf("RUN %s\n", name);                                                                                  \
            fflush(stdout);                                                                                            \
        }                                                                                                              \
        @autoreleasepool {                                                                                             \
            BOOL ok = NO;                                                                                              \
            const char *why = "";                                                                                      \
            @try {                                                                                                     \
                ok = ({ __VA_ARGS__; });                                                                               \
            } @catch (id e) {                                                                                          \
                why = strdup([[e description] UTF8String]);                                                            \
            }                                                                                                          \
            printf("%s %s %s\n", ok ? "PASS" : "FAIL", name, why);                                                     \
            fflush(stdout);                                                                                            \
            ok ? passed++ : failed++;                                                                                  \
        }                                                                                                              \
    } while (0)
#define EQ(a, b)                                                                                                       \
    ({                                                                                                                 \
        id _a = (a);                                                                                                   \
        BOOL _r = [_a isEqual:(b)];                                                                                    \
        if (!_r)                                                                                                       \
            printf("  got <%s>\n", [[_a description] UTF8String]);                                                     \
        _r;                                                                                                            \
    })
static NSString *cp(unsigned c) {
    return [[[NSString alloc] initWithBytes:&c length:4 encoding:NSUTF32LittleEndianStringEncoding] autorelease];
}
static void spin(double s) {
    NSDate *d = [NSDate dateWithTimeIntervalSinceNow:s];
    while ([d timeIntervalSinceNow] > 0)
        [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.02]];
}

@interface Obj : NSObject {
  @public
    NSThread *seen;
    int calls;
    NSNotification *note;
    volatile BOOL quit;
    NSThread *me;
}
@end
@implementation Obj
- (void)hit:(id)x {
    seen = [NSThread currentThread];
    calls++;
}
- (void)slowHit:(id)x {
    usleep(100000);
    calls++;
}
- (void)note:(NSNotification *)n {
    note = [n retain];
    calls++;
    seen = [NSThread currentThread];
}
- (void)loop:(id)x {
    me = [NSThread currentThread];
    [[NSRunLoop currentRunLoop] addPort:[NSPort port] forMode:NSDefaultRunLoopMode];
    while (!quit)
        @autoreleasepool {
            [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode
                                     beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
        }
}
- (void)quick:(id)x {
    calls++;
}
- (void)exits:(id)x {
    calls = 1;
    [NSThread exit];
    calls = 2;
}
@end

static void threads(void) {
    T("sleepForTimeInterval", NSDate *a = [NSDate date]; [NSThread sleepForTimeInterval:0.2];
      double e = -[a timeIntervalSinceNow]; e >= 0.19 && e < 2);
    T("sleepUntilDate", NSDate *a = [NSDate date]; [NSThread sleepUntilDate:[a dateByAddingTimeInterval:0.2]];
      -[a timeIntervalSinceNow] >= 0.19);
    Obj *o = [Obj new];
    NSThread *t = [[NSThread alloc] initWithTarget:o selector:@selector(loop:) object:nil];
    [o performSelector:@selector(hit:) onThread:t withObject:nil waitUntilDone:NO]; // before the start
    [t start];
    usleep(300000);
    T("performSelector before start runs", o->calls == 1 && o->seen == t);
    T("currentThread is the started object", o->me == t);
    T("performSelector:onThread: waits", o->calls = 0;
      [o performSelector:@selector(slowHit:) onThread:t withObject:nil waitUntilDone:YES]; o->calls == 1);
    T("performSelector:onThread: on that thread", [o performSelector:@selector(hit:)
                                                            onThread:t
                                                          withObject:nil
                                                       waitUntilDone:YES];
      o->seen == t);
    __block int exits = 0;
    id tok = [[NSNotificationCenter defaultCenter] addObserverForName:NSThreadWillExitNotification
                                                               object:t
                                                                queue:nil
                                                           usingBlock:^(NSNotification *n) {
                                                             exits++;
                                                           }];
    o->quit = YES;
    usleep(400000);
    T("NSThreadWillExitNotification", exits == 1 && [t isFinished]);
    T(
        "perform on a finished thread raises", BOOL r = NO; @try {
            [o performSelector:@selector(hit:) onThread:t withObject:nil waitUntilDone:YES];
        } @catch (NSException *e) { r = [[e name] isEqual:NSDestinationInvalidException]; } r);
    [[NSNotificationCenter defaultCenter] removeObserver:tok];
    T("+exit", Obj *p = [Obj new]; NSThread *x = [[NSThread alloc] initWithTarget:p
                                                                         selector:@selector(exits:)
                                                                           object:nil];
          [x start]; usleep(200000); p->calls == 1 && [x isFinished]);
    T("main thread perform honours modes", Obj *p = [Obj new];
      [p performSelectorOnMainThread:@selector(hit:) withObject:nil waitUntilDone:NO modes:@[@"OtherMode"]]; spin(0.1);
      BOOL none = p->calls == 0; CFRunLoopRunInMode(CFSTR("OtherMode"), 0.1, false); none && p->calls == 1);
    T("main thread perform from a thread waits", Obj *p = [Obj new]; __block int seen = -1;
      dispatch_async(dispatch_get_global_queue(0, 0),
                     ^{
                       [p performSelectorOnMainThread:@selector(hit:) withObject:nil waitUntilDone:YES];
                       seen = p->calls;
                     });
      spin(0.3); seen == 1 && p->seen == [NSThread mainThread]);
}

static void handles(void) {
    T(
        "readabilityHandler", NSPipe *p = [NSPipe pipe]; NSMutableData *got = [NSMutableData new]; __block int eof = 0;
            [p fileHandleForReading].readabilityHandler =
                ^(NSFileHandle *h) {
                  NSData *d = [h availableData];
                  if ([d length])
                      [got appendData:d];
                  else {
                      eof = 1;
                      h.readabilityHandler = nil;
                  }
                };
        [[p fileHandleForWriting] writeData:[@"one" dataUsingEncoding:4]]; usleep(150000);
        BOOL first = [got length] == 3; [[p fileHandleForWriting] writeData:[@"two" dataUsingEncoding:4]];
            [[p fileHandleForWriting] closeFile]; usleep(200000);
        first && [got length] == 6 && eof && [p fileHandleForReading].readabilityHandler == nil);
    T(
        "writeabilityHandler", NSPipe *p = [NSPipe pipe]; __block int n = 0;
            [p fileHandleForWriting].writeabilityHandler =
                ^(NSFileHandle *h) {
                  if (!n++)
                      [h writeData:[@"x" dataUsingEncoding:4]];
                  h.writeabilityHandler = nil;
                };
        usleep(200000); n == 1 && [[[p fileHandleForReading] availableData] length] == 1);
    T("availableData returns without the end", NSPipe *p = [NSPipe pipe];
      [[p fileHandleForWriting] writeData:[@"abc" dataUsingEncoding:4]]; alarm(20);
      BOOL r = [[[p fileHandleForReading] availableData] length] == 3; alarm(0); r);
    NSString *f = @"/tmp/fdtest.dat";
    [@"hello world" writeToFile:f atomically:NO encoding:4 error:NULL];
    T("readDataUpToLength:error:", NSFileHandle *h = [NSFileHandle fileHandleForUpdatingAtPath:f];
      unsigned long long off = 0; NSError *e = nil;
      BOOL a = EQ([h readDataUpToLength:5 error:&e], [@"hello" dataUsingEncoding:4]);
      BOOL b = [h getOffset:&off error:&e] && off == 5;
      BOOL c =
          [h seekToOffset:6 error:&e] && EQ([h readDataToEndOfFileAndReturnError:&e], [@"world" dataUsingEncoding:4]);
      BOOL d =
          [h seekToEndReturningOffset:&off error:&e] && off == 11 && [h writeData:[@"!" dataUsingEncoding:4] error:&e];
      BOOL g = [h truncateAtOffset:3 error:&e] && [h synchronizeAndReturnError:&e] && [h closeAndReturnError:&e];
      a && b && c && d && g && EQ([NSString stringWithContentsOfFile:f encoding:4 error:NULL], @"hel"));
    T("a closed handle reports the error", NSFileHandle *h = [NSFileHandle fileHandleForReadingAtPath:f];[h closeFile];
      NSError *e = nil;
      [h readDataUpToLength:1 error:&e] == nil && [e code] == 9 && EQ([e domain], NSPOSIXErrorDomain));
    T("readToEndOfFileInBackgroundAndNotify", Obj *o = [Obj new]; NSPipe *p = [NSPipe pipe];
      [[NSNotificationCenter defaultCenter] addObserver:o
                                               selector:@selector(note:)
                                                   name:NSFileHandleReadToEndOfFileCompletionNotification
                                                 object:[p fileHandleForReading]];
          [[p fileHandleForReading] readToEndOfFileInBackgroundAndNotify];
      [[p fileHandleForWriting] writeData:[@"abc" dataUsingEncoding:4]]; spin(0.1); BOOL early = o->calls == 0;
          [[p fileHandleForWriting] closeFile]; spin(0.2);
      early && o->calls == 1 && [[[o->note userInfo] objectForKey:NSFileHandleNotificationDataItem] length] == 3);
    T("acceptConnectionInBackgroundAndNotify", unlink("/tmp/fdtest.sock"); int s = socket(AF_UNIX, SOCK_STREAM, 0);
      struct sockaddr_un a = {0}; a.sun_family = AF_UNIX; strcpy(a.sun_path, "/tmp/fdtest.sock");
      bind(s, (void *)&a, sizeof a); listen(s, 1); Obj *o = [Obj new];
      NSFileHandle *h = [[NSFileHandle alloc] initWithFileDescriptor:s];
      [[NSNotificationCenter defaultCenter] addObserver:o
                                               selector:@selector(note:)
                                                   name:NSFileHandleConnectionAcceptedNotification
                                                 object:h];
          [h acceptConnectionInBackgroundAndNotify]; int c = socket(AF_UNIX, SOCK_STREAM, 0);
      connect(c, (void *)&a, sizeof a); write(c, "hi", 2); spin(0.3);
      NSFileHandle *n = [[o->note userInfo] objectForKey:NSFileHandleNotificationFileHandleItem];
          [[n readDataOfLength:2] length] == 2);
}

static NSTask *sh(NSString *s) {
    NSTask *t = [[NSTask new] autorelease];
    [t setLaunchPath:@"/bin/sh"];
    [t setArguments:@[@"-c", s]];
    return t;
}
static void tasks(void) {
    T(
        "terminationHandler", __block int st = -1; NSTask *t = sh(@"exit 7"); t.terminationHandler =
                                                                                  ^(NSTask *x) {
                                                                                    st = [x terminationStatus];
                                                                                  };
            [t launch]; for (int i = 0; i < 100 && st < 0; i++) usleep(20000); st == 7);
    T("termination notification on the launching thread", Obj *o = [Obj new]; NSTask *t = sh(@"exit 0");
      [[NSNotificationCenter defaultCenter] addObserver:o
                                               selector:@selector(note:)
                                                   name:NSTaskDidTerminateNotification
                                                 object:t];
          [t launch]; spin(0.6); o->calls == 1 && o->seen == [NSThread mainThread]);
    T("waitUntilExit runs the loop", __block int ticks = 0;
      NSTimer *tm = [NSTimer scheduledTimerWithTimeInterval:0.05
                                                    repeats:YES
                                                      block:^(NSTimer *x) {
                                                        ticks++;
                                                      }];
      Obj *o = [Obj new]; NSTask *t = sh(@"sleep 1");
      [[NSNotificationCenter defaultCenter] addObserver:o
                                               selector:@selector(note:)
                                                   name:NSTaskDidTerminateNotification
                                                 object:t];
          [t launch];[t waitUntilExit];[tm invalidate]; ticks > 3 && ![t isRunning] && o->calls == 1);
    T(
        "terminationStatus raises while running", NSTask *t = sh(@"sleep 5");[t launch]; BOOL r = NO; @try {
            [t terminationStatus];
        } @catch (NSException *e) { r = [[e name] isEqual:NSInvalidArgumentException]; }[t terminate];
            [t waitUntilExit];
        r && [t terminationReason] == NSTaskTerminationReasonUncaughtSignal && [t terminationStatus] == 15);
    T("a child's stdin ends when the pipe closes", NSTask *t = [[NSTask new] autorelease];
      NSPipe *in = [NSPipe pipe], *out = [NSPipe pipe]; [t setLaunchPath:@"/bin/cat"]; [t setStandardInput:in];
      [t setStandardOutput:out];[t launch]; [[in fileHandleForWriting] writeData:[@"abc" dataUsingEncoding:4]];
          [[in fileHandleForWriting] closeFile]; NSDate *d = [NSDate date];
      while ([t isRunning] && -[d timeIntervalSinceNow] < 4) usleep(10000); BOOL ended = ![t isRunning];[t terminate];
      ended && [[[out fileHandleForReading] readDataToEndOfFile] length] == 3);
    T("launchedTaskWithExecutableURL", NSError *e = nil; __block int st = -1;
      NSTask *t = [NSTask launchedTaskWithExecutableURL:[NSURL fileURLWithPath:@"/bin/sh"]
                                              arguments:@[@"-c", @"exit 3"]
                                                  error:&e
                                     terminationHandler:^(NSTask *x) {
                                       st = [x terminationStatus];
                                     }];
      usleep(500000); t && st == 3 &&
                      [NSTask launchedTaskWithExecutableURL:[NSURL fileURLWithPath:@"/no/such"]
                                                  arguments:@[]
                                                      error:&e
                                         terminationHandler:nil] == nil &&
                      e != nil);
    T(
        "launch raises for a bad path", NSTask *t = [[NSTask new] autorelease]; [t setLaunchPath:@"/no/such"];
        BOOL r = NO;
        @try { [t launch]; } @catch (NSException *e) { r = [[e name] isEqual:NSInvalidArgumentException]; } r);
}

static void urls(void) {
    [@"x" writeToFile:@"/tmp/fdbook-a" atomically:NO encoding:4 error:NULL];
    unlink("/tmp/fdbook-b");
    T("bookmark round trip", NSError *e = nil; BOOL stale = YES;
      NSData *d = [[NSURL fileURLWithPath:@"/tmp/fdbook-a"] bookmarkDataWithOptions:0
                                                     includingResourceValuesForKeys:nil
                                                                      relativeToURL:nil
                                                                              error:&e];
      NSURL *u = [NSURL URLByResolvingBookmarkData:d options:0 relativeToURL:nil bookmarkDataIsStale:&stale error:&e];
          [d length] > 0 && EQ([u lastPathComponent], @"fdbook-a") && !stale);
    T("a bad bookmark gives an error", NSError *e = nil; [NSURL URLByResolvingBookmarkData:[@"junk" dataUsingEncoding:4]
                                                                                   options:0
                                                                             relativeToURL:nil
                                                                       bookmarkDataIsStale:NULL
                                                                                     error:&e] == nil &&
                                                         e != nil);
    T("an alias file resolves", NSError *e = nil; NSURL *to = [NSURL fileURLWithPath:@"/tmp/fdbook-a"];
      NSURL *alias = [NSURL fileURLWithPath:@"/tmp/fdbook.alias"];
      NSData *d = [to bookmarkDataWithOptions:NSURLBookmarkCreationSuitableForBookmarkFile
               includingResourceValuesForKeys:nil
                                relativeToURL:nil
                                        error:&e];
      [NSURL writeBookmarkData:d toURL:alias options:0 error:&e];
      NSURL *u = [NSURL URLByResolvingAliasFileAtURL:alias options:0 error:&e];
          EQ([u lastPathComponent], @"fdbook-a"));
    T("a link resolves as an alias", unlink("/tmp/fdbook-l"); symlink("/tmp/fdbook-a", "/tmp/fdbook-l");
          EQ([[NSURL URLByResolvingAliasFileAtURL:[NSURL fileURLWithPath:@"/tmp/fdbook-l"] options:0
                                            error:NULL] lastPathComponent], @"fdbook-a"));
    T("a file that is no alias stays", NSURL *u = [NSURL fileURLWithPath:@"/tmp/fdbook-a"];
          EQ([NSURL URLByResolvingAliasFileAtURL:u options:0 error:NULL], u));
    T("a missing alias gives an error", NSError *e = nil;
      [NSURL URLByResolvingAliasFileAtURL:[NSURL fileURLWithPath:@"/tmp/fdbook-none"] options:0 error:&e] == nil && e != nil);
    T("security scope", NSURL *u = [NSURL fileURLWithPath:@"/tmp"]; BOOL r = [u startAccessingSecurityScopedResource];
          [u stopAccessingSecurityScopedResource]; r);
    T("URLForAuxiliaryExecutable", NSBundle *b = [NSBundle mainBundle];
      EQ([[b URLForAuxiliaryExecutable:[[b executablePath] lastPathComponent]] path], [b executablePath]) &&
      [b URLForAuxiliaryExecutable:@"nope"] == nil);
}

static void sets(void) {
    T("symbolCharacterSet", [[NSCharacterSet symbolCharacterSet] characterIsMember:'+'] &&
                                ![[NSCharacterSet symbolCharacterSet] characterIsMember:'a']);
    T("nonBaseCharacterSet", [[NSCharacterSet nonBaseCharacterSet] characterIsMember:0x301]);
    T("decomposableCharacterSet", [[NSCharacterSet decomposableCharacterSet] characterIsMember:0xE9]);
    T("capitalizedLetterCharacterSet", [[NSCharacterSet capitalizedLetterCharacterSet] characterIsMember:0x01C5]);
    T("illegalCharacterSet", [[NSCharacterSet illegalCharacterSet] characterIsMember:0xFFFF]);
    T("isSupersetOfSet",
      [[NSCharacterSet alphanumericCharacterSet] isSupersetOfSet:[NSCharacterSet decimalDigitCharacterSet]] &&
          ![[NSCharacterSet decimalDigitCharacterSet] isSupersetOfSet:[NSCharacterSet letterCharacterSet]]);
    T("bitmap round trip", NSData *d = [[NSCharacterSet characterSetWithCharactersInString:@"az"] bitmapRepresentation];
      NSCharacterSet *s = [NSCharacterSet characterSetWithBitmapRepresentation:d];
          [d length] == 8192 && [s characterIsMember:'a'] && [s characterIsMember:'z'] && ![s characterIsMember:'b']);
    T("hasMemberInPlane", [[NSCharacterSet characterSetWithCharactersInString:@"a"] hasMemberInPlane:0] &&
                              ![[NSCharacterSet characterSetWithCharactersInString:@"a"] hasMemberInPlane:1]);
    T("mutable set constructors are mutable",
      NSMutableCharacterSet *m = [NSMutableCharacterSet alphanumericCharacterSet];
      [m addCharactersInString:@"_"];
      [m characterIsMember:'_'] && ![[NSCharacterSet alphanumericCharacterSet] characterIsMember:'_']);
    T("mutable set from string",
      NSMutableCharacterSet *m = [NSMutableCharacterSet characterSetWithCharactersInString:@"a"];
      [m addCharactersInString:@"b"]; [m characterIsMember:'b'] && [m characterIsMember:'a']);
}

static NSString *subs(NSString *s, NSRange r, NSStringEnumerationOptions o) {
    NSMutableString *out = [NSMutableString string];
    [s enumerateSubstringsInRange:r
                          options:o
                       usingBlock:^(NSString *x, NSRange a, NSRange b, BOOL *stop) {
                         [out appendFormat:@"[%@ %lu+%lu %lu+%lu]", x, (long)a.location, (long)a.length,
                                           (long)b.location, (long)b.length];
                       }];
    return out;
}
static void strings(void) {
    T("substrings by words", EQ(subs(@"(Hi, big world)", NSMakeRange(0, 15), NSStringEnumerationByWords),
                                @"[Hi 1+2 0+5][big 5+3 5+4][world 9+5 9+6]"));
    T("substrings by words, reversed",
      EQ(subs(@"one two", NSMakeRange(0, 7), NSStringEnumerationByWords | NSStringEnumerationReverse),
         @"[two 4+3 4+3][one 0+3 0+4]"));
    T("substrings by lines", EQ(subs(@"a\nbc\r\n\nd", NSMakeRange(0, 8), NSStringEnumerationByLines),
                                @"[a 0+1 0+2][bc 2+2 2+4][ 6+0 6+1][d 7+1 7+1]"));
    T("substrings by lines, reversed",
      EQ(subs(@"a\nbc", NSMakeRange(0, 4), NSStringEnumerationByLines | NSStringEnumerationReverse),
         @"[bc 2+2 2+2][a 0+1 0+2]"));
    T("substrings by characters", NSString *s = [NSString stringWithFormat:@"ae%C%@", (unichar)0x301, cp(0x1F600)];
      __block int n = 0; __block NSUInteger longest = 0;
      [s enumerateSubstringsInRange:NSMakeRange(0, [s length])
                            options:NSStringEnumerationByComposedCharacterSequences
                         usingBlock:^(NSString *x, NSRange a, NSRange b, BOOL *stop) {
                           n++;
                           longest = MAX(longest, a.length);
                         }];
      n == 3 && longest == 2);
    T("substrings by sentences", __block int n = 0;
      [@"One here. Two there." enumerateSubstringsInRange:NSMakeRange(0, 20)
                                                  options:NSStringEnumerationBySentences
                                               usingBlock:^(NSString *x, NSRange a, NSRange b, BOOL *stop) {
                                                 n++;
                                               }];
      n == 2);
    T("substring enumeration stops", __block int n = 0;
      [@"a b c" enumerateSubstringsInRange:NSMakeRange(0, 5)
                                   options:NSStringEnumerationByWords
                                usingBlock:^(NSString *x, NSRange a, NSRange b, BOOL *stop) {
                                  n++;
                                  *stop = YES;
                                }];
      n == 1);
    T("editing while enumerating", NSMutableString *m = [NSMutableString stringWithString:@"one two three"];
      [m enumerateSubstringsInRange:NSMakeRange(0, 13)
                            options:NSStringEnumerationByWords
                         usingBlock:^(NSString *x, NSRange a, NSRange b, BOOL *stop) {
                           [m replaceCharactersInRange:a withString:[x stringByAppendingString:x]];
                         }];
      EQ(m, @"oneone twotwo threethree"));
    T(
        "enumeration range is checked", BOOL r = NO; @try { subs(@"abc", NSMakeRange(2, 5), 0); }
        @catch (NSException *e) { r = [[e name] isEqual:NSRangeException]; } r);
    T("composed sequence covers combining marks", NSString *s = [NSString stringWithFormat:@"e%Cx", (unichar)0x301];
      NSEqualRanges([s rangeOfComposedCharacterSequenceAtIndex:1], NSMakeRange(0, 2)) &&
      NSEqualRanges([s rangeOfComposedCharacterSequencesForRange:NSMakeRange(1, 2)], NSMakeRange(0, 3)));
    T("localizedUppercaseString", EQ([@"abc" localizedUppercaseString], @"ABC") &&
                                      EQ([@"ABC" localizedLowercaseString], @"abc") &&
                                      EQ([@"ab cd" localizedCapitalizedString], @"Ab Cd"));
    T("uppercaseStringWithLocale tr", EQ([@"i" uppercaseStringWithLocale:[NSLocale localeWithLocaleIdentifier:@"tr"]],
                                         ([NSString stringWithFormat:@"%C", (unichar)0x130])));
    NSString *resume = [NSString stringWithFormat:@"my R%Csum%C", (unichar)0xE9, (unichar)0xE9];
    T("localizedStandardContainsString",
      [resume localizedStandardContainsString:@"resume"] &&
          NSEqualRanges([resume localizedStandardRangeOfString:@"RESUME"], NSMakeRange(3, 6)) &&
          ![resume localizedStandardContainsString:@"zzz"]);
    T("localizedCaseInsensitiveContainsString", [@"Hello" localizedCaseInsensitiveContainsString:@"ELL"] &&
                                                    ![resume localizedCaseInsensitiveContainsString:@"resume"]);
    T("commonPrefixWithString",
      EQ([@"Hello" commonPrefixWithString:@"helium" options:NSCaseInsensitiveSearch], @"Hel") &&
          EQ([@"Hello" commonPrefixWithString:@"helium" options:0], @""));
    T("stringByFoldingWithOptions",
      EQ([resume stringByFoldingWithOptions:NSDiacriticInsensitiveSearch | NSCaseInsensitiveSearch locale:nil],
         @"my resume"));
    T("stringByApplyingTransform", NSString *k = [NSString stringWithFormat:@"%C%C", (unichar)0x30AB, (unichar)0x30BF];
      EQ([k stringByApplyingTransform:NSStringTransformToLatin reverse:NO], @"kata") &&
      EQ([@"kata" stringByApplyingTransform:NSStringTransformLatinToKatakana reverse:NO], k) &&
      EQ([resume stringByApplyingTransform:NSStringTransformStripDiacritics reverse:NO], @"my Resume") &&
      [@"a" stringByApplyingTransform:@"No-Such" reverse:NO] == nil);
    T("rangeOfCharacterFromSet:options:",
      [@"a1b2" rangeOfCharacterFromSet:[NSCharacterSet decimalDigitCharacterSet] options:NSBackwardsSearch].location ==
          3);
    T("stringByAddingPercentEscapes",
      EQ([@"a b%" stringByAddingPercentEscapesUsingEncoding:NSUTF8StringEncoding], @"a%20b%25"));
    T("canBeConvertedToEncoding", [@"abc" canBeConvertedToEncoding:NSASCIIStringEncoding] &&
                                      ![resume canBeConvertedToEncoding:NSASCIIStringEncoding]);
    T("localizedNameOfStringEncoding", [[NSString localizedNameOfStringEncoding:NSUTF8StringEncoding] length] > 0);
    T("usedEncoding", NSStringEncoding u = 0; NSError *e = nil;
      const unsigned char le[] = {0xff, 0xfe, 'h', 0, 'i', 0}, bad[] = {'a', 0xe9, 'b'};
      [[NSData dataWithBytes:le length:6] writeToFile:@"/tmp/fdenc" atomically:NO];
      BOOL a = EQ([NSString stringWithContentsOfFile:@"/tmp/fdenc" usedEncoding:&u error:&e], @"hi") &&
               u == NSUTF16StringEncoding;
      [[NSData dataWithBytes:bad length:3] writeToFile:@"/tmp/fdenc" atomically:NO];
      BOOL b = [NSString stringWithContentsOfFile:@"/tmp/fdenc" usedEncoding:&u error:&e] == nil &&
               [e code] == NSFileReadUnknownStringEncodingError;
      [@"plain" writeToURL:[NSURL fileURLWithPath:@"/tmp/fdenc"]
                atomically:NO
                  encoding:NSUTF8StringEncoding
                     error:NULL];
      a && b &&
      EQ([NSString stringWithContentsOfURL:[NSURL fileURLWithPath:@"/tmp/fdenc"] usedEncoding:&u error:&e], @"plain") &&
      u == NSUTF8StringEncoding);
}

static void collections(void) {
    NSData *d = [@"abcabc" dataUsingEncoding:4], *bc = [@"bc" dataUsingEncoding:4];
    T("rangeOfData",
      NSEqualRanges([d rangeOfData:bc options:0 range:NSMakeRange(0, 6)], NSMakeRange(1, 2)) &&
          NSEqualRanges([d rangeOfData:bc options:NSDataSearchBackwards range:NSMakeRange(0, 6)], NSMakeRange(4, 2)) &&
          [d rangeOfData:bc options:NSDataSearchAnchored range:NSMakeRange(0, 6)].location == NSNotFound &&
          [d rangeOfData:bc options:NSDataSearchAnchored | NSDataSearchBackwards range:NSMakeRange(0, 6)].location ==
              4 &&
          [d rangeOfData:bc options:0 range:NSMakeRange(2, 3)].location == NSNotFound);
    T(
        "rangeOfData range check", BOOL r = NO; @try { [d rangeOfData:bc options:0 range:NSMakeRange(3, 9)]; }
        @catch (NSException *e) { r = [[e name] isEqual:NSRangeException]; } r);
    T("data deallocator", __block NSUInteger n = 0; void *b = malloc(5); memcpy(b, "12345", 5);
      NSData *x = [[NSData alloc] initWithBytesNoCopy:b
                                               length:5
                                          deallocator:^(void *p, NSUInteger l) {
                                            n = l;
                                            free(p);
                                          }];
      BOOL held = [x bytes] == b && n == 0;[x release]; held && n == 5);
    NSMutableIndexSet *s = [NSMutableIndexSet indexSetWithIndexesInRange:NSMakeRange(2, 3)];
    [s addIndexesInRange:NSMakeRange(10, 2)];
    T("indexesPassingTest", EQ([s indexesPassingTest:^BOOL(NSUInteger i, BOOL *stop) {
                                 return i % 2 == 0;
                               }],
                               ({
                                   NSMutableIndexSet *m = [NSMutableIndexSet indexSetWithIndex:2];
                                   [m addIndex:4];
                                   [m addIndex:10];
                                   m;
                               })));
    T("indexWithOptions reverse", [s indexWithOptions:NSEnumerationReverse
                                          passingTest:^BOOL(NSUInteger i, BOOL *stop) {
                                            return i < 10;
                                          }] == 4 &&
                                      [s indexPassingTest:^BOOL(NSUInteger i, BOOL *stop) {
                                        return i > 99;
                                      }] == NSNotFound);
    T("enumerateRanges", NSMutableString *o = [NSMutableString string];
      [s enumerateRangesUsingBlock:^(NSRange r, BOOL *stop) {
        [o appendString:NSStringFromRange(r)];
      }];
      [s enumerateRangesInRange:NSMakeRange(3, 8)
                        options:NSEnumerationReverse
                     usingBlock:^(NSRange r, BOOL *stop) {
                       [o appendString:NSStringFromRange(r)];
                     }];
      EQ(o, @"{2, 3}{10, 2}{10, 1}{3, 2}"));
    T("countOfIndexesInRange", [s countOfIndexesInRange:NSMakeRange(4, 7)] == 2 &&
                                   [s intersectsIndexesInRange:NSMakeRange(4, 1)] &&
                                   ![s intersectsIndexesInRange:NSMakeRange(5, 5)]);
}

static void misc(void) {
    NSFileManager *m = [NSFileManager defaultManager];
    [m removeItemAtPath:@"/tmp/fdd" error:NULL];
    [m createDirectoryAtPath:@"/tmp/fdd/a/s" withIntermediateDirectories:YES attributes:nil error:NULL];
    [m createDirectoryAtPath:@"/tmp/fdd/b/s" withIntermediateDirectories:YES attributes:nil error:NULL];
    for (NSString *x in @[@"a", @"b"]) {
        [@"same" writeToFile:[NSString stringWithFormat:@"/tmp/fdd/%@/s/f", x] atomically:NO encoding:4 error:NULL];
        symlink("s/f", [[NSString stringWithFormat:@"/tmp/fdd/%@/l", x] UTF8String]);
    }
    T("contentsEqualAtPath", BOOL a = [m contentsEqualAtPath:@"/tmp/fdd/a" andPath:@"/tmp/fdd/b"];
      [@"diff" writeToFile:@"/tmp/fdd/b/s/f" atomically:NO encoding:4 error:NULL];
      a && ![m contentsEqualAtPath:@"/tmp/fdd/a" andPath:@"/tmp/fdd/b"] &&
      ![m contentsEqualAtPath:@"/tmp/fdd/a/l" andPath:@"/tmp/fdd/a/s/f"] &&
      ![m contentsEqualAtPath:@"/tmp/none" andPath:@"/tmp/none"]);
    T("timer with invocation", Obj *o = [Obj new];
      NSInvocation *i = [NSInvocation invocationWithMethodSignature:[o methodSignatureForSelector:@selector(hit:)]];
      [i setTarget:o]; [i setSelector:@selector(hit:)];
      [NSTimer scheduledTimerWithTimeInterval:0.05 invocation:i repeats:NO]; spin(0.3); o->calls == 1);
    NSLocale *en = [NSLocale localeWithLocaleIdentifier:@"en_US"];
    T("NSLocale names", EQ([en localizedStringForLanguageCode:@"de"], @"German") &&
                            EQ([en localizedStringForCountryCode:@"FR"], @"France") &&
                            EQ([en localizedStringForCurrencyCode:@"EUR"], @"Euro") &&
                            EQ([en localizedStringForLocaleIdentifier:@"de_CH"], @"German (Switzerland)"));
    T("JSON pair escapes",
      id j = [NSJSONSerialization JSONObjectWithData:[@"[\"\\ud83d\\ude00\\u00e9\"]" dataUsingEncoding:4]
                                             options:0
                                               error:NULL];
      EQ([j objectAtIndex:0], ([cp(0x1F600) stringByAppendingFormat:@"%C", (unichar)0xE9])));
    T("JSON errors", NSError *e = nil;
      BOOL a = [NSJSONSerialization JSONObjectWithData:[@"{\"a\":}" dataUsingEncoding:4] options:0 error:&e] == nil &&
               [e code] == 3840;
      e = nil;
      BOOL b = [NSJSONSerialization JSONObjectWithData:[@"[1] x" dataUsingEncoding:4] options:0 error:&e] == nil && e;
      e = nil;
      a && b && [NSJSONSerialization JSONObjectWithData:[@"1" dataUsingEncoding:4] options:0 error:&e] == nil && e &&
      EQ([NSJSONSerialization JSONObjectWithData:[@"1" dataUsingEncoding:4]
                                         options:NSJSONReadingFragmentsAllowed
                                           error:NULL],
         @1));
    T("JSON pretty print",
      NSString *s = [[[NSString alloc]
          initWithData:[NSJSONSerialization dataWithJSONObject:@{
              @"b": @[@1, @0.1],
              @"a": @YES
          }
                                                       options:NSJSONWritingPrettyPrinted | NSJSONWritingSortedKeys
                                                         error:NULL]
              encoding:4] autorelease];
      EQ(s, @"{\n  \"a\" : true,\n  \"b\" : [\n    1,\n    0.1\n  ]\n}"));
    T(
        "JSON raises for other objects", BOOL r = NO; @try {
            [NSJSONSerialization dataWithJSONObject:@[[NSDate date]] options:0 error:NULL];
        } @catch (NSException *e) { r = [[e name] isEqual:NSInvalidArgumentException]; } r);
    T("JSON streams", NSOutputStream *o = [NSOutputStream outputStreamToMemory];[o open];
      NSInteger n = [NSJSONSerialization writeJSONObject:@[@1, @2] toStream:o options:0 error:NULL];
      NSData *d = [o propertyForKey:NSStreamDataWrittenToMemoryStreamKey];
      NSInputStream *i = [NSInputStream inputStreamWithData:d];[i open];
      n == 5 && EQ([NSJSONSerialization JSONObjectWithStream:i options:0 error:NULL], (@[@1, @2])));
}

static BOOL answers(id v, Class like) {
    unsigned n;
    BOOL all = YES;
    Method *m = class_copyMethodList(like, &n);
    for (unsigned i = 0; i < n; i++) {
        SEL s = method_getName(m[i]);
        const char *c = sel_getName(s);
        if (c[0] == '_' || c[0] == '.' || !strncmp(c, "init", 4))
            continue;
        if (![v respondsToSelector:s]) {
            printf("  %s lacks %s\n", object_getClassName(v), c);
            all = NO;
        }
    }
    return all;
}
static void numbers(void) {
    T("booleans answer NSNumber's methods",
      answers([NSNumber numberWithBool:YES], [NSNumber class]) && answers((id)kCFBooleanFalse, [NSNumber class]));
    T("CF numbers answer NSNumber's methods", int i = 5;
      answers((id)CFNumberCreate(NULL, kCFNumberIntType, &i), [NSNumber class]) && answers(@5, [NSNumber class]) &&
      answers(@5.5, [NSNumber class]));
    T("boolean values", id t = [NSNumber numberWithBool:YES]; *[t objCType] == 'c' && EQ([t stringValue], @"1") &&
                                                              [t compare:@0] == NSOrderedDescending &&
                                                              [t isEqualToNumber:@1] && [t unsignedLongLongValue] == 1);
    T(
        "an unknown selector raises", BOOL r = NO;
        @try { [(id)[NSObject new] performSelector:@selector(noSuchThing)]; } @catch (NSException *e) {
            r = [[e name] isEqual:NSInvalidArgumentException] &&
                [[e reason] rangeOfString:@"unrecognized selector sent to"].location != NSNotFound;
        } r);
    T(
        "an unknown class selector raises", BOOL r = NO; @try {
            [(id)[NSObject class] performSelector:@selector(noSuchThing)];
        } @catch (NSException *e) { r = [[e name] isEqual:NSInvalidArgumentException]; } r);
    NSNumberFormatter *f = [[NSNumberFormatter new] autorelease];
    NSLocale *us = [NSLocale localeWithLocaleIdentifier:@"en_US"];
    [f setLocale:us];
    T("number, no style", EQ([f stringFromNumber:@42], @"42"));
    [f setNumberStyle:NSNumberFormatterDecimalStyle];
    T("number, decimal",
      EQ([f stringFromNumber:@1.5], @"1.5") && EQ([f stringFromNumber:@1234567.25], @"1,234,567.25"));
    T("number, fraction digits", [f setMinimumFractionDigits:2]; [f setMaximumFractionDigits:2];
      BOOL a = EQ([f stringFromNumber:@3], @"3.00"); [f setMinimumFractionDigits:0]; [f setMaximumFractionDigits:0];
      a && EQ([f stringFromNumber:@2.6], @"3") && [f minimumFractionDigits] == 0);
    T("number, grouping off", [f setUsesGroupingSeparator:NO]; EQ([f stringFromNumber:@12345], @"12345"));
    T("number, prefix and suffix", [f setPositivePrefix:@"+"]; [f setPositiveSuffix:@" pt"];
      EQ([f stringFromNumber:@5], @"+5 pt") && EQ([f positivePrefix], @"+"));
    NSNumberFormatter *p = [[NSNumberFormatter new] autorelease];
    [p setLocale:us];
    [p setNumberStyle:NSNumberFormatterPercentStyle];
    T("number, percent", EQ([p stringFromNumber:@0.25], @"25%") && EQ([p numberFromString:@"50%"], @0.5));
    [p setNumberStyle:NSNumberFormatterCurrencyStyle];
    T("number, currency", EQ([p stringFromNumber:@1234.5], @"$1,234.50"));
    T("number, currency code", [p setCurrencyCode:@"JPY"];
      [[p stringFromNumber:@10] rangeOfString:@"10"].location != NSNotFound &&
      ![[p stringFromNumber:@10] hasPrefix:@"$"]);
    NSNumberFormatter *de = [[NSNumberFormatter new] autorelease];
    [de setLocale:[NSLocale localeWithLocaleIdentifier:@"de_DE"]];
    [de setNumberStyle:NSNumberFormatterDecimalStyle];
    T("number, German", EQ([de stringFromNumber:@1234.5], @"1.234,5") && EQ([de numberFromString:@"1.234,5"], @1234.5));
    NSNumberFormatter *q = [[NSNumberFormatter new] autorelease];
    [q setLocale:us];
    [q setNumberStyle:NSNumberFormatterDecimalStyle];
    T("number from string", EQ([q numberFromString:@"1,234"], @1234) && [q numberFromString:@"12abc"] == nil &&
                                [q numberFromString:@"abc"] == nil && [q numberFromString:@""] == nil);
    T("number limits", [q setMinimum:@0]; [q setMaximum:@10]; NSError *e = nil; id v = nil;
      [q numberFromString:@"11"] == nil && EQ([q numberFromString:@"10"], @10) &&
      ![q getObjectValue:&v forString:@"-1" range:NULL error:&e] && e);
    T("number setFormat", NSNumberFormatter *x = [[NSNumberFormatter new] autorelease]; [x setLocale:us];
      [x setFormat:@"#,##0.00;zero;(#,##0.00)"];
      EQ([x stringFromNumber:@1234.5], @"1,234.50") && EQ([x stringFromNumber:@-2], @"(2.00)") &&
      EQ([x stringFromNumber:@0], @"zero"));
    T("number spelled out", [q setNumberStyle:NSNumberFormatterSpellOutStyle];
      EQ([q stringFromNumber:@21], @"twenty-one"));
    T("number formatter copies", NSNumberFormatter *c = [[de copy] autorelease]; [c setMaximumFractionDigits:0];
      EQ([de stringFromNumber:@1.5], @"1,5") && c != de);
    T("number decimal numbers", [de setGeneratesDecimalNumbers:YES];
      [[de numberFromString:@"0,1"] isKindOfClass:[NSDecimalNumber class]]);
    T("localizedStringFromNumber",
      [[NSNumberFormatter localizedStringFromNumber:@12 numberStyle:NSNumberFormatterDecimalStyle] isEqual:@"12"]);
}
static NSXMLDocument *xdoc(NSString *s) {
    return [[[NSXMLDocument alloc] initWithXMLString:s options:0 error:NULL] autorelease];
}
static NSString *names(NSArray *nodes) {
    NSMutableArray *a = [NSMutableArray array];
    for (NSXMLNode *n in nodes)
        [a addObject:[n name] ?: [n stringValue]];
    return [a componentsJoinedByString:@" "];
}
// index, parent and both sibling links of every node must agree with -children
static BOOL sound(NSXMLNode *n) {
    NSArray *kids = [n children];
    if ([kids count] != [n childCount])
        return NO;
    for (NSUInteger i = 0; i < [kids count]; i++) {
        NSXMLNode *k = kids[i];
        if ([k index] != i || [k parent] != n || [n childAtIndex:i] != k || [k level] != [n level] + 1 ||
            [k rootDocument] != [n rootDocument] || [k previousSibling] != (i ? kids[i - 1] : nil) ||
            [k nextSibling] != (i + 1 < [kids count] ? kids[i + 1] : nil) || !sound(k))
            return NO;
    }
    return YES;
}
static NSString *raised(void (^block)(void)) {
    @try {
        block();
    } @catch (NSException *e) {
        return [e name];
    }
    return nil;
}
static void notes(void) {
    // the freed port used to come back through the notification its dealloc posts
    T("port dealloc posts and stays dead", __block int seen = 0; 
      id tok = [[NSNotificationCenter defaultCenter] addObserverForName:NSPortDidBecomeInvalidNotification
                                                                 object:nil
                                                                  queue:nil
                                                             usingBlock:^(NSNotification *n) {
                                                                 seen++;
                                                             }];
      for (int n = 0; n < 100; n++) @autoreleasepool {
          [NSPort port];
      } [[NSNotificationCenter defaultCenter] removeObserver:tok];
      seen == 100);
    T("notification center from many threads", __block volatile int seen = 0;
      dispatch_apply(8, dispatch_get_global_queue(0, 0), ^(size_t t) {
          for (int n = 0; n < 2000; n++) @autoreleasepool {
              NSObject *me = [[NSObject new] autorelease];
              id tok = [[NSNotificationCenter defaultCenter] addObserverForName:@"many" object:me queue:nil
                                                                     usingBlock:^(NSNotification *x) {
                                                                         __sync_fetch_and_add(&seen, 1);
                                                                     }];
              [[NSNotificationCenter defaultCenter] postNotificationName:@"many" object:me];
              [[NSNotificationCenter defaultCenter] removeObserver:tok];
          }
      });
      seen == 16000);
}
static void locales(void) {
    // CoreFoundation read this one's ivars as if it had made it
    NSLocale *now = [NSLocale currentLocale], *live = [NSLocale autoupdatingCurrentLocale];
    CFLocaleRef cf = (CFLocaleRef)live;
    T("autoupdating locale through CFLocale", EQ((id)CFLocaleGetIdentifier(cf), [now localeIdentifier]) &&
      EQ((id)CFLocaleGetValue(cf, kCFLocaleDecimalSeparator), [now decimalSeparator]) &&
      EQ([(id)CFLocaleCopyDisplayNameForPropertyValue(cf, kCFLocaleLanguageCode, CFSTR("de")) autorelease],
         [now localizedStringForLanguageCode:@"de"]));
    T("autoupdating locale in formatters",
      EQ([NSDateFormatter dateFormatFromTemplate:@"jmm" options:0 locale:live],
         [NSDateFormatter dateFormatFromTemplate:@"jmm" options:0 locale:now]));
    T("autoupdating locale formats", NSDateFormatter *a = [[NSDateFormatter new] autorelease],
      *b = [[NSDateFormatter new] autorelease]; NSNumberFormatter *n = [[NSNumberFormatter new] autorelease];
      [a setLocale:live]; [b setLocale:now]; [a setTimeStyle:NSDateFormatterShortStyle];
      [b setTimeStyle:NSDateFormatterShortStyle]; [n setNumberStyle:NSNumberFormatterDecimalStyle]; [n setLocale:live];
      NSDate *d = [NSDate dateWithTimeIntervalSince1970:0];
      EQ([a stringFromDate:d], [b stringFromDate:d]) && EQ([n stringFromNumber:@1234.5], @"1,234.5"));
}
static void xml(void) {
    NSString *s = @"<?xml version='1.0'?><!DOCTYPE r [<!ELEMENT r ANY>]><!--c--><r "
                  @"xmlns:p='urn:p'><a>1<b/></a><p:i p:v='7'>two</p:i><?pi x?></r><!--end-->";
    NSXMLDocument *d = xdoc(s);
    NSXMLElement *r = [d rootElement], *a = (id)[r childAtIndex:0], *i = (id)[r childAtIndex:1];
    T("xml siblings", [a nextSibling] == i && [i previousSibling] == a && ![a previousSibling] &&
                          ![[i nextSibling] nextSibling] && EQ([[i nextSibling] name], @"pi"));
    T("xml one object per node", [r childAtIndex:0] == a && [a parent] == r && [r parent] == d && [d rootElement] == r);
    T("xml root document and level",
      [i rootDocument] == d && [d rootDocument] == d && [d level] == 0 && [r level] == 1 && [i level] == 2);
    T("xml tree is sound", sound(d));
    T("xml DTD is not a child", [d childCount] == 3 && [r index] == 1 && [[r previousSibling] kind] == NSXMLCommentKind);
    T("xml nextNode in document order", NSMutableArray *w = [NSMutableArray array];
      for (NSXMLNode *n = d; n; n = [n nextNode])[w addObject:n];
      EQ(names([w subarrayWithRange:NSMakeRange(2, 7)]), @"r a text b p:i text pi") && [w count] == 10);
    T("xml previousNode is the reverse", NSMutableArray *f = [NSMutableArray array], *b = [NSMutableArray array];
      for (NSXMLNode *n = [d nextNode]; n; n = [n nextNode])[f addObject:n];
      for (NSXMLNode *n = [f lastObject]; n; n = [n previousNode])[b insertObject:n atIndex:0]; [f count] == 9 &&
      [f isEqual:b]);
    T("xml attribute has a parent, no siblings", NSXMLNode *v = [i attributeForName:@"p:v"];
      [v parent] == i && ![v nextSibling] && ![v nextNode] && [v childCount] == 0 && [i childCount] == 1);
    T("xml childAtIndex: bounds",
      EQ(raised(^{ [r childAtIndex:3]; }), NSRangeException) && ![[a childAtIndex:1] childAtIndex:0]);
    T("xml parent of the root survives use", for (int n = 0; n < 50; n++) @autoreleasepool {
          [[[d rootElement] parent] name];
      } EQ([[d rootElement] name], @"r"));

    T("xml insert, remove, replace", NSXMLDocument *e = xdoc(@"<r><a/><b/></r>"); NSXMLElement *q = [e rootElement];
      NSXMLElement *n = [NSXMLElement elementWithName:@"n"], *m = [NSXMLElement elementWithName:@"m"];
      [q insertChild:n atIndex:1]; BOOL one = EQ(names([q children]), @"a n b") && sound(e) && [n rootDocument] == e;
      [q removeChildAtIndex:0]; BOOL two = EQ(names([q children]), @"n b") && sound(e) && [n index] == 0;
      [q replaceChildAtIndex:0 withNode:m]; [q addChild:n];
      one && two && EQ(names([q children]), @"m b n") && sound(e));
    T("xml insertChildren and setChildren", NSXMLElement *q = [NSXMLElement elementWithName:@"q"];
      [q insertChildren:@[ [NSXMLNode textWithStringValue:@"x"], [NSXMLNode textWithStringValue:@"y"] ] atIndex:0];
      BOOL one = [q childCount] == 2 && EQ([q stringValue], @"xy") && sound(q);
      [q setChildren:[[[q children] reverseObjectEnumerator] allObjects]];
      BOOL two = EQ([q stringValue], @"yx") && sound(q); [q setChildren:nil]; one && two && [q childCount] == 0);
    T("xml editing bounds", NSXMLElement *q = [NSXMLElement elementWithName:@"q"],
                                         *n = [NSXMLElement elementWithName:@"n"];
      EQ(raised(^{ [q insertChild:n atIndex:1]; }), NSRangeException) &&
      EQ(raised(^{ [q removeChildAtIndex:0]; }), NSRangeException) &&
      EQ(raised(^{ [q replaceChildAtIndex:0 withNode:n]; }), NSRangeException) && ![n parent]);
    T("xml child in a tree is refused", NSXMLDocument *e = xdoc(@"<r><a/><b/></r>"); NSXMLElement *q = [e rootElement];
      NSXMLNode *k = [q childAtIndex:0]; NSXMLNode *o = [q childAtIndex:1];
      raised(^{ [(NSXMLElement *)o addChild:k]; }) && raised(^{ [q replaceChildAtIndex:0 withNode:o]; }) &&
      raised(^{ [(id)k addChild:q]; }) && EQ(names([q children]), @"a b") && sound(e));
    T("xml detach", NSXMLDocument *e = [[NSXMLDocument alloc] initWithXMLString:s options:0 error:NULL];
      NSXMLElement *k = [[[e rootElement] elementsForName:@"p:i"][0] retain]; NSXMLNode *t = [[k childAtIndex:0] retain];
      [k detach]; BOOL one = sound(e) && [[e rootElement] childCount] == 2 && ![k parent] && ![k rootDocument] &&
                             ![k nextSibling] && [k level] == 0 && [t parent] == k;
      [e release]; one && EQ([k URI], @"urn:p") && EQ([[k attributeForName:@"p:v"] stringValue], @"7") &&
                   EQ([k XMLString], @"<p:i xmlns:p=\"urn:p\" p:v=\"7\">two</p:i>"));
    T("xml node outlives its document", NSXMLNode *k; @autoreleasepool {
        k = [[[[xdoc(s) rootElement] childAtIndex:0] childAtIndex:0] retain];
    } BOOL one = EQ([k stringValue], @"1") && [[k rootDocument] childCount] == 3;
      [k release]; one);
    T("xml moved to another document", NSXMLElement *k; NSXMLDocument *e = xdoc(@"<z/>"); @autoreleasepool {
        k = [[[xdoc(s) rootElement] childAtIndex:0] retain];
        [k detach];
        [[e rootElement] addChild:k];
    } [k release]; sound(e) && EQ([[e rootElement] XMLString], @"<z><a>1<b/></a></z>"));
    T("xml set root element", NSXMLDocument *e = xdoc(s); NSXMLElement *o = [e rootElement],
                                                                      *n = [NSXMLElement elementWithName:@"n"];
      [e setRootElement:n]; [e childCount] == 1 && [e rootElement] == n && ![o parent] && sound(e) && sound(o));
    T("xml document children", NSXMLDocument *e = [NSXMLNode documentWithRootElement:[NSXMLElement elementWithName:@"n"]];
      [e insertChild:[NSXMLNode commentWithStringValue:@"c"] atIndex:0];
      [e addChild:[NSXMLNode processingInstructionWithName:@"p" stringValue:@"v"]];
      sound(e) && [[e rootElement] index] == 1 && raised(^{ [e addChild:[NSXMLElement elementWithName:@"m"]]; }) &&
      raised(^{ [e addChild:[NSXMLNode textWithStringValue:@"t"]]; }) && [e childCount] == 3);
    T("xml addAttribute: replaces", NSXMLElement *q = [[[NSXMLElement alloc] initWithXMLString:@"<q a='1' b='2' c='3'/>"
                                                                                       error:NULL] autorelease];
      NSXMLNode *n = [NSXMLNode attributeWithName:@"b" stringValue:@"x&y"], *o = [q attributeForName:@"b"];
      [q addAttribute:n]; [n parent] == q && ![o parent] && EQ([o stringValue], @"2") &&
                          EQ([q XMLString], @"<q a=\"1\" b=\"x&amp;y\" c=\"3\"/>"));
    T("xml attributes set and removed", NSXMLElement *q = [NSXMLElement elementWithName:@"q"];
      [q setAttributesWithDictionary:@{@"k" : @"v"}]; NSXMLNode *k = [q attributeForName:@"k"];
      [q removeAttributeForName:@"k"]; [[q attributes] count] == 0 && EQ([k stringValue], @"v") && ![k parent]);
    T("xml setStringValue: keeps old children alive", NSXMLElement *q = [[[NSXMLElement alloc]
                                                          initWithXMLString:@"<q>old<b/></q>"
                                                                      error:NULL] autorelease];
      NSXMLNode *o = [q childAtIndex:0]; [q setStringValue:@"a & <b>"];
      EQ([o stringValue], @"old") && ![o parent] && [q childCount] == 1 &&
      EQ([q XMLString], @"<q>a &amp; &lt;b&gt;</q>"));
    T("xml elements by local name and URI", [[r elementsForLocalName:@"i" URI:@"urn:p"] isEqual:@[ i ]] &&
                                                [[r elementsForLocalName:@"i" URI:nil] count] == 0 &&
                                                [[r elementsForLocalName:@"a" URI:nil] isEqual:@[ a ]] &&
                                                [i attributeForLocalName:@"v" URI:@"urn:p"] == [i attributeForName:@"p:v"]);
    T("xml CDATA is text", [[[xdoc(@"<r><![CDATA[a<b]]></r>") rootElement] childAtIndex:0] kind] == NSXMLTextKind);
    T("xml copy stands alone", NSXMLElement *k = [[i copy] autorelease];
      k != i && ![k parent] && EQ([k URI], @"urn:p") && EQ([k stringValue], @"two") &&
      EQ([[[d copy] autorelease] XMLString], [d XMLString]));
    T("xml wrapped from many threads", __block volatile int bad = 0;
      dispatch_apply(8, dispatch_get_global_queue(0, 0), ^(size_t t) {
          for (int n = 0; n < 5000; n++) @autoreleasepool {
              if (![[[[r childAtIndex:n % 3] parent] name] isEqual:@"r"])
                  bad++;
          }
      });
      bad == 0);
}
static NSString *all(NSString *pattern, NSRegularExpressionOptions options, NSString *text) {
    NSError *error = nil;
    NSRegularExpression *r = [NSRegularExpression regularExpressionWithPattern:pattern options:options error:&error];
    NSMutableArray *found = [NSMutableArray array];
    if (r == nil)
        return [NSString stringWithFormat:@"no expression, %@", error];
    for (NSTextCheckingResult *m in [r matchesInString:text options:0 range:NSMakeRange(0, [text length])])
        [found addObject:[text substringWithRange:[m range]]];
    return [found componentsJoinedByString:@"|"];
}
static NSArray *detect(NSTextCheckingTypes types, NSString *text) {
    return [[NSDataDetector dataDetectorWithTypes:types error:NULL] matchesInString:text options:0 range:NSMakeRange(0, [text length])];
}
static void regexes(void) {
    NSRange (^whole)(NSString *) = ^(NSString *s) { return NSMakeRange(0, [s length]); };
    T("regex word boundary and class", EQ(all(@"\\b\\w{3}\\b", 0, @"one three two"), @"one|two"));
    T("regex lazy", EQ(all(@"<.+?>", 0, @"<a><b>"), @"<a>|<b>"));
    T("regex lookahead", EQ(all(@"\\w+(?=!)", 0, @"hey you! there"), @"you") && EQ(all(@"(?<!\\$)\\b\\d+", 0, @"$5 7"), @"7"));
    T("regex ignore case and lines", EQ(all(@"^b$", NSRegularExpressionCaseInsensitive | NSRegularExpressionAnchorsMatchLines, @"a\nB\nc"), @"B"));
    T("regex literal option", EQ(all(@"a.c", NSRegularExpressionIgnoreMetacharacters, @"abc a.c"), @"a.c"));
    T("regex unicode", EQ(all(@"\\p{Lu}", 0, @"a\u00c9b\u0416"), @"\u00c9|\u0416"));
    T("regex bad pattern", NSError *e = nil;
      ![NSRegularExpression regularExpressionWithPattern:@"(a" options:0 error:&e] && e != nil && [[e domain] isEqual:NSCocoaErrorDomain]);
    T("regex groups by number and name", NSString *s = @"key=val";
      NSRegularExpression *r = [NSRegularExpression regularExpressionWithPattern:@"(?<k>\\w+)=(?<v>\\w+)(x)?" options:0 error:NULL];
      NSTextCheckingResult *m = [r firstMatchInString:s options:0 range:whole(s)];
      [r numberOfCaptureGroups] == 3 && [m numberOfRanges] == 4 && NSEqualRanges([m rangeAtIndex:2], NSMakeRange(4, 3)) &&
      [m rangeAtIndex:3].location == NSNotFound && NSEqualRanges([m rangeWithName:@"v"], NSMakeRange(4, 3)) &&
      [m rangeWithName:@"nope"].location == NSNotFound && [m regularExpression] == r && [m resultType] == NSTextCheckingTypeRegularExpression);
    T("regex enumerate stops", __block int n = 0;
      [[NSRegularExpression regularExpressionWithPattern:@"a" options:0 error:NULL]
          enumerateMatchesInString:@"aaaa" options:0 range:NSMakeRange(0, 4)
                        usingBlock:^(NSTextCheckingResult *m, NSMatchingFlags f, BOOL *stop) { *stop = ++n == 2; }];
      n == 2);
    T("regex enumerate reports completion", __block BOOL done = NO;
      [[NSRegularExpression regularExpressionWithPattern:@"z" options:0 error:NULL]
          enumerateMatchesInString:@"aaaa" options:NSMatchingReportCompletion range:NSMakeRange(0, 4)
                        usingBlock:^(NSTextCheckingResult *m, NSMatchingFlags f, BOOL *stop) { done |= m == nil && (f & NSMatchingCompleted); }];
      done);
    T("regex template", NSString *s = @"john smith";
      NSRegularExpression *r = [NSRegularExpression regularExpressionWithPattern:@"(\\w+) (\\w+)" options:0 error:NULL];
      EQ([r stringByReplacingMatchesInString:s options:0 range:whole(s) withTemplate:@"$2, $1 \\$1 $10"], @"smith, john $1 john0"));
    T("regex replace in place", NSMutableString *s = [NSMutableString stringWithString:@"a1b22"];
      NSUInteger n = [[NSRegularExpression regularExpressionWithPattern:@"\\d+" options:0 error:NULL] replaceMatchesInString:s options:0 range:whole(s) withTemplate:@"<$0>"];
      n == 2 && EQ(s, @"a<1>b<22>"));
    T("regex escapes", EQ(all([NSRegularExpression escapedPatternForString:@"1+1=(2)"], 0, @"so 1+1=(2)"), @"1+1=(2)") &&
                           EQ([NSRegularExpression escapedTemplateForString:@"$1\\"], @"\\$1\\\\"));
    T("regex copy and equality", NSRegularExpression *r = [NSRegularExpression regularExpressionWithPattern:@"a" options:1 error:NULL];
      [[[r copy] autorelease] isEqual:r] && [r isEqual:[NSRegularExpression regularExpressionWithPattern:@"a" options:1 error:NULL]] &&
      ![r isEqual:[NSRegularExpression regularExpressionWithPattern:@"a" options:0 error:NULL]]);
    T("regex archive", NSRegularExpression *r = [NSRegularExpression regularExpressionWithPattern:@"a+" options:1 error:NULL];
      [[NSKeyedUnarchiver unarchiveObjectWithData:[NSKeyedArchiver archivedDataWithRootObject:r]] isEqual:r]);
    T("regex range checked", BOOL raised = NO; @try {
        [[NSRegularExpression regularExpressionWithPattern:@"a" options:0 error:NULL] matchesInString:@"a" options:0 range:NSMakeRange(0, 5)];
    } @catch (NSException *e) { raised = [[e name] isEqual:NSRangeException]; } raised);
    T("predicate MATCHES", [[NSPredicate predicateWithFormat:@"SELF MATCHES '\\\\d{3}(-\\\\d+)?'"] evaluateWithObject:@"123-45"] &&
                               ![[NSPredicate predicateWithFormat:@"SELF MATCHES '\\\\d{3}'"] evaluateWithObject:@"1234"]);
    T("checking result offset", NSTextCheckingResult *m = [NSTextCheckingResult linkCheckingResultWithRange:NSMakeRange(3, 4) URL:[NSURL URLWithString:@"a:b"]];
      NSEqualRanges([[m resultByAdjustingRangesWithOffset:2] range], NSMakeRange(5, 4)) && [[m resultByAdjustingRangesWithOffset:-3] URL] != nil && ![m date]);

    T("detector links", NSString *s = @"See https://example.org/a_(b)?q=1. Or www.example.com, mail me@example.net (http://x.org/y).";
      NSArray *found = detect(NSTextCheckingTypeLink, s);
      EQ([[found valueForKey:@"URL"] valueForKey:@"absoluteString"],
         (@[ @"https://example.org/a_(b)?q=1", @"http://www.example.com", @"mailto:me@example.net", @"http://x.org/y" ])));
    T("detector no false links", [detect(NSTextCheckingTypeLink, @"open readme.txt, a.out or 3.14 and e.g. this") count] == 0);
    T("detector phones", NSString *s = @"Call 555-123-4567 or +49 30 1234567, order 12345, 2026-12-22";
      EQ([detect(NSTextCheckingTypePhoneNumber, s) valueForKey:@"phoneNumber"], (@[ @"555-123-4567", @"+49 30 1234567" ])));
    T("detector dates", NSString *s = @"due 2026-12-22 14:30, then March 5, 2027 at 3pm and 7 July 2027.";
      NSArray *found = detect(NSTextCheckingTypeDate, s);
      NSDateFormatter *f = [[[NSDateFormatter alloc] init] autorelease];
      [f setLocale:[[[NSLocale alloc] initWithLocaleIdentifier:@"en_US_POSIX"] autorelease]];
      [f setDateFormat:@"yyyy-MM-dd HH:mm"];
      NSMutableArray *got = [NSMutableArray array];
      for (NSTextCheckingResult *m in found)
          [got addObject:[f stringFromDate:[m date]]];
      EQ(got, (@[ @"2026-12-22 14:30", @"2027-03-05 15:00", @"2027-07-07 12:00" ])));
    T("detector zone", NSTextCheckingResult *m = [detect(NSTextCheckingTypeDate, @"at 2026-01-02T03:04:05Z") lastObject];
      [[m timeZone] secondsFromGMT] == 0 && [[m date] timeIntervalSince1970] == 1767323045);
    T("detector no false dates", [detect(NSTextCheckingTypeDate, @"version 2026-13-45, 99/99/2020, room 5") count] == 0);
    T("detector address", NSTextCheckingResult *m = [detect(NSTextCheckingTypeAddress, @"Ship to 1 Main Street, Springfield, IL 62701 today") lastObject];
      EQ([[m addressComponents] objectForKey:NSTextCheckingCityKey], @"Springfield") && EQ([[m addressComponents] objectForKey:NSTextCheckingZIPKey], @"62701") &&
      EQ([[m addressComponents] objectForKey:NSTextCheckingStreetKey], @"1 Main Street"));
    T("detector flight", NSTextCheckingResult *m = [detect(NSTextCheckingTypeTransitInformation, @"on flight UA 123 to") lastObject];
      EQ([[m components] objectForKey:NSTextCheckingFlightKey], @"123") && EQ([[m components] objectForKey:NSTextCheckingAirlineKey], @"UA"));
    T("detector types and errors", NSError *e = nil;
      ![NSDataDetector dataDetectorWithTypes:NSTextCheckingTypeSpelling error:&e] && e != nil &&
      [[NSDataDetector dataDetectorWithTypes:NSTextCheckingTypeLink error:NULL] checkingTypes] == NSTextCheckingTypeLink);
    T("detector range and stop", __block int n = 0; NSString *s = @"http://a.com http://b.com http://c.com";
      [[NSDataDetector dataDetectorWithTypes:NSTextCheckingTypeLink error:NULL]
          enumerateMatchesInString:s options:0 range:NSMakeRange(13, [s length] - 13)
                        usingBlock:^(NSTextCheckingResult *m, NSMatchingFlags f, BOOL *stop) { n++; *stop = YES; }];
      n == 1);
}
static NSStringEncoding guess(NSString *text, NSStringEncoding in, NSDictionary *options, NSString **out, BOOL *lossy) {
    return [NSString stringEncodingForData:[text dataUsingEncoding:in] encodingOptions:options convertedString:out usedLossyConversion:lossy];
}
static void encodings(void) {
    NSString *ja = @"\u65e5\u672c\u8a9e\u306e\u6587\u7ae0\u3092\u66f8\u3044\u3066\u3001\u6587\u5b57\u30b3\u30fc\u30c9\u3092\u5224\u5b9a\u3057\u307e\u3059\u3002";
    NSString *ru = @"\u042d\u0442\u043e \u043e\u0431\u044b\u0447\u043d\u044b\u0439 \u0440\u0443\u0441\u0441\u043a\u0438\u0439 \u0442\u0435\u043a\u0441\u0442 \u0434\u043b\u044f \u043f\u0440\u043e\u0432\u0435\u0440\u043a\u0438 \u043a\u043e\u0434\u0438\u0440\u043e\u0432\u043a\u0438.";
    T("encoding utf8", NSString *s = nil; BOOL lossy = YES; guess(ja, NSUTF8StringEncoding, nil, &s, &lossy) == NSUTF8StringEncoding && EQ(s, ja) && !lossy);
    T("encoding utf16 mark", NSString *s = nil; guess(ja, NSUTF16StringEncoding, nil, &s, NULL) != 0 && EQ(s, ja));
    T("encoding shift jis", NSString *s = nil; guess(ja, NSShiftJISStringEncoding, nil, &s, NULL) == NSShiftJISStringEncoding && EQ(s, ja));
    T("encoding euc", NSString *s = nil; guess(ja, NSJapaneseEUCStringEncoding, nil, &s, NULL) == NSJapaneseEUCStringEncoding && EQ(s, ja));
    T("encoding cyrillic", NSString *s = nil; guess(ru, NSWindowsCP1251StringEncoding, nil, &s, NULL) == NSWindowsCP1251StringEncoding && EQ(s, ru));
    T("encoding only suggested", NSString *s = nil;
      guess(@"caf\u00e9", NSISOLatin1StringEncoding,
            (@{ NSStringEncodingDetectionSuggestedEncodingsKey : @[ @(NSISOLatin1StringEncoding) ], NSStringEncodingDetectionUseOnlySuggestedEncodingsKey : @YES }),
            &s, NULL) == NSISOLatin1StringEncoding && EQ(s, @"caf\u00e9"));
    T("encoding lossy", NSString *s = nil; BOOL lossy = NO;
      NSDictionary *o = @{ NSStringEncodingDetectionSuggestedEncodingsKey : @[ @(NSUTF8StringEncoding) ], NSStringEncodingDetectionUseOnlySuggestedEncodingsKey : @YES,
                           NSStringEncodingDetectionLossySubstitutionKey : @"?" };
      NSStringEncoding e = [NSString stringEncodingForData:[NSData dataWithBytes:"ab\xff" "c\xc3\xa9" length:6] encodingOptions:o convertedString:&s usedLossyConversion:&lossy];
      e == NSUTF8StringEncoding && lossy && EQ(s, @"ab?c\u00e9"));
    T("encoding not lossy", NSString *s = @"x";
      NSDictionary *o = @{ NSStringEncodingDetectionSuggestedEncodingsKey : @[ @(NSUTF8StringEncoding) ], NSStringEncodingDetectionUseOnlySuggestedEncodingsKey : @YES,
                           NSStringEncodingDetectionAllowLossyKey : @NO };
      [NSString stringEncodingForData:[NSData dataWithBytes:"ab\xff" length:3] encodingOptions:o convertedString:&s usedLossyConversion:NULL] == 0 && s == nil);
}
static NSString *took(NSDateComponentsFormatter *f, NSDateComponentsFormatterUnitsStyle style, double seconds) {
    [f setUnitsStyle:style];
    return [f stringFromTimeInterval:seconds];
}
static void formatters(void) {
    NSLocale *us = [[[NSLocale alloc] initWithLocaleIdentifier:@"en_US"] autorelease], *de = [[[NSLocale alloc] initWithLocaleIdentifier:@"de_DE"] autorelease];
    NSCalendar *c = [[[NSCalendar alloc] initWithCalendarIdentifier:NSCalendarIdentifierGregorian] autorelease];
    NSDateComponentsFormatter *f = [[[NSDateComponentsFormatter alloc] init] autorelease];
    NSDateComponents *long_ = [[[NSDateComponents alloc] init] autorelease];
    [c setLocale:us];
    [f setCalendar:c];
    [long_ setYear:3], [long_ setMonth:9], [long_ setDay:26], [long_ setHour:19], [long_ setSecond:17];
    // the texts Apple's documentation gives for each style
#define STYLE(name, style, text) T(name, [f setUnitsStyle:NSDateComponentsFormatterUnitsStyle##style]; EQ([f stringFromDateComponents:long_], text))
    STYLE("components abbreviated", Abbreviated, @"3y 9mo 26d 19h 17s");
    STYLE("components short", Short, @"3 yrs, 9 mths, 26 days, 19 hr, 17 sec");
    STYLE("components full", Full, @"3 years, 9 months, 26 days, 19 hours, 17 seconds");
    STYLE("components spelled", SpellOut, @"three years, nine months, twenty-six days, nineteen hours, seventeen seconds");
    STYLE("components brief", Brief, @"3yrs 9mths 26days 19hr 17sec");
    [f setAllowedUnits:NSCalendarUnitHour | NSCalendarUnitMinute | NSCalendarUnitSecond];
    T("components positional", EQ(took(f, 0, 4200), @"1:10:00") && EQ(took(f, 0, 3610), @"1:00:10") && EQ(took(f, 0, 65), @"1:05"));
    T("components units limited", EQ(took(f, 1, 90000), @"25h"));
    T("components maximum", [f setMaximumUnitCount:2]; NSString *s = took(f, 1, 4230); [f setMaximumUnitCount:0]; EQ(s, @"1h 11m") || EQ(s, @"1h 10m"));
    T("components maximum rounds up", [f setMaximumUnitCount:1]; NSString *s = took(f, 1, 3599); [f setMaximumUnitCount:0]; EQ(s, @"1h"));
    T("components phrases", [f setIncludesTimeRemainingPhrase:YES]; NSString *s = took(f, 3, 1800); [f setIncludesApproximationPhrase:YES];
      NSString *t = took(f, 3, 1800); [f setIncludesTimeRemainingPhrase:NO]; [f setIncludesApproximationPhrase:NO];
      EQ(s, @"30 minutes remaining") && EQ(t, @"About 30 minutes remaining"));
    T("components collapse", [f setAllowedUnits:NSCalendarUnitMinute | NSCalendarUnitSecond]; NSString *a = took(f, 1, 63); [f setCollapsesLargestUnit:YES];
      NSString *b = took(f, 1, 63); [f setCollapsesLargestUnit:NO]; EQ(a, @"1m 3s") && EQ(b, @"63s"));
    T("components fraction", [f setAllowedUnits:NSCalendarUnitHour]; [f setAllowsFractionalUnits:YES]; NSString *s = took(f, 1, 5400); [f setAllowsFractionalUnits:NO];
      EQ(s, @"1.5h"));
    [f setAllowedUnits:NSCalendarUnitDay | NSCalendarUnitHour | NSCalendarUnitMinute | NSCalendarUnitSecond];
#define ZERO(name, behavior, seconds, text)                                                                            \
    T(name, [f setZeroFormattingBehavior:NSDateComponentsFormatterZeroFormattingBehavior##behavior]; EQ(took(f, 1, seconds), text))
    ZERO("zero default", Default, 3610, @"1h 10s");
    ZERO("zero drop leading", DropLeading, 600, @"10m 0s");
    ZERO("zero drop middle", DropMiddle, 3605, @"0d 1h 5s");
    ZERO("zero drop trailing", DropTrailing, 3600, @"0d 1h");
    ZERO("zero drop all", DropAll, 3600, @"1h");
    ZERO("zero pad", Pad, 3600, @"0d 1h 0m 0s");
    T("zero pad positional", EQ(took(f, 0, 3600), @"0d 1:00:00"));
    T("components of nothing", [f setZeroFormattingBehavior:NSDateComponentsFormatterZeroFormattingBehaviorDefault]; EQ(took(f, 1, 0), @"0s"));
    T("components negative", EQ(took(f, 1, -70), @"-1m 10s"));
    T("components bad unit raises", BOOL raised = NO; @try { [f setAllowedUnits:NSCalendarUnitEra]; } @catch (NSException *e) { raised = YES; } raised);
    T("components German", [c setLocale:de]; [f setCalendar:c]; NSString *s = took(f, 3, 7200); [c setLocale:us]; EQ(s, @"2 Stunden"));

    NSMeasurementFormatter *m = [[[NSMeasurementFormatter alloc] init] autorelease];
    NSMeasurement *(^of)(double, NSUnit *) = ^(double v, NSUnit *u) { return [[[NSMeasurement alloc] initWithDoubleValue:v unit:u] autorelease]; };
    [m setLocale:us];
    T("measurement default style", [m unitStyle] == NSFormattingUnitStyleMedium);
    T("measurement preferred unit", EQ([m stringFromMeasurement:of(5, [NSUnitLength kilometers])], @"3.107 mi"));
    [m setUnitOptions:NSMeasurementFormatterUnitOptionsProvidedUnit];
    T("measurement provided unit", EQ([m stringFromMeasurement:of(5, [NSUnitLength kilometers])], @"5 km"));
    T("measurement long", [m setUnitStyle:NSFormattingUnitStyleLong]; EQ([m stringFromMeasurement:of(1, [NSUnitLength kilometers])], @"1 kilometer") &&
      EQ([m stringFromMeasurement:of(1234.5, [NSUnitMass grams])], @"1,234.5 grams") && EQ([m stringFromUnit:[NSUnitLength kilometers]], @"kilometers"));
    T("measurement digits", [m setUnitStyle:NSFormattingUnitStyleMedium]; [[m numberFormatter] setMaximumFractionDigits:0]; NSString *s = [m stringFromMeasurement:of(2.6, [NSUnitLength meters])];
      [m setNumberFormatter:nil]; EQ(s, @"3 m"));
    T("measurement without unit", [m setUnitOptions:NSMeasurementFormatterUnitOptionsProvidedUnit | NSMeasurementFormatterUnitOptionsTemperatureWithoutUnit];
      EQ([m stringFromMeasurement:of(72, [NSUnitTemperature fahrenheit])], @"72\u00b0"));
    T("measurement natural scale", [m setUnitOptions:NSMeasurementFormatterUnitOptionsNaturalScale]; [m setLocale:de]; [m setUnitStyle:NSFormattingUnitStyleLong];
      EQ([m stringFromMeasurement:of(12000, [NSUnitLength meters])], @"12 Kilometer"));
    T("measurement own unit", [m setLocale:us]; EQ([m stringFromMeasurement:of(3, [[[NSUnit alloc] initWithSymbol:@"zorks"] autorelease])], @"3 zorks"));

    NSListFormatter *l = [[[NSListFormatter alloc] init] autorelease];
    T("list", [l setLocale:us]; EQ([l stringFromItems:(@[ @"a", @"b", @"c" ])], @"a, b, and c") && EQ([l stringFromItems:(@[ @"a", @"b" ])], @"a and b") &&
      EQ([l stringFromItems:@[ @"a" ]], @"a") && EQ([l stringFromItems:@[]], @""));
    T("list German", [l setLocale:de]; EQ([l stringForObjectValue:(@[ @"a", @"b", @"c" ])], @"a, b und c") && ![l stringForObjectValue:@"a"]);
    T("list item formatter", [l setLocale:us]; NSNumberFormatter *n = [[[NSNumberFormatter alloc] init] autorelease]; [n setMinimumFractionDigits:1]; [n setLocale:us];
      [l setItemFormatter:n]; EQ([l stringFromItems:(@[ @1, @2 ])], @"1.0 and 2.0") || EQ([l stringFromItems:(@[ @1, @2 ])], @"1 and 2.0"));

    NSDateIntervalFormatter *d = [[[NSDateIntervalFormatter alloc] init] autorelease];
    [d setLocale:us], [d setTimeZone:[NSTimeZone timeZoneForSecondsFromGMT:0]];
    [d setDateStyle:NSDateIntervalFormatterMediumStyle], [d setTimeStyle:NSDateIntervalFormatterNoStyle];
    T("date interval", NSString *s = [d stringFromDate:[NSDate dateWithTimeIntervalSince1970:0] toDate:[NSDate dateWithTimeIntervalSince1970:4 * 86400]];
      printf("  interval <%s>\n", [s UTF8String]); [s hasPrefix:@"Jan 1"] && [s hasSuffix:@"5, 1970"]);
    T("date interval template", [d setDateTemplate:@"yMMMM"];
      NSString *s = [d stringFromDateInterval:[[[NSDateInterval alloc] initWithStartDate:[NSDate dateWithTimeIntervalSince1970:0] duration:40 * 86400] autorelease]];
      printf("  interval <%s>\n", [s UTF8String]); [s hasPrefix:@"January"] && [s hasSuffix:@"February 1970"]);
}
@protocol Small
- (id)me;
- (int)twice:(int)n;
@end
@interface Big : NSObject <Small>
- (int)secret;
@end
@implementation Big
- (id)me { return self; }
- (int)twice:(int)n { return 2 * n; }
- (int)secret { return 7; }
@end
static NSRect R(double x, double y, double w, double h) { return NSMakeRect(x, y, w, h); }
@interface Indexed : NSObject {
@public
    NSMutableArray *things;
    int inserts, removes;
}
@property NSArray *plain;
@end
@implementation Indexed
- (NSArray *)things { return [NSArray arrayWithArray:things]; }
- (void)insertObject:(id)object inThingsAtIndex:(NSUInteger)index { inserts++; [things insertObject:object atIndex:index]; }
- (void)removeThingsAtIndexes:(NSIndexSet *)indexes { removes++; [things removeObjectsAtIndexes:indexes]; }
@end

static int distributedHits;
static BOOL distributedOnMain;
@interface DistributedWatcher : NSObject
@end
@implementation DistributedWatcher
- (void)heard:(NSNotification *)note { distributedHits++; distributedOnMain = [NSThread isMainThread]; }
@end

// objects are compared as strings, and the main thread delivers
static void distributed(void) {
    NSDistributedNotificationCenter *center = [NSDistributedNotificationCenter defaultCenter];
    DistributedWatcher *watcher = [[[DistributedWatcher alloc] init] autorelease];
    NSMutableString *object = [NSMutableString stringWithString:@"org.puredarwin.test-object"];

    __block int blockHits = 0;
    id token = [center addObserverForName:@"PDTestNote" object:object queue:nil usingBlock:^(NSNotification *note) { blockHits++; }];
    [center addObserver:watcher selector:@selector(heard:) name:@"PDTestNote" object:object];
    [center postNotificationName:@"PDTestNote" object:@"org.puredarwin.test-object" userInfo:nil deliverImmediately:YES];
    [center postNotificationName:@"PDTestNote" object:@"another" userInfo:nil deliverImmediately:YES];
    spin(1);
    T("distributed object by value", distributedHits == 1);
    T("distributed block object by value", blockHits == 1);
    [center removeObserver:token];
    T("distributed on the main thread", distributedOnMain);
    [center removeObserver:watcher name:@"PDTestNote" object:@"org.puredarwin.test-object"];
    [center postNotificationName:@"PDTestNote" object:object userInfo:nil deliverImmediately:YES];
    spin(0.5);
    T("distributed observer removed", distributedHits == 1);
}

// collections CF code made hold the same objects under other callbacks
static void mixed_collections(void) {
    const void *key = @"k", *value = @"v";
    NSArray *array = (NSArray *)CFArrayCreate(NULL, &value, 1, &kCFTypeArrayCallBacks);
    NSDictionary *dictionary = (NSDictionary *)CFDictionaryCreate(NULL, &key, &value, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    NSSet *set = (NSSet *)CFSetCreate(NULL, &value, 1, &kCFTypeSetCallBacks);

    T("mixed arrays", [array isEqual:@[ @"v" ]] && [@[ @"v" ] isEqual:array] && ![array isEqual:@[ @"w" ]]);
    T("mixed dictionaries", [dictionary isEqual:@{ @"k" : @"v" }] && [@{ @"k" : @"v" } isEqual:dictionary] && ![dictionary isEqual:@{ @"k" : @"w" }]);
    T("mixed sets", [set isEqual:[NSSet setWithObject:@"v"]] && [[NSSet setWithObject:@"v"] isEqual:set] && ![set isEqual:[NSSet set]]);
    T("mixed hashes", [array hash] == [@[ @"v" ] hash] && [dictionary hash] == [@{ @"k" : @"v" } hash] && [set hash] == [[NSSet setWithObject:@"v"] hash]);
    [array release];
    [dictionary release];
    [set release];
}

@interface Validated : NSObject {
    NSString *_name;
    id _child;
}
@property(retain) id child;
@end
@implementation Validated
@synthesize child = _child;
- (BOOL)validateName:(id *)value error:(NSError **)error {
    if (*value == nil) {
        if (error)
            *error = [NSError errorWithDomain:@"Validated" code:7 userInfo:nil];
        return NO;
    }
    *value = [*value uppercaseString];
    return YES;
}
@end

static void validation(void) {
    Validated *object = [[Validated new] autorelease], *child = [[Validated new] autorelease];
    __block id value = @"abc";
    NSError *error = nil;

    object.child = child;
    T("validate changes the value", [object validateValue:&value forKey:@"name" error:NULL] && [value isEqual:@"ABC"]);
    T("validate refuses", ({ id none = nil; ![object validateValue:&none forKey:@"name" error:&error] && [error code] == 7; }));
    T("validate without a method", ({ id any = @1; [object validateValue:&any forKey:@"other" error:NULL] && [any isEqual:@1]; }));
    T("validate a key path", ({ id text = @"x"; [object validateValue:&text forKeyPath:@"child.name" error:NULL] && [text isEqual:@"X"]; }));
}

// a property list's collections against made ones, both ways round
static void parsed_collections(void) {
    NSData *xml = [@"<plist version=\"1.0\"><dict><key>a</key><array><string>x</string><integer>1</integer><dict><key>k</key><true/></dict></array></dict></plist>" dataUsingEncoding:NSUTF8StringEncoding];
    NSDictionary *parsed = [NSPropertyListSerialization propertyListWithData:xml options:0 format:NULL error:NULL];
    NSDictionary *made = @{ @"a" : @[ @"x", @1, @{ @"k" : @YES } ] };
    NSDictionary *mutable = [NSPropertyListSerialization propertyListWithData:xml options:NSPropertyListMutableContainers format:NULL error:NULL];

    T("parsed array", [parsed[@"a"] isEqual:made[@"a"]] && [made[@"a"] isEqual:parsed[@"a"]] && [parsed[@"a"] hash] == [made[@"a"] hash]);
    T("parsed dictionary", [parsed isEqual:made] && [made isEqual:parsed] && [parsed hash] == [made hash]);
    T("parsed mutable", [mutable isEqual:made] && [made isEqual:mutable] && [parsed isEqual:mutable]);
    T("parsed in a set", [[NSSet setWithObject:parsed[@"a"]] containsObject:made[@"a"]] && [[NSSet setWithObject:made[@"a"]] isEqual:[NSSet setWithObject:parsed[@"a"]]]);
}

static BOOL outOfRange(void (^body)(void)) {
    @try {
        body();
    } @catch (NSException *e) {
        return [[e name] isEqual:NSRangeException];
    }
    return NO;
}
#define RAISES(name, ...) T(name, outOfRange(^{ (void)(__VA_ARGS__); }))

// each index and range past the end raises NSRangeException and leaves the object as it was
static void range_checks(void) {
    NSArray *array = [NSArray arrayWithObjects:@"a", @"b", nil];
    NSMutableArray *list = [NSMutableArray arrayWithObjects:@"a", @"b", nil];
    NSString *text = [NSString stringWithFormat:@"%@ and more text", @"abc"], *literal = @"abc", *wide = @"a\u00e9\u4e00", *tiny = [NSString stringWithFormat:@"%c%c", 'a', 'b'];
    NSMutableString *buffer = [NSMutableString stringWithString:@"abc"];
    NSData *data = [NSData dataWithBytes:"abcd" length:4];
    NSMutableData *bytes = [NSMutableData dataWithBytes:"abcd" length:4];
    NSMutableAttributedString *rich = [[[NSMutableAttributedString alloc] initWithString:@"abc"] autorelease];
    id objects[4];
    id *into = objects;
    unichar units[8];
    unichar *chars = units;
    NSUInteger huge = NSUIntegerMax;

    RAISES("array index", [array objectAtIndex:2]);
    RAISES("array index -1", [array objectAtIndex:huge]);
    RAISES("empty array", [[NSArray array] objectAtIndex:0]);
    RAISES("array subscript", array[5]);
    RAISES("array range", [array subarrayWithRange:NSMakeRange(1, 2)]);
    RAISES("array range overflow", [array subarrayWithRange:NSMakeRange(1, huge)]);
    RAISES("array objects", [array getObjects:into range:NSMakeRange(1, 2)]);
    RAISES("array at indexes", [array objectsAtIndexes:[NSIndexSet indexSetWithIndex:9]]);
    RAISES("list index", [list objectAtIndex:2]);
    RAISES("list insert", [list insertObject:@"x" atIndex:3]);
    RAISES("list remove", [list removeObjectAtIndex:2]);
    RAISES("list replace", [list replaceObjectAtIndex:2 withObject:@"x"]);
    RAISES("list subscript", list[3] = @"x");
    RAISES("list remove range", [list removeObjectsInRange:NSMakeRange(1, 2)]);
    RAISES("list replace range", [list replaceObjectsInRange:NSMakeRange(3, 0) withObjectsFromArray:array]);
    RAISES("list exchange", [list exchangeObjectAtIndex:0 withObjectAtIndex:2]);
    T("list remove last of none", ({ [[NSMutableArray array] removeLastObject]; YES; }));
    T("list replace with nil", ({ BOOL raised = NO; id none = nil; @try { [list replaceObjectAtIndex:0 withObject:none]; } @catch (NSException *e) { raised = [[e name] isEqual:NSInvalidArgumentException]; } raised; }));
    T("list insert at the end", ({ [list insertObject:@"c" atIndex:2]; [list removeObjectAtIndex:2]; [list isEqual:array]; }));

    for (NSString *string in @[ text, literal, wide, tiny, buffer ]) {
        NSUInteger length = [string length];
        RAISES("string character", [string characterAtIndex:length]);
        RAISES("string characters", [string getCharacters:chars range:NSMakeRange(length, 1)]);
        RAISES("string from", [string substringFromIndex:length + 1]);
        RAISES("string to", [string substringToIndex:length + 1]);
        RAISES("string range", [string substringWithRange:NSMakeRange(1, length)]);
        RAISES("string range overflow", [string substringWithRange:NSMakeRange(1, huge)]);
        T("string ends", [[string substringFromIndex:length] isEqual:@""] && [[string substringToIndex:length] isEqual:string]);
    }
    RAISES("buffer insert", [buffer insertString:@"x" atIndex:4]);
    RAISES("buffer delete", [buffer deleteCharactersInRange:NSMakeRange(2, 2)]);
    RAISES("buffer replace", [buffer replaceCharactersInRange:NSMakeRange(4, 0) withString:@"x"]);
    RAISES("buffer replace all", [buffer replaceOccurrencesOfString:@"a" withString:@"x" options:0 range:NSMakeRange(0, 4)]);
    T("buffer unchanged", [buffer isEqual:@"abc"]);

    RAISES("data range", [data subdataWithRange:NSMakeRange(2, 3)]);
    RAISES("data range overflow", [data subdataWithRange:NSMakeRange(2, huge)]);
    RAISES("data bytes", [data getBytes:chars range:NSMakeRange(4, 1)]);
    T("data end", [[data subdataWithRange:NSMakeRange(4, 0)] length] == 0 && [[data subdataWithRange:NSMakeRange(1, 2)] isEqual:[NSData dataWithBytes:"bc" length:2]]);
    T("data of nothing", [[[NSData data] subdataWithRange:NSMakeRange(0, 0)] length] == 0);
    RAISES("data replace", [bytes replaceBytesInRange:NSMakeRange(5, 0) withBytes:"x" length:1]);
    RAISES("data reset", [bytes resetBytesInRange:NSMakeRange(5, 1)]);
    T("data replaces past the end", ({ NSMutableData *d = [NSMutableData dataWithBytes:"abcd" length:4]; [d replaceBytesInRange:NSMakeRange(3, 2) withBytes:"xy"]; [d isEqual:[NSData dataWithBytes:"abcxy" length:5]]; }));
    T("data resets past the end", ({ NSMutableData *d = [NSMutableData dataWithBytes:"abcd" length:4]; [d resetBytesInRange:NSMakeRange(3, 3)]; [d isEqual:[NSData dataWithBytes:"abc\0\0\0" length:6]]; }));
    T("data grows", ({ [bytes replaceBytesInRange:NSMakeRange(4, 0) withBytes:"e" length:1]; [bytes isEqual:[NSData dataWithBytes:"abcde" length:5]]; }));

    RAISES("rich substring", [rich attributedSubstringFromRange:NSMakeRange(2, 2)]);
    RAISES("rich attributes", [rich attributesAtIndex:3 effectiveRange:NULL]);
    RAISES("rich replace", [rich replaceCharactersInRange:NSMakeRange(2, 2) withString:@"x"]);
    RAISES("rich delete", [rich deleteCharactersInRange:NSMakeRange(4, 0)]);
    RAISES("rich set", [rich setAttributes:@{} range:NSMakeRange(2, 2)]);
    T("thread sleeps until", ({ NSDate *start = [NSDate date]; [NSThread sleepUntilDate:[start dateByAddingTimeInterval:0.3]]; [[NSDate date] timeIntervalSinceDate:start] >= 0.29; }));
}

@interface Plural : NSObject {
@public
    NSMutableArray *things;
}
@end
@implementation Plural
- (NSArray *)things { return things; }
- (void)insertThings:(NSArray *)list atIndexes:(NSIndexSet *)indexes { [things insertObjects:list atIndexes:indexes]; }
- (void)removeThingsAtIndexes:(NSIndexSet *)indexes { [things removeObjectsAtIndexes:indexes]; }
- (void)replaceThingsAtIndexes:(NSIndexSet *)indexes withThings:(NSArray *)list { [things replaceObjectsAtIndexes:indexes withObjects:list]; }
@end

@interface PluralWatcher : NSObject {
@public
    NSMutableArray *seen;
}
@end
@implementation PluralWatcher
- (void)observeValueForKeyPath:(NSString *)path ofObject:(id)object change:(NSDictionary *)change context:(void *)context {
    [seen addObject:[NSString stringWithFormat:@"%@:%lu", [change objectForKey:NSKeyValueChangeKindKey],
                                               (unsigned long)[[change objectForKey:NSKeyValueChangeIndexesKey] count]]];
}
@end

// observers hear of what the accessors for several objects change
static void plural_accessors(void) {
    Plural *object = [[[Plural alloc] init] autorelease];
    PluralWatcher *watcher = [[[PluralWatcher alloc] init] autorelease];

    object->things = [NSMutableArray array];
    watcher->seen = [NSMutableArray array];
    [object addObserver:watcher forKeyPath:@"things" options:0 context:NULL];
    NSMutableArray *proxy = [object mutableArrayValueForKey:@"things"];
    [proxy addObject:@"a"];
    [object insertThings:@[ @"b", @"c" ] atIndexes:[NSIndexSet indexSetWithIndexesInRange:NSMakeRange(1, 2)]];
    [proxy replaceObjectAtIndex:0 withObject:@"z"];
    [proxy removeAllObjects];
    T("plural accessors notify", EQ(watcher->seen, (@[ @"2:1", @"2:2", @"4:1", @"3:3" ])) && [object->things count] == 0);
    [object removeObserver:watcher forKeyPath:@"things"];
}

// the array proxy goes through the indexed accessors of an object that has them
static void array_accessors(void) {
    Indexed *object = [[[Indexed alloc] init] autorelease];
    object->things = [NSMutableArray array];
    NSMutableArray *proxy = [object mutableArrayValueForKey:@"things"];
    [proxy addObject:@"a"];
    [proxy addObject:@"c"];
    [proxy insertObject:@"b" atIndex:1];
    T("array proxy inserts", [object->things isEqual:(@[ @"a", @"b", @"c" ])] && object->inserts == 3);
    [proxy replaceObjectAtIndex:0 withObject:@"z"];
    T("array proxy replaces", [[object->things firstObject] isEqual:@"z"] && object->inserts == 4 && object->removes == 1);
    [proxy removeLastObject];
    T("array proxy removes last", [proxy count] == 2 && object->removes == 2);
    [proxy removeAllObjects];
    T("array proxy removes all", [object->things count] == 0 && object->removes == 3);
    [[object mutableArrayValueForKey:@"plain"] addObject:@"x"];
    T("array proxy without accessors", [object.plain isEqual:@[ @"x" ]]);
}

static void extras(void) {
    T("protocol checker forwards", id p = [NSProtocolChecker protocolCheckerWithTarget:[[Big new] autorelease] protocol:@protocol(Small)];
      [p twice:4] == 8 && [p me] == p && [p conformsToProtocol:@protocol(Small)] && [p respondsToSelector:@selector(twice:)] && ![p respondsToSelector:@selector(secret)]);
    T("protocol checker refuses", id p = [NSProtocolChecker protocolCheckerWithTarget:[[Big new] autorelease] protocol:@protocol(Small)]; BOOL raised = NO;
      @try { [p secret]; } @catch (NSException *e) { raised = [[e name] isEqual:NSInvalidArgumentException]; } raised);
    T("integral rect options", NSRect r = R(1.3, 2.6, 4.5, 5.2);
      NSEqualRects(NSIntegralRectWithOptions(r, NSAlignAllEdgesInward), R(2, 3, 3, 4)) && NSEqualRects(NSIntegralRectWithOptions(r, NSAlignAllEdgesOutward), R(1, 2, 5, 6)) &&
      NSEqualRects(NSIntegralRectWithOptions(r, NSAlignAllEdgesNearest), R(1, 3, 5, 5)) &&
      NSEqualRects(NSIntegralRectWithOptions(r, NSAlignMinXNearest | NSAlignMinYNearest | NSAlignWidthOutward | NSAlignHeightOutward), R(1, 3, 5, 6)));
    T("integral rect half when flipped", NSEqualRects(NSIntegralRectWithOptions(R(0, 0.5, 1, 1), NSAlignAllEdgesNearest), R(0, 1, 1, 1)) &&
      NSEqualRects(NSIntegralRectWithOptions(R(0, 0.5, 1, 1), NSAlignAllEdgesNearest | NSAlignRectFlipped), R(0, 0, 1, 1)));
    T("integral rect needs two", BOOL raised = NO; @try { NSIntegralRectWithOptions(R(0, 0, 1, 1), NSAlignMinXInward); } @catch (NSException *e) { raised = YES; } raised);
    T("unarchive transformer", NSValueTransformer *t = [NSValueTransformer valueTransformerForName:NSKeyedUnarchiveFromDataTransformerName];
      NSData *d = [t reverseTransformedValue:@[ @1 ]]; [d isKindOfClass:[NSData class]] && EQ([t transformedValue:d], @[ @1 ]) && ![t transformedValue:nil]);
    T("foundation version", NSFoundationVersionNumber > 1000);
    T("volume values", NSURL *u = [NSURL fileURLWithPath:@"/usr/lib"];
      NSDictionary *v = [u resourceValuesForKeys:@[ NSURLVolumeNameKey, NSURLVolumeLocalizedNameKey, NSURLVolumeIsReadOnlyKey, NSURLVolumeIsLocalKey, NSURLVolumeURLKey, NSURLVolumeIsRootFileSystemKey ] error:NULL];
      printf("  %s\n", [[v description] UTF8String]);
      [[v objectForKey:NSURLVolumeNameKey] length] > 0 && EQ([v objectForKey:NSURLVolumeIsReadOnlyKey], @NO) && EQ([v objectForKey:NSURLVolumeIsLocalKey], @YES) &&
      EQ([[v objectForKey:NSURLVolumeURLKey] path], @"/") && EQ([v objectForKey:NSURLVolumeIsRootFileSystemKey], @YES));
    T("is volume", id a = nil; id b = nil; id c = nil; [[NSURL fileURLWithPath:@"/"] getResourceValue:&a forKey:NSURLIsVolumeKey error:NULL];
      [[NSURL fileURLWithPath:@"/dev"] getResourceValue:&b forKey:NSURLIsVolumeKey error:NULL]; [[NSURL fileURLWithPath:@"/usr"] getResourceValue:&c forKey:NSURLIsVolumeKey error:NULL];
      EQ(a, @YES) && EQ(b, @YES) && EQ(c, @NO));
    T("metadata query", NSString *dir = [NSTemporaryDirectory() stringByAppendingPathComponent:[[NSUUID UUID] UUIDString]]; NSFileManager *m = [NSFileManager defaultManager];
      __block int started = 0; __block int finished = 0;
      [m createDirectoryAtPath:[dir stringByAppendingPathComponent:@"in/Some.app/Contents"] withIntermediateDirectories:YES attributes:nil error:NULL];
      [m createDirectoryAtPath:[dir stringByAppendingPathComponent:@".hid"] withIntermediateDirectories:YES attributes:nil error:NULL];
      for (NSString *n in (@[ @"b.txt", @"in/a.TXT", @"in/c.png", @".hid/d.txt", @"in/Some.app/Contents/e.txt" ]))
          [@"hello" writeToFile:[dir stringByAppendingPathComponent:n] atomically:YES encoding:NSUTF8StringEncoding error:NULL];
      NSMetadataQuery *q = [[[NSMetadataQuery alloc] init] autorelease]; BOOL early = [q startQuery];
      [q setPredicate:[NSPredicate predicateWithFormat:@"kMDItemFSName LIKE[c] '*.txt'"]]; [q setSearchScopes:@[ dir ]];
      [q setSortDescriptors:@[ [NSSortDescriptor sortDescriptorWithKey:NSMetadataItemFSNameKey ascending:YES] ]]; [q setValueListAttributes:@[ NSMetadataItemFSSizeKey ]];
      id x = [[NSNotificationCenter defaultCenter] addObserverForName:NSMetadataQueryDidStartGatheringNotification object:q queue:nil usingBlock:^(NSNotification *n) { started++; }];
      id y = [[NSNotificationCenter defaultCenter] addObserverForName:NSMetadataQueryDidFinishGatheringNotification object:q queue:nil usingBlock:^(NSNotification *n) { finished++; }];
      BOOL ok = [q startQuery]; BOOL again = [q startQuery];
      for (int i = 0; i < 100 && !finished; i++)
          spin(0.05);
      [q stopQuery]; [[NSNotificationCenter defaultCenter] removeObserver:x]; [[NSNotificationCenter defaultCenter] removeObserver:y];
      NSArray *names = [[q results] valueForKey:NSMetadataItemFSNameKey]; [m removeItemAtPath:dir error:NULL];
      !early && ok && !again && started == 1 && finished == 1 && EQ(names, (@[ @"a.TXT", @"b.txt" ])) && [q isStopped] && ![q isGathering] &&
      [[[[q valueLists] objectForKey:NSMetadataItemFSSizeKey] lastObject] count] <= 2);
    if (getuid() == 0)
        T("system clock change", __block int hits = 0;
          id x = [[NSNotificationCenter defaultCenter] addObserverForName:NSSystemClockDidChangeNotification object:nil queue:nil usingBlock:^(NSNotification *n) { hits++; }];
          spin(0.2); struct timeval now; gettimeofday(&now, NULL); settimeofday(&now, NULL);
          for (int i = 0; i < 40 && !hits; i++)
              spin(0.05);
          [[NSNotificationCenter defaultCenter] removeObserver:x]; hits > 0);
}
@interface NSUndoManager (DocumentedUndo)
- (void)registerUndoWithTarget:(id)target handler:(void (^)(id target))handler;
- (void)setActionIsDiscardable:(BOOL)discardable;
- (BOOL)undoActionIsDiscardable;
@end

// text that registers how to take each change back
@interface Undoable : NSObject {
@public
    NSMutableString *_text;
    NSUndoManager *_manager;
    NSString *_title;
}
- (void)add:(NSString *)text;
- (void)drop:(NSString *)text;
@end

@implementation Undoable
- (void)add:(NSString *)text {
    [_text appendString:text];
    [_manager registerUndoWithTarget:self selector:@selector(drop:) object:text];
}
- (void)drop:(NSString *)text {
    [_text deleteCharactersInRange:NSMakeRange([_text length] - [text length], [text length])];
    [_manager registerUndoWithTarget:self selector:@selector(add:) object:text];
}
- (NSString *)title { return _title; }
- (void)setTitle:(NSString *)title {
    [_manager registerUndoWithTarget:self selector:@selector(setTitle:) object:_title];
    title = [title copy];
    [_title release];
    _title = title;
}
- (BOOL)is:(NSString *)text { return [_text isEqual:text]; }
@end

@interface NSDateFormatter (NotDeclaredYet)
- (NSArray *)monthSymbols;
- (NSArray *)shortMonthSymbols;
- (void)setShortMonthSymbols:(NSArray *)symbols;
- (NSArray *)veryShortStandaloneWeekdaySymbols;
- (NSArray *)eraSymbols;
- (NSString *)AMSymbol;
- (void)setAMSymbol:(NSString *)symbol;
- (void)setTwoDigitStartDate:(NSDate *)date;
@end

// no methods at all, only instance variables, as Sparkle has them
@interface Bare : NSObject {
@public
    BOOL finished;
    int _count;
    double _isRatio;
    NSRange span;
    id _name;
}
@end
@implementation Bare
@end

@interface NSData (NotDeclaredYet)
- (id)initWithBase64Encoding:(NSString *)string;
- (NSString *)base64Encoding;
@end

static void bare_variables(void) {
    NSData *data = [[[NSData alloc] initWithBase64Encoding:@"aGV\n-sbG8="] autorelease];
    Bare *b = [[Bare new] autorelease];
    NSRange range = NSMakeRange(3, 4), back = { 0, 0 };
    BOOL raised = NO;

    [b setValue:@YES forKey:@"finished"];
    [b setValue:@7 forKey:@"count"];
    [b setValue:@0.5 forKey:@"ratio"];
    [b setValue:[NSValue valueWithBytes:&range objCType:@encode(NSRange)] forKey:@"span"];
    [b setValue:@"n" forKey:@"name"];
    T("sets variables", b->finished && b->_count == 7 && b->_isRatio == 0.5 && b->span.location == 3 && b->span.length == 4 && EQ(b->_name, @"n"));
    [[b valueForKey:@"span"] getValue:&back];
    T("gets variables", [[b valueForKey:@"finished"] boolValue] && [[b valueForKey:@"count"] intValue] == 7 && [[b valueForKey:@"ratio"] doubleValue] == 0.5);
    T("gets structures", back.location == 3 && back.length == 4 && EQ([b valueForKey:@"name"], @"n"));
    @try { [b setValue:nil forKey:@"count"]; } @catch (NSException *e) { raised = EQ([e name], NSInvalidArgumentException); }
    T("older Base64 names", [data length] == 5 && memcmp([data bytes], "hello", 5) == 0 && EQ([data base64Encoding], @"aGVsbG8="));
    T("nil for a number", raised && b->_count == 7);
}

static void date_formatters(void) {
    NSDateFormatter *f = [NSDateFormatter new], *g;
    NSArray *own = [NSArray arrayWithObjects:@"m1", @"m2", @"m3", @"m4", @"m5", @"m6", @"m7", @"m8", @"m9", @"m10", @"m11", @"m12", nil];
    NSDate *day, *found = nil;
    NSRange range = NSMakeRange(3, 10);
    NSError *error = nil;
    NSString *text = nil;

    [f setLocale:[[[NSLocale alloc] initWithLocaleIdentifier:@"en_US_POSIX"] autorelease]];
    [f setTimeZone:[NSTimeZone timeZoneForSecondsFromGMT:0]];
    [f setDateFormat:@"yyyy-MM-dd"];
    day = [f dateFromString:@"2001-03-04"];
    T("month symbols", [[f monthSymbols] count] == 12 && EQ([[f monthSymbols] objectAtIndex:0], @"January") && EQ([[f shortMonthSymbols] objectAtIndex:11], @"Dec"));
    T("other symbols", [[f veryShortStandaloneWeekdaySymbols] count] == 7 && [[f eraSymbols] count] == 2 && EQ([f AMSymbol], @"AM"));
    g = [[f copy] autorelease];
    [g setShortMonthSymbols:own];
    [g setAMSymbol:@"early"];
    [g setDateFormat:@"MMM a"];
    T("own symbols", EQ([g shortMonthSymbols], own) && EQ([g stringFromDate:day], @"m3 early"));
    T("own symbols are copied", EQ([[[g copy] autorelease] stringFromDate:day], @"m3 early"));
    T("a copy is its own", EQ([f dateFormat], @"yyyy-MM-dd") && EQ([[f shortMonthSymbols] objectAtIndex:2], @"Mar") && EQ([f stringFromDate:day], @"2001-03-04"));
    [g setShortMonthSymbols:nil];
    T("symbols of the locale again", EQ([g stringFromDate:day], @"Mar early"));
    [g setDateFormat:@"dd.MM.yy"];
    [g setTwoDigitStartDate:day];
    T("two digits before the start", EQ([f stringFromDate:[g dateFromString:@"03.03.01"]], @"2101-03-03"));
    T("two digits after the start", EQ([f stringFromDate:[g dateFromString:@"05.03.01"]], @"2001-03-05"));
    T("date in a range", [f getObjectValue:&found forString:@"on 2001-03-04, late" range:&range error:&error] && EQ(found, day) && range.location == 3 && range.length == 10);
    T("no date", ![f getObjectValue:&found forString:@"never" range:NULL error:&error] && [error code] == 2048 && EQ([error domain], NSCocoaErrorDomain));
    T("date of a cell", [f getObjectValue:&found forString:@"2001-03-04" errorDescription:&text] && EQ(found, day));
    T("no date of a cell", ![f getObjectValue:&found forString:@"never" errorDescription:&text] && [text length] > 0);
    [f release];
}

// archived as the object and class it names
@interface Swapped : NSObject <NSCoding>
@end
@interface Standin : NSObject <NSCoding> {
@public
    id other;
}
@end
@implementation Swapped
- (id)initWithCoder:(NSCoder *)coder { return [super init]; }
- (void)encodeWithCoder:(NSCoder *)coder { }
@end
@implementation Standin
- (id)initWithCoder:(NSCoder *)coder { return [super init]; }
- (void)encodeWithCoder:(NSCoder *)coder { }
- (Class)classForCoder { return other ? [super classForCoder] : [Swapped class]; }
- (id)replacementObjectForCoder:(NSCoder *)coder { return other ?: self; }
@end

static id through_archive(id object) {
    return [NSKeyedUnarchiver unarchiveObjectWithData:[NSKeyedArchiver archivedDataWithRootObject:object]];
}

// a class whose +initialize registers dependent keys, which runs again for the class made to observe it
@interface DependentKeys : NSObject
@property(nonatomic, copy) NSString *first;
@end
@implementation DependentKeys
+ (void)initialize { [self setKeys:[NSArray arrayWithObject:@"first"] triggerChangeNotificationsForDependentKey:@"whole"]; }
- (NSString *)whole { return _first; }
@end
@interface DependentObserver : NSObject
@end
static int dependent_changes;
@implementation DependentObserver
- (void)observeValueForKeyPath:(NSString *)path ofObject:(id)object change:(NSDictionary *)change context:(void *)context { dependent_changes++; }
@end

// two of these can point at each other
@interface Knot : NSObject <NSCoding> { @public id other, maybe; NSString *name; }
@end
@implementation Knot
- (void)encodeWithCoder:(NSCoder *)coder {
    [coder encodeObject:other forKey:@"other"];
    [(NSKeyedArchiver *)coder encodeConditionalObject:maybe forKey:@"maybe"];
    [coder encodeObject:name forKey:@"name"];
    [coder encodeInt:7 forKey:@"seven"];
}
- (id)initWithCoder:(NSCoder *)coder {
    other = [coder decodeObjectForKey:@"other"];
    maybe = [coder decodeObjectForKey:@"maybe"];
    name = [[coder decodeObjectForKey:@"name"] copy];
    return [coder decodeIntForKey:@"seven"] == 7 ? self : nil;
}
@end
@interface OtherKnot : Knot
@end
@implementation OtherKnot
@end
@interface ArchiverWatch : NSObject <NSKeyedArchiverDelegate> { @public int encoded, finished; }
@end
@implementation ArchiverWatch
- (id)archiver:(NSKeyedArchiver *)archiver willEncodeObject:(id)object { return [object isEqual:@"secret"] ? @"public" : object; }
- (void)archiver:(NSKeyedArchiver *)archiver didEncodeObject:(id)object { encoded++; }
- (void)archiverDidFinish:(NSKeyedArchiver *)archiver { finished++; }
@end

static void archiver_graph(void) {
    Knot *a = [Knot new], *b = [Knot new], *lone = [Knot new];
    a->other = b, b->other = a, a->maybe = lone, b->maybe = a, a->name = @"a", b->name = @"b";
    NSData *data = [NSKeyedArchiver archivedDataWithRootObject:[NSArray arrayWithObjects:a, b, a, nil]];
    NSDictionary *raw = [NSPropertyListSerialization propertyListWithData:data options:0 format:NULL error:NULL];
    T("archive header", EQ([raw objectForKey:@"$archiver"], @"NSKeyedArchiver") && [[raw objectForKey:@"$version"] intValue] == 100000 &&
        EQ([[raw objectForKey:@"$objects"] objectAtIndex:0], @"$null") && [[raw objectForKey:@"$top"] objectForKey:@"root"] != nil);
    NSArray *back = [NSKeyedUnarchiver unarchiveObjectWithData:data];
    Knot *x = [back objectAtIndex:0], *y = [back objectAtIndex:1];
    T("shared objects and cycles", [back count] == 3 && [back objectAtIndex:2] == x && x->other == y && y->other == x && EQ(x->name, @"a") && EQ(y->name, @"b"));
    T("conditional objects", x->maybe == nil && y->maybe == x);

    NSURL *url = [NSURL URLWithString:@"b/c" relativeToURL:[NSURL URLWithString:@"http://example.com/a/"]];
    NSDictionary *values = [NSDictionary dictionaryWithObjectsAndKeys:[NSDate dateWithTimeIntervalSinceReferenceDate:5.5], @"date", [NSSet setWithObjects:@"1", @2, nil], @"set",
        url, @"url", [NSNull null], @"null", [NSData dataWithBytes:"abc" length:3], @"data", @1.25, @"number", @YES, @"yes", nil];
    NSDictionary *got = [NSKeyedUnarchiver unarchiveObjectWithData:[NSKeyedArchiver archivedDataWithRootObject:values]];
    T("archived values", EQ(got, values) && EQ([[got objectForKey:@"url"] absoluteString], @"http://example.com/a/b/c"));

    T("archive files", [NSKeyedArchiver archiveRootObject:values toFile:@"/tmp/fnddoc.archive"] && EQ([NSKeyedUnarchiver unarchiveObjectWithFile:@"/tmp/fnddoc.archive"], values) &&
        [NSKeyedUnarchiver unarchiveObjectWithFile:@"/tmp/fnddoc.none"] == nil);

    ArchiverWatch *watch = [ArchiverWatch new];
    NSMutableData *out = [NSMutableData data];
    NSKeyedArchiver *archiver = [[NSKeyedArchiver alloc] initForWritingWithMutableData:out];
    [archiver setDelegate:watch];
    [archiver setOutputFormat:NSPropertyListXMLFormat_v1_0];
    [archiver setClassName:@"OtherKnot" forClass:[Knot class]];
    T("a name for one archiver", EQ([archiver classNameForClass:[Knot class]], @"OtherKnot") && [NSKeyedArchiver classNameForClass:[Knot class]] == nil);
    lone->name = @"secret";
    [archiver encodeObject:lone forKey:@"knot"];
    [archiver encodeBool:YES forKey:@"flag"];
    [archiver finishEncoding];
    BOOL late = NO;
    @try { [archiver encodeObject:@"x" forKey:@"late"]; } @catch (NSException *e) { late = EQ([e name], NSInvalidArchiveOperationException); }
    T("nothing after finishEncoding", late && [archiver encodedData] == out && watch->finished == 1 && watch->encoded == 2);
    NSKeyedUnarchiver *reader = [[NSKeyedUnarchiver alloc] initForReadingWithData:out];
    Knot *read = [reader decodeObjectForKey:@"knot"];
    T("delegate, class name and XML", [out length] > 5 && memcmp([out bytes], "<?xml", 5) == 0 && [read class] == [OtherKnot class] && EQ(read->name, @"public") && [reader decodeBoolForKey:@"flag"]);
}

static void kvo_initialize(void) {
    dispatch_semaphore_t done = dispatch_semaphore_create(0);

    dispatch_async(dispatch_get_global_queue(0, 0), ^{
        DependentKeys *object = [[DependentKeys alloc] init];
        DependentObserver *observer = [[DependentObserver alloc] init];
        [object addObserver:observer forKeyPath:@"whole" options:0 context:NULL];
        [object setFirst:@"x"];
        [object removeObserver:observer forKeyPath:@"whole"];
        dispatch_semaphore_signal(done);
    });
    T("+initialize may register dependent keys while its class is observed", dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 5000000000LL)) == 0);
    T("a dependent key notifies", dependent_changes == 1);
}

static void coder_classes(void) {
    NSObject *plain = [[NSObject new] autorelease];
    Standin *one = [[Standin new] autorelease];

    T("the class for coders is the object's own", [plain classForCoder] == [NSObject class] && [plain classForKeyedArchiver] == [NSObject class] && [NSObject classForKeyedUnarchiver] == [NSObject class]);
    T("an object stands for itself in an archive", [plain replacementObjectForCoder:nil] == plain && [plain awakeAfterUsingCoder:nil] == plain && [[NSObject classFallbacksForKeyedArchiver] count] == 0);
    T("archives use the class for coders", [through_archive(one) isKindOfClass:[Swapped class]]);
    one->other = @"instead";
    T("archives write the replacement object", EQ(through_archive(one), @"instead"));
}

static void undoing(void) {
    T("protocols by name", NSProtocolFromString(@"NSURLSessionDelegate") && NSProtocolFromString(@"NSStreamDelegate"));
    NSString *was = [[NSProcessInfo processInfo] processName];
    [[NSProcessInfo processInfo] setProcessName:@"renamed"];
    T("process name can be set", ![was isEqual:@"renamed"] && EQ([[NSProcessInfo processInfo] processName], @"renamed"));
    [[NSProcessInfo processInfo] setProcessName:was];
    T("a Mac app", ![(id)[NSProcessInfo processInfo] isMacCatalystApp] && ![(id)[NSProcessInfo processInfo] isiOSAppOnMac]);
    Undoable *u = [Undoable new];
    NSUndoManager *m = [NSUndoManager new];
    NSMutableArray *posted = [NSMutableArray array];
    BOOL (^raises)(void (^)(void)) = ^(void (^block)(void)) {
        @try { block(); } @catch (NSException *e) { return EQ([e name], NSInternalInconsistencyException); }
        return NO;
    };

    u->_text = [NSMutableString new];
    u->_manager = m;
    T("undo nothing", ![m canUndo] && ![m canRedo] && [m groupingLevel] == 0 && EQ([m undoActionName], @"") && [m undoMenuItemTitle] == nil && [m redoMenuItemTitle] == nil);
    [u add:@"a"];
    T("undo without a name", EQ([m undoMenuItemTitle], @"Undo") && [m redoMenuItemTitle] == nil);
    [m setActionName:@"Typing"];
    [u add:@"b"];
    T("undo event group", [m groupingLevel] == 1 && [m canUndo] && EQ([m undoMenuItemTitle], @"Undo Typing"));
    [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    T("undo event closes", [m groupingLevel] == 0 && [m canUndo] && EQ([m undoActionName], @"Typing"));
    [u add:@"c"];
    [m undo];
    T("undo last event", [u is:@"ab"] && [m canRedo] && [m canUndo] && [m groupingLevel] == 0);
    [m undo];
    T("undo whole event", [u is:@""] && ![m canUndo] && EQ([m redoMenuItemTitle], @"Redo Typing"));
    [m redo];
    T("redo in order", [u is:@"ab"] && [m canRedo] && EQ([m undoActionName], @"Typing"));
    [m redo];
    T("redo again", [u is:@"abc"] && ![m canRedo]);
    [m undo];
    [u add:@"x"];
    T("undo new action clears redo", [u is:@"abx"] && ![m canRedo]);
    [m removeAllActions];
    [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    T("undo remove all", ![m canUndo] && [m groupingLevel] == 0);

    [m setGroupsByEvent:NO];
    [u->_text setString:@""];
    T("undo needs a group", raises(^{ [u add:@"n"]; }));
    [u->_text setString:@""];
    [m beginUndoGrouping];
    [u add:@"1"];
    [m beginUndoGrouping];
    [u add:@"2"];
    T("undo two open", raises(^{ [m undo]; }));
    [m endUndoGrouping];
    [m undoNestedGroup];
    T("undo nested", [u is:@"1"] && [m groupingLevel] == 1);
    [m endUndoGrouping];
    T("undo unmatched end", raises(^{ [m endUndoGrouping]; }));
    T("undo unmatched enable", raises(^{ [m enableUndoRegistration]; }));
    [m undo];
    T("undo outer", [u is:@""] && ![m canUndo]);
    [m setLevelsOfUndo:2];
    for (NSString *part in @[ @"p", @"q", @"r" ]) {
        [m beginUndoGrouping];
        [u add:part];
        [m endUndoGrouping];
    }
    [m undo];
    [m undo];
    T("undo levels", [u is:@"p"] && ![m canUndo]);
    [m setLevelsOfUndo:0];
    [m removeAllActions];

    [m setGroupsByEvent:YES];
    [u setTitle:@"old"];
    [m removeAllActions];
    [[m prepareWithInvocationTarget:u] setValue:@"kept" forKey:@"title"];
    [m undo];
    T("undo records setValue:forKey:", EQ([u title], @"kept") && [m canRedo]);
    [m removeAllActions];
    [m registerUndoWithTarget:u handler:^(id target) { [target setTitle:@"block"]; }];
    [m setActionIsDiscardable:YES];
    T("undo discardable", [m undoActionIsDiscardable]);
    [m undo];
    T("undo block", EQ([u title], @"block"));
    [m removeAllActions];
    [u setTitle:@"t"];
    [m removeAllActionsWithTarget:u];
    T("undo remove target", ![m canUndo]);
    [m disableUndoRegistration];
    [u setTitle:@"off"];
    [m enableUndoRegistration];
    T("undo disabled", ![m canUndo]);
    [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];

    id token = [[NSNotificationCenter defaultCenter] addObserverForName:nil object:m queue:nil usingBlock:^(NSNotification *n) {
        [posted addObject:[[[n name] stringByReplacingOccurrencesOfString:@"NSUndoManager" withString:@""] stringByReplacingOccurrencesOfString:@"Notification" withString:@""]];
    }];
    [u setTitle:@"seen"];
    T("undo open posts", EQ(posted, (@[ @"DidOpenUndoGroup" ])));
    [posted removeAllObjects];
    [m undo];
    T("undo posts", [posted indexOfObject:@"WillCloseUndoGroup"] < [posted indexOfObject:@"DidCloseUndoGroup"] &&
        [posted indexOfObject:@"DidCloseUndoGroup"] < [posted indexOfObject:@"WillUndoChange"] && [posted indexOfObject:@"WillUndoChange"] < [posted indexOfObject:@"DidUndoChange"] && EQ([posted lastObject], @"DidUndoChange"));
    [[NSNotificationCenter defaultCenter] removeObserver:token];
    [m release];
    [u release];
}

int main(int c, char **v) {
    @autoreleasepool {
        if (c > 1)
            only = atoi(v[1]);
        signal(SIGPIPE, SIG_IGN);
        sets();
        strings();
        collections();
        misc();
        numbers();
        urls();
        tasks();
        handles();
        threads();
        notes();
        locales();
        xml();
        regexes();
        encodings();
        formatters();
        extras();
        mixed_collections();
    validation();
    parsed_collections();
    undoing();
    coder_classes();
    kvo_initialize();
    archiver_graph();
    date_formatters();
    bare_variables();
    range_checks();
    array_accessors();
    plural_accessors();
        distributed();
        printf("DONE %d passed, %d failed\n", passed, failed);
    }
    return failed != 0;
}
