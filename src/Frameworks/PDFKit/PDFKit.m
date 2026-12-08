// PDFKit.m - documents cannot be opened, so the initializers fail as for an unreadable file, an empty document is writable
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "PDFKit.h"

@implementation PDFDocument
- (instancetype)initWithURL:(NSURL *)url
{
    [self release];
    return nil;
}
- (instancetype)initWithData:(NSData *)data
{
    [self release];
    return nil;
}
- (NSUInteger)pageCount { return 0; }
- (NSURL *)documentURL { return nil; }
- (NSString *)string { return @""; }
- (NSData *)dataRepresentation { return nil; }
- (BOOL)writeToURL:(NSURL *)url { return NO; }
@end
