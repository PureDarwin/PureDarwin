// PDFKit.h - PDFDocument for a system with no PDF parser in this framework
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/AppKit.h>

@interface PDFDocument : NSObject
- (instancetype)initWithURL:(NSURL *)url;
- (instancetype)initWithData:(NSData *)data;
@property (readonly) NSUInteger pageCount;
@property (readonly, copy) NSURL *documentURL;
@property (readonly, copy) NSString *string;
- (NSData *)dataRepresentation;
- (BOOL)writeToURL:(NSURL *)url;
@end
