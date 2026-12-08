//===----------------------------------------------------------------------===//
//
// This source file is part of the Swift.org open source project
//
// Copyright (c) 2014 - 2017 Apple Inc. and the Swift project authors
// Licensed under Apache License v2.0 with Runtime Library Exception
//
// See https://swift.org/LICENSE.txt for license information
// See https://swift.org/CONTRIBUTORS.txt for the list of Swift project authors
//
//===----------------------------------------------------------------------===//
// Adapted for PureDarwin from swift-5.4.3-RELEASE stdlib/public/Darwin/Foundation/URL.swift: URLResourceValues,
// the keys spelled out as PD's headers declare few of them

@_exported import Foundation

public struct URLResourceValues {
    var _values: [NSURLResourceKey: Any]
    fileprivate var _keys: Set<NSURLResourceKey>
    
    public init() {
        _values = [:]
        _keys = []
    }
    
    init(keys: Set<NSURLResourceKey>, values: [NSURLResourceKey: Any]) {
        _values = values
        _keys = keys
    }
    
    private func contains(_ key: NSURLResourceKey) -> Bool {
        return _keys.contains(key)
    }
    
    private func _get<T>(_ key : NSURLResourceKey) -> T? {
        return _values[key] as? T
    }
    private func _get(_ key : NSURLResourceKey) -> Bool? {
        return (_values[key] as? NSNumber)?.boolValue
    }
    private func _get(_ key: NSURLResourceKey) -> Int? {
        return (_values[key] as? NSNumber).map { Int(truncatingIfNeeded: $0.longLongValue) }
    }
    
    private mutating func _set(_ key : NSURLResourceKey, newValue : __owned Any?) {
        _keys.insert(key)
        _values[key] = newValue
    }
    private mutating func _set(_ key : NSURLResourceKey, newValue : String?) {
        _keys.insert(key)
        _values[key] = newValue as NSString?
    }
    private mutating func _set(_ key : NSURLResourceKey, newValue : [String]?) {
        _keys.insert(key)
        _values[key] = newValue as NSObject?
    }
    private mutating func _set(_ key : NSURLResourceKey, newValue : Date?) {
        _keys.insert(key)
        _values[key] = newValue as NSDate?
    }
    private mutating func _set(_ key : NSURLResourceKey, newValue : URL?) {
        _keys.insert(key)
        _values[key] = newValue as NSURL?
    }
    private mutating func _set(_ key : NSURLResourceKey, newValue : Bool?) {
        _keys.insert(key)
        if let value = newValue {
            _values[key] = NSNumber(bool: value)
        } else {
            _values[key] = nil
        }
    }
    private mutating func _set(_ key : NSURLResourceKey, newValue : Int?) {
        _keys.insert(key)
        if let value = newValue {
            _values[key] = NSNumber(longLong: Int64(value))
        } else {
            _values[key] = nil
        }
    }
    
    /// A loosely-typed dictionary containing all keys and values.
    ///
    /// If you have set temporary keys or non-standard keys, you can find them in here.
    public var allValues : [NSURLResourceKey : Any] {
        return _values
    }
    
    /// The resource name provided by the file system.
    public var name: String? {
        get { return _get(NSURLResourceKey(rawValue: "NSURLNameKey")) }
        set { _set(NSURLResourceKey(rawValue: "NSURLNameKey"), newValue: newValue) }
    }
    
    /// Localized or extension-hidden name as displayed to users.
    public var localizedName: String? { return _get(NSURLResourceKey(rawValue: "NSURLLocalizedNameKey")) }
    
    /// True for regular files.
    public var isRegularFile: Bool? { return _get(NSURLResourceKey(rawValue: "NSURLIsRegularFileKey")) }
    
    /// True for directories.
    public var isDirectory: Bool? { return _get(NSURLResourceKey(rawValue: "NSURLIsDirectoryKey")) }
    
    /// True for symlinks.
    public var isSymbolicLink: Bool? { return _get(NSURLResourceKey(rawValue: "NSURLIsSymbolicLinkKey")) }
    
    /// True for the root directory of a volume.
    public var isVolume: Bool? { return _get(NSURLResourceKey(rawValue: "NSURLIsVolumeKey")) }
    
    /// True for packaged directories. 
    ///
    /// - note: You can only set or clear this property on directories; if you try to set this property on non-directory objects, the property is ignored. If the directory is a package for some other reason (extension type, etc), setting this property to false will have no effect.
    public var isPackage: Bool? {
        get { return _get(NSURLResourceKey(rawValue: "NSURLIsPackageKey")) }
        set { _set(NSURLResourceKey(rawValue: "NSURLIsPackageKey"), newValue: newValue) }
    }
    
    /// True if resource is an application.
    @available(macOS 10.11, iOS 9.0, *)
    public var isApplication: Bool? { return _get(NSURLResourceKey(rawValue: "NSURLIsApplicationKey")) }
    
#if os(macOS)
    /// True if the resource is scriptable. Only applies to applications.
    @available(macOS 10.11, *)
    public var applicationIsScriptable: Bool? { return _get(NSURLResourceKey(rawValue: "NSURLApplicationIsScriptableKey")) }
#endif
    
    /// True for system-immutable resources.
    public var isSystemImmutable: Bool? { return _get(NSURLResourceKey(rawValue: "NSURLIsSystemImmutableKey")) }
    
    /// True for user-immutable resources
    public var isUserImmutable: Bool? {
        get { return _get(NSURLResourceKey(rawValue: "NSURLIsUserImmutableKey")) }
        set { _set(NSURLResourceKey(rawValue: "NSURLIsUserImmutableKey"), newValue: newValue) }
    }
    
    /// True for resources normally not displayed to users.
    /// 
    /// - note: If the resource is a hidden because its name starts with a period, setting this property to false will not change the property.
    public var isHidden: Bool? {
        get { return _get(NSURLResourceKey(rawValue: "NSURLIsHiddenKey")) }
        set { _set(NSURLResourceKey(rawValue: "NSURLIsHiddenKey"), newValue: newValue) }
    }
    
    /// True for resources whose filename extension is removed from the localized name property.
    public var hasHiddenExtension: Bool? {
        get { return _get(NSURLResourceKey(rawValue: "NSURLHasHiddenExtensionKey")) }
        set { _set(NSURLResourceKey(rawValue: "NSURLHasHiddenExtensionKey"), newValue: newValue) }
    }
    
    /// The date the resource was created.
    public var creationDate: Date? {
        get { return _get(NSURLResourceKey(rawValue: "NSURLCreationDateKey")) }
        set { _set(NSURLResourceKey(rawValue: "NSURLCreationDateKey"), newValue: newValue) }
    }
    
    /// The date the resource was last accessed.
    public var contentAccessDate: Date? {
        get { return _get(NSURLResourceKey(rawValue: "NSURLContentAccessDateKey")) }
        set { _set(NSURLResourceKey(rawValue: "NSURLContentAccessDateKey"), newValue: newValue) }
    }
    
    /// The time the resource content was last modified.
    public var contentModificationDate: Date? {
        get { return _get(NSURLResourceKey(rawValue: "NSURLContentModificationDateKey")) }
        set { _set(NSURLResourceKey(rawValue: "NSURLContentModificationDateKey"), newValue: newValue) }
    }
    
    /// The time the resource's attributes were last modified.
    public var attributeModificationDate: Date? { return _get(NSURLResourceKey(rawValue: "NSURLAttributeModificationDateKey")) }
    
    /// Number of hard links to the resource.
    public var linkCount: Int? { return _get(NSURLResourceKey(rawValue: "NSURLLinkCountKey")) }
    
    /// The resource's parent directory, if any.
    public var parentDirectory: URL? { return _get(NSURLResourceKey(rawValue: "NSURLParentDirectoryURLKey")) }
    
    /// URL of the volume on which the resource is stored.
    public var volume: URL? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeURLKey")) }
    
    /// Uniform type identifier (UTI) for the resource.
    public var typeIdentifier: String? { return _get(NSURLResourceKey(rawValue: "NSURLTypeIdentifierKey")) }
    
    /// User-visible type or "kind" description.
    public var localizedTypeDescription: String? { return _get(NSURLResourceKey(rawValue: "NSURLLocalizedTypeDescriptionKey")) }
    
    /// The label number assigned to the resource.
    public var labelNumber: Int? {
        get { return _get(NSURLResourceKey(rawValue: "NSURLLabelNumberKey")) }
        set { _set(NSURLResourceKey(rawValue: "NSURLLabelNumberKey"), newValue: newValue) }
    }
    
    
    /// The user-visible label text.
    public var localizedLabel: String? {
        get { return _get(NSURLResourceKey(rawValue: "NSURLLocalizedLabelKey")) }
    }
        
    /// An identifier which can be used to compare two file system objects for equality using `isEqual`.
    ///
    /// Two object identifiers are equal if they have the same file system path or if the paths are linked to same inode on the same file system. This identifier is not persistent across system restarts.
    public var fileResourceIdentifier: (NSCopying & NSCoding & NSSecureCoding & NSObjectProtocol)? { return _get(NSURLResourceKey(rawValue: "NSURLFileResourceIdentifierKey")) }
    
    /// An identifier that can be used to identify the volume the file system object is on. 
    ///
    /// Other objects on the same volume will have the same volume identifier and can be compared using for equality using `isEqual`. This identifier is not persistent across system restarts.
    public var volumeIdentifier: (NSCopying & NSCoding & NSSecureCoding & NSObjectProtocol)? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeIdentifierKey")) }
    
    /// The optimal block size when reading or writing this file's data, or nil if not available.
    public var preferredIOBlockSize: Int? { return _get(NSURLResourceKey(rawValue: "NSURLPreferredIOBlockSizeKey")) }
    
    /// True if this process (as determined by EUID) can read the resource.
    public var isReadable: Bool? { return _get(NSURLResourceKey(rawValue: "NSURLIsReadableKey")) }
    
    /// True if this process (as determined by EUID) can write to the resource.
    public var isWritable: Bool? { return _get(NSURLResourceKey(rawValue: "NSURLIsWritableKey")) }
    
    /// True if this process (as determined by EUID) can execute a file resource or search a directory resource.
    public var isExecutable: Bool? { return _get(NSURLResourceKey(rawValue: "NSURLIsExecutableKey")) }
    
    
    /// True if resource should be excluded from backups, false otherwise.
    ///
    /// This property is only useful for excluding cache and other application support files which are not needed in a backup. Some operations commonly made to user documents will cause this property to be reset to false and so this property should not be used on user documents.
    public var isExcludedFromBackup: Bool? {
        get { return _get(NSURLResourceKey(rawValue: "NSURLIsExcludedFromBackupKey")) }
        set { _set(NSURLResourceKey(rawValue: "NSURLIsExcludedFromBackupKey"), newValue: newValue) }
    }
    
#if os(macOS)
    /// The array of Tag names.
    public var tagNames: [String]? { return _get(NSURLResourceKey(rawValue: "NSURLTagNamesKey")) }
#endif
    /// The URL's path as a file system path.
    public var path: String? { return _get(NSURLResourceKey(rawValue: "NSURLPathKey")) }
    
    /// The URL's path as a canonical absolute file system path.
    @available(macOS 10.12, iOS 10.0, tvOS 10.0, watchOS 3.0, *)
    public var canonicalPath: String? { return _get(NSURLResourceKey(rawValue: "NSURLCanonicalPathKey")) }
    
    /// True if this URL is a file system trigger directory. Traversing or opening a file system trigger will cause an attempt to mount a file system on the trigger directory.
    public var isMountTrigger: Bool? { return _get(NSURLResourceKey(rawValue: "NSURLIsMountTriggerKey")) }
    
    /// An opaque generation identifier which can be compared using `==` to determine if the data in a document has been modified.
    ///
    /// For URLs which refer to the same file inode, the generation identifier will change when the data in the file's data fork is changed (changes to extended attributes or other file system metadata do not change the generation identifier). For URLs which refer to the same directory inode, the generation identifier will change when direct children of that directory are added, removed or renamed (changes to the data of the direct children of that directory will not change the generation identifier). The generation identifier is persistent across system restarts. The generation identifier is tied to a specific document on a specific volume and is not transferred when the document is copied to another volume. This property is not supported by all volumes.
    @available(macOS 10.10, iOS 8.0, *)
    public var generationIdentifier: (NSCopying & NSCoding & NSSecureCoding & NSObjectProtocol)? { return _get(NSURLResourceKey(rawValue: "NSURLGenerationIdentifierKey")) }
    
    /// The document identifier -- a value assigned by the kernel to a document (which can be either a file or directory) and is used to identify the document regardless of where it gets moved on a volume.
    ///
    /// The document identifier survives "safe save" operations; i.e it is sticky to the path it was assigned to (`replaceItem(at:,withItemAt:,backupItemName:,options:,resultingItem:) throws` is the preferred safe-save API). The document identifier is persistent across system restarts. The document identifier is not transferred when the file is copied. Document identifiers are only unique within a single volume. This property is not supported by all volumes.
    @available(macOS 10.10, iOS 8.0, *)
    public var documentIdentifier: Int? { return _get(NSURLResourceKey(rawValue: "NSURLDocumentIdentifierKey")) }
    
    /// The date the resource was created, or renamed into or within its parent directory. Note that inconsistent behavior may be observed when this attribute is requested on hard-linked items. This property is not supported by all volumes.
    @available(macOS 10.10, iOS 8.0, *)
    public var addedToDirectoryDate: Date? { return _get(NSURLResourceKey(rawValue: "NSURLAddedToDirectoryDateKey")) }
    
#if os(macOS)
    /// The quarantine properties as defined in LSQuarantine.h. To remove quarantine information from a file, pass `nil` as the value when setting this property.
    @available(macOS 10.10, *)
    public var quarantineProperties: [String : Any]? {
        get {
            let value = _values[NSURLResourceKey(rawValue: "NSURLQuarantinePropertiesKey")]
            // If a caller has caused us to stash NSNull in the dictionary (via set), make sure to return nil instead of NSNull
            if value is NSNull {
                return nil
            } else {
                return value as? [String : Any]
            }
        }
        set {
            // Use NSNull for nil, a special case for deleting quarantine
            // properties
            _set(NSURLResourceKey(rawValue: "NSURLQuarantinePropertiesKey"), newValue: newValue ?? NSNull())
        }
    }
#endif
    
    
    /// The user-visible volume format.
    public var volumeLocalizedFormatDescription : String? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeLocalizedFormatDescriptionKey")) }
    
    /// Total volume capacity in bytes.
    public var volumeTotalCapacity : Int? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeTotalCapacityKey")) }
    
    /// Total free space in bytes.
    public var volumeAvailableCapacity : Int? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeAvailableCapacityKey")) }
    
#if os(macOS) || os(iOS)
    /// Total available capacity in bytes for "Important" resources, including space expected to be cleared by purging non-essential and cached resources. "Important" means something that the user or application clearly expects to be present on the local system, but is ultimately replaceable. This would include items that the user has explicitly requested via the UI, and resources that an application requires in order to provide functionality.
    /// Examples: A video that the user has explicitly requested to watch but has not yet finished watching or an audio file that the user has requested to download.
    /// This value should not be used in determining if there is room for an irreplaceable resource. In the case of irreplaceable resources, always attempt to save the resource regardless of available capacity and handle failure as gracefully as possible.
    @available(macOS 10.13, iOS 11.0, *) @available(tvOS, unavailable) @available(watchOS, unavailable)
    public var volumeAvailableCapacityForImportantUsage: Int64? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeAvailableCapacityForImportantUsageKey")) }
    
    /// Total available capacity in bytes for "Opportunistic" resources, including space expected to be cleared by purging non-essential and cached resources. "Opportunistic" means something that the user is likely to want but does not expect to be present on the local system, but is ultimately non-essential and replaceable. This would include items that will be created or downloaded without an explicit request from the user on the current device.
    /// Examples: A background download of a newly available episode of a TV series that a user has been recently watching, a piece of content explicitly requested on another device, and a new document saved to a network server by the current user from another device.
    @available(macOS 10.13, iOS 11.0, *) @available(tvOS, unavailable) @available(watchOS, unavailable)
    public var volumeAvailableCapacityForOpportunisticUsage: Int64? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeAvailableCapacityForOpportunisticUsageKey")) }
#endif
    
    /// Total number of resources on the volume.
    public var volumeResourceCount : Int? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeResourceCountKey")) }
    
    /// true if the volume format supports persistent object identifiers and can look up file system objects by their IDs.
    public var volumeSupportsPersistentIDs : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeSupportsPersistentIDsKey")) }
    
    /// true if the volume format supports symbolic links.
    public var volumeSupportsSymbolicLinks : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeSupportsSymbolicLinksKey")) }
    
    /// true if the volume format supports hard links.
    public var volumeSupportsHardLinks : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeSupportsHardLinksKey")) }
    
    /// true if the volume format supports a journal used to speed recovery in case of unplanned restart (such as a power outage or crash). This does not necessarily mean the volume is actively using a journal. 
    public var volumeSupportsJournaling : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeSupportsJournalingKey")) }
    
    /// true if the volume is currently using a journal for speedy recovery after an unplanned restart. 
    public var volumeIsJournaling : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeIsJournalingKey")) }
    
    /// true if the volume format supports sparse files, that is, files which can have 'holes' that have never been written to, and thus do not consume space on disk. A sparse file may have an allocated size on disk that is less than its logical length.
    public var volumeSupportsSparseFiles : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeSupportsSparseFilesKey")) }
    
    /// For security reasons, parts of a file (runs) that have never been written to must appear to contain zeroes. true if the volume keeps track of allocated but unwritten runs of a file so that it can substitute zeroes without actually writing zeroes to the media. 
    public var volumeSupportsZeroRuns : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeSupportsZeroRunsKey")) }

    /// true if the volume format treats upper and lower case characters in file and directory names as different. Otherwise an upper case character is equivalent to a lower case character, and you can't have two names that differ solely in the case of the characters. 
    public var volumeSupportsCaseSensitiveNames : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeSupportsCaseSensitiveNamesKey")) }

    /// true if the volume format preserves the case of file and directory names.  Otherwise the volume may change the case of some characters (typically making them all upper or all lower case). 
    public var volumeSupportsCasePreservedNames : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeSupportsCasePreservedNamesKey")) }

    /// true if the volume supports reliable storage of times for the root directory. 
    public var volumeSupportsRootDirectoryDates : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeSupportsRootDirectoryDatesKey")) }

    /// true if the volume supports returning volume size values (`volumeTotalCapacity` and `volumeAvailableCapacity`).
    public var volumeSupportsVolumeSizes : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeSupportsVolumeSizesKey")) }

    /// true if the volume can be renamed. 
    public var volumeSupportsRenaming : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeSupportsRenamingKey")) }

    /// true if the volume implements whole-file flock(2) style advisory locks, and the O_EXLOCK and O_SHLOCK flags of the open(2) call. 
    public var volumeSupportsAdvisoryFileLocking : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeSupportsAdvisoryFileLockingKey")) }

    /// true if the volume implements extended security (ACLs). 
    public var volumeSupportsExtendedSecurity : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeSupportsExtendedSecurityKey")) }

    /// true if the volume should be visible via the GUI (i.e., appear on the Desktop as a separate volume). 
    public var volumeIsBrowsable : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeIsBrowsableKey")) }

    /// The largest file size (in bytes) supported by this file system, or nil if this cannot be determined. 
    public var volumeMaximumFileSize : Int? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeMaximumFileSizeKey")) }

    /// true if the volume's media is ejectable from the drive mechanism under software control. 
    public var volumeIsEjectable : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeIsEjectableKey")) }

    /// true if the volume's media is removable from the drive mechanism. 
    public var volumeIsRemovable : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeIsRemovableKey")) }

    /// true if the volume's device is connected to an internal bus, false if connected to an external bus, or nil if not available. 
    public var volumeIsInternal : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeIsInternalKey")) }

    /// true if the volume is automounted. Note: do not mistake this with the functionality provided by kCFURLVolumeSupportsBrowsingKey. 
    public var volumeIsAutomounted : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeIsAutomountedKey")) }

    /// true if the volume is stored on a local device. 
    public var volumeIsLocal : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeIsLocalKey")) }

    /// true if the volume is read-only. 
    public var volumeIsReadOnly : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeIsReadOnlyKey")) }

    /// The volume's creation date, or nil if this cannot be determined. 
    public var volumeCreationDate : Date? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeCreationDateKey")) }

    /// The `URL` needed to remount a network volume, or nil if not available.
    public var volumeURLForRemounting : URL? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeURLForRemountingKey")) }

    /// The volume's persistent `UUID` as a string, or nil if a persistent `UUID` is not available for the volume.
    public var volumeUUIDString : String? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeUUIDStringKey")) }

    /// The name of the volume 
    public var volumeName : String? {
        get { return _get(NSURLResourceKey(rawValue: "NSURLVolumeNameKey")) }
        set { _set(NSURLResourceKey(rawValue: "NSURLVolumeNameKey"), newValue: newValue) }
    }
    
    /// The user-presentable name of the volume 
    public var volumeLocalizedName : String? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeLocalizedNameKey")) }
    
    /// true if the volume is encrypted. 
    @available(macOS 10.12, iOS 10.0, tvOS 10.0, watchOS 3.0, *)
    public var volumeIsEncrypted : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeIsEncryptedKey")) }

    /// true if the volume is the root filesystem. 
    @available(macOS 10.12, iOS 10.0, tvOS 10.0, watchOS 3.0, *)
    public var volumeIsRootFileSystem : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeIsRootFileSystemKey")) }

    /// true if the volume supports transparent decompression of compressed files using decmpfs. 
    @available(macOS 10.12, iOS 10.0, tvOS 10.0, watchOS 3.0, *)
    public var volumeSupportsCompression : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeSupportsCompressionKey")) }
    
    /// true if the volume supports clonefile(2).
    @available(macOS 10.12, iOS 10.0, tvOS 10.0, watchOS 3.0, *)
    public var volumeSupportsFileCloning : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeSupportsFileCloningKey")) }
    
    /// true if the volume supports renamex_np(2)'s RENAME_SWAP option.
    @available(macOS 10.12, iOS 10.0, tvOS 10.0, watchOS 3.0, *)
    public var volumeSupportsSwapRenaming : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeSupportsSwapRenamingKey")) }
    
    /// true if the volume supports renamex_np(2)'s RENAME_EXCL option.
    @available(macOS 10.12, iOS 10.0, tvOS 10.0, watchOS 3.0, *)
    public var volumeSupportsExclusiveRenaming : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeSupportsExclusiveRenamingKey")) }
    
    /// true if the volume supports making files immutable with isUserImmutable or isSystemImmutable.
    @available(macOS 10.13, iOS 11.0, tvOS 11.0, watchOS 4.0, *)
    public var volumeSupportsImmutableFiles : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeSupportsImmutableFilesKey")) }
    
    /// true if the volume supports setting POSIX access permissions with fileSecurity.
    @available(macOS 10.13, iOS 11.0, tvOS 11.0, watchOS 4.0, *)
    public var volumeSupportsAccessPermissions : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLVolumeSupportsAccessPermissionsKey")) }
    
    /// true if this item is synced to the cloud, false if it is only a local file. 
    public var isUbiquitousItem : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLIsUbiquitousItemKey")) }

    /// true if this item has conflicts outstanding. 
    public var ubiquitousItemHasUnresolvedConflicts : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLUbiquitousItemHasUnresolvedConflictsKey")) }

    /// true if data is being downloaded for this item. 
    public var ubiquitousItemIsDownloading : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLUbiquitousItemIsDownloadingKey")) }

    /// true if there is data present in the cloud for this item. 
    public var ubiquitousItemIsUploaded : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLUbiquitousItemIsUploadedKey")) }

    /// true if data is being uploaded for this item. 
    public var ubiquitousItemIsUploading : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLUbiquitousItemIsUploadingKey")) }
    
    
    /// returns the error when downloading the item from iCloud failed, see the NSUbiquitousFile section in FoundationErrors.h
    public var ubiquitousItemDownloadingError : NSError? { return _get(NSURLResourceKey(rawValue: "NSURLUbiquitousItemDownloadingErrorKey")) }

    /// returns the error when uploading the item to iCloud failed, see the NSUbiquitousFile section in FoundationErrors.h
    public var ubiquitousItemUploadingError : NSError? { return _get(NSURLResourceKey(rawValue: "NSURLUbiquitousItemUploadingErrorKey")) }
    
    /// returns whether a download of this item has already been requested with an API like `startDownloadingUbiquitousItem(at:) throws`.
    @available(macOS 10.10, iOS 8.0, *)
    public var ubiquitousItemDownloadRequested : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLUbiquitousItemDownloadRequestedKey")) }
    
    /// returns the name of this item's container as displayed to users.
    @available(macOS 10.10, iOS 8.0, *)
    public var ubiquitousItemContainerDisplayName : String? { return _get(NSURLResourceKey(rawValue: "NSURLUbiquitousItemContainerDisplayNameKey")) }
    
#if os(macOS) || os(iOS)
    // true if ubiquitous item is shared.
    @available(macOS 10.13, iOS 11.0, *) @available(tvOS, unavailable) @available(watchOS, unavailable)
    public var ubiquitousItemIsShared: Bool? { return _get(NSURLResourceKey(rawValue: "NSURLUbiquitousItemIsSharedKey")) }
    
    // The current user's role for this shared item, or nil if not shared
    
    // The permissions for the current user, or nil if not shared.
    
    // The name components for the owner, or nil if not shared.
    
    // The name components for the most recent editor, or nil if not shared.
#endif
    
#if !os(macOS)
    /// The protection level for this file
    @available(iOS 9.0, *)
    public var fileProtection : URLFileProtection? { return _get(NSURLResourceKey(rawValue: "NSURLFileProtectionKey")) }
#endif
    
    /// Total file size in bytes
    ///
    /// - note: Only applicable to regular files.
    public var fileSize : Int? { return _get(NSURLResourceKey(rawValue: "NSURLFileSizeKey")) }
    
    /// Total size allocated on disk for the file in bytes (number of blocks times block size)
    ///
    /// - note: Only applicable to regular files.
    public var fileAllocatedSize : Int? { return _get(NSURLResourceKey(rawValue: "NSURLFileAllocatedSizeKey")) }
    
    /// Total displayable size of the file in bytes (this may include space used by metadata), or nil if not available.
    ///
    /// - note: Only applicable to regular files.
    public var totalFileSize : Int? { return _get(NSURLResourceKey(rawValue: "NSURLTotalFileSizeKey")) }
    
    /// Total allocated size of the file in bytes (this may include space used by metadata), or nil if not available. This can be less than the value returned by `totalFileSize` if the resource is compressed.
    ///
    /// - note: Only applicable to regular files.
    public var totalFileAllocatedSize : Int? { return _get(NSURLResourceKey(rawValue: "NSURLTotalFileAllocatedSizeKey")) }

    /// true if the resource is a Finder alias file or a symlink, false otherwise
    ///
    /// - note: Only applicable to regular files.
    public var isAliasFile : Bool? { return _get(NSURLResourceKey(rawValue: "NSURLIsAliasFileKey")) }

}
