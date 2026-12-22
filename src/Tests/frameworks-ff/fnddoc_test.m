// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// fnddoc_test.m - Foundation methods as Apple documents them. A missing method raises, so its check fails
#import <Foundation/Foundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <objc/runtime.h>
#include <unistd.h>
#include <sys/socket.h>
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
        printf("DONE %d passed, %d failed\n", passed, failed);
    }
    return failed != 0;
}
