/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <Foundation/Foundation.h>
#import <AppKit/AppKitExport.h>

APPKIT_EXPORT NSString *const NSWorkspaceAccessibilityDisplayOptionsDidChangeNotification;
APPKIT_EXPORT NSString *const NSWorkspaceActiveSpaceDidChangeNotification;

@class NSImage, NSView;

NS_ASSUME_NONNULL_BEGIN

typedef NS_OPTIONS(NSUInteger, NSWorkspaceIconCreationOptions) {
    NSExcludeQuickDrawElementsIconCreationOption = 1 << 1,
    NSExclude10_4ElementsIconCreationOption = 1 << 2
};

APPKIT_EXPORT NSString *const NSWorkspaceWillPowerOffNotification;
APPKIT_EXPORT NSString *const NSWorkspaceDidMountNotification;
APPKIT_EXPORT NSString *const NSWorkspaceWillUnmountNotification;
APPKIT_EXPORT NSString *const NSWorkspaceDidUnmountNotification;
// keys of the volume notifications
APPKIT_EXPORT NSString *const NSWorkspaceVolumeLocalizedNameKey;
APPKIT_EXPORT NSString *const NSWorkspaceVolumeURLKey;
APPKIT_EXPORT NSString *const NSWorkspaceVolumeOldLocalizedNameKey;
APPKIT_EXPORT NSString *const NSWorkspaceVolumeOldURLKey;
APPKIT_EXPORT NSString *const NSWorkspaceDidLaunchApplicationNotification;
APPKIT_EXPORT NSString *const NSWorkspaceDidActivateApplicationNotification;
APPKIT_EXPORT NSString *const NSWorkspaceDidTerminateApplicationNotification;
APPKIT_EXPORT NSString *const NSWorkspaceWillLaunchApplicationNotification;

APPKIT_EXPORT NSString *const NSPlainFileType;
APPKIT_EXPORT NSString *const NSDirectoryFileType;
APPKIT_EXPORT NSString *const NSApplicationFileType;
APPKIT_EXPORT NSString *const NSFilesystemFileType;
APPKIT_EXPORT NSString *const NSShellCommandFileType;

APPKIT_EXPORT NSString *const NSWorkspaceRecycleOperation;
APPKIT_EXPORT NSString *const NSWorkspaceMoveOperation;
APPKIT_EXPORT NSString *const NSWorkspaceCopyOperation;
APPKIT_EXPORT NSString *const NSWorkspaceLinkOperation;
APPKIT_EXPORT NSString *const NSWorkspaceCompressOperation;
APPKIT_EXPORT NSString *const NSWorkspaceDecompressOperation;
APPKIT_EXPORT NSString *const NSWorkspaceEncryptOperation;
APPKIT_EXPORT NSString *const NSWorkspaceDecryptOperation;
APPKIT_EXPORT NSString *const NSWorkspaceDestroyOperation;
APPKIT_EXPORT NSString *const NSWorkspaceDuplicateOperation;

@interface NSWorkspace : NSObject {
    NSNotificationCenter *_notificationCenter;
}

+ (NSWorkspace *)sharedWorkspace;

- (NSNotificationCenter *)notificationCenter;

- (NSImage *)iconForFile:(NSString *)path;
- (BOOL)setIcon:(nullable NSImage *)icon forFile:(NSString *)path options:(NSWorkspaceIconCreationOptions)options;
- (NSImage *)iconForFiles:(NSArray *)array;
- (NSImage *)iconForFileType:(NSString *)type;
- (NSString *)localizedDescriptionForType:(NSString *)type;
- (BOOL)filenameExtension:(NSString *)extension isValidForType:(NSString *)type;
- (NSString *)preferredFilenameExtensionForType:(NSString *)type;
- (BOOL)type:(NSString *)type conformsToType:(NSString *)conformsToType;
- (nullable NSString *)typeOfFile:(NSString *)path error:(NSError * _Nullable * _Nullable)error;
- (nullable NSString *)fullPathForApplication:(NSString *)appName;

- (BOOL)openFile:(NSString *)path;
- (BOOL)openFile:(NSString *)path withApplication:(NSString *)application;
- (BOOL)openTempFile:(NSString *)path;
- (BOOL)openFile:(NSString *)path fromImage:(NSImage *)image at:(NSPoint)point inView:(NSView *)view;
- (BOOL)openFile:(NSString *)path withApplication:(NSString *)application andDeactivate:(BOOL)deactivate;
- (BOOL)openURL:(NSURL *)url;

- (BOOL)selectFile:(nullable NSString *)path inFileViewerRootedAtPath:(NSString *)rootedAtPath;
- (void)activateFileViewerSelectingURLs:(NSArray<NSURL *> *)fileURLs NS_SWIFT_NAME(activateFileViewerSelecting(_:));
- (void)slideImage:(NSImage *)image from:(NSPoint)from to:(NSPoint)to;
- (BOOL)performFileOperation:(NSString *)operation source:(NSString *)source destination:(NSString *)destination files:(NSArray *)files tag:(NSInteger *)tag;

- (BOOL)getFileSystemInfoForPath:(NSString *)path isRemovable:(BOOL *)isRemovable isWritable:(BOOL *)isWritable isUnmountable:(BOOL *)isUnmountable description:(NSString **)description type:(NSString **)type;

- (BOOL)getInfoForFile:(NSString *)path application:(NSString **)application type:(NSString **)type;

- (void)checkForRemovableMedia;
- (NSArray *)mountNewRemovableMedia;
- (NSArray *)mountedRemovableMedia;
- (NSArray *)mountedLocalVolumePaths;

- (BOOL)unmountAndEjectDeviceAtPath:(NSString *)path;

- (BOOL)fileSystemChanged;
- (BOOL)userDefaultsChanged;

- (void)noteFileSystemChanged;
- (void)noteFileSystemChanged:(NSString *)path;
- (void)noteUserDefaultsChanged;

- (BOOL)isFilePackageAtPath:(NSString *)path;
- (NSString *)absolutePathForAppBundleWithIdentifier:(NSString *)identifier;
- (NSString *)pathForApplication:(NSString *)application;
- (NSArray *)launchedApplications;
- (BOOL)launchApplication:(NSString *)application;
- (BOOL)launchApplication:(NSString *)application showIcon:(BOOL)showIcon autolaunch:(BOOL)autolaunch;

- (void)findApplications;
- (NSDictionary *)activeApplication;
- (void)hideOtherApplications;

- (NSInteger)extendPowerOffBy:(NSInteger)milliseconds;


@end

@interface NSWorkspace (CocotronAdditions)

// Cocoa should provide a simple method for this - but it doesn't. You have to build it with Launch Services
// But so many files are typically hidden from users in GUI browsers that this just makes life better for everyone...
- (BOOL)isFileHiddenAtPath:(NSString *)path;

@end


NS_ASSUME_NONNULL_END
