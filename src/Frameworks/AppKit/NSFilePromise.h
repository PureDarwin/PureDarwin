// NSFilePromise.h - files promised on a pasteboard, written only once the receiver asks for them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/NSObject.h>
#import <AppKit/NSPasteboard.h>
#import <AppKit/NSPasteboardItem.h>

@class NSURL, NSError, NSArray, NSDictionary, NSOperationQueue, NSFilePromiseProvider;

NS_ASSUME_NONNULL_BEGIN

@protocol NSFilePromiseProviderDelegate <NSObject>
- (NSString *)filePromiseProvider:(NSFilePromiseProvider *)filePromiseProvider fileNameForType:(NSString *)fileType;
- (void)filePromiseProvider:(NSFilePromiseProvider *)filePromiseProvider writePromiseToURL:(NSURL *)url
          completionHandler:(void (^)(NSError *_Nullable errorOrNil))completionHandler;
@optional
- (NSOperationQueue *)operationQueueForFilePromiseProvider:(NSFilePromiseProvider *)filePromiseProvider;
@end

@interface NSFilePromiseProvider : NSObject <NSPasteboardWriting> {
    NSString *_fileType;
    id _delegate;
    id _userInfo;
    NSString *_token;
}
- (instancetype)initWithFileType:(NSString *)fileType delegate:(id<NSFilePromiseProviderDelegate>)delegate;
- (instancetype)init;
@property(copy) NSString *fileType;
@property(nullable, assign) id<NSFilePromiseProviderDelegate> delegate;
@property(nullable, strong) id userInfo;
@end

@interface NSFilePromiseReceiver : NSObject <NSPasteboardReading> {
    NSArray *_promises;
    NSArray *_fileNames;
}
@property(class, readonly, copy) NSArray<NSString *> *readableDraggedTypes;
@property(readonly, copy) NSArray<NSString *> *fileTypes;
@property(readonly, copy) NSArray<NSString *> *fileNames;
- (void)receivePromisedFilesAtDestination:(NSURL *)destinationDir options:(NSDictionary *)options operationQueue:(NSOperationQueue *)operationQueue
                                   reader:(void (^)(NSURL *fileURL, NSError *_Nullable errorOrNil))reader;
@end

NS_ASSUME_NONNULL_END
