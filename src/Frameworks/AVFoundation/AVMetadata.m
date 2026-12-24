// AVMetadata.m - AVMetadataItem and the ID3 reader behind an asset's metadata
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "AVMetadata.h"
#import "AVMetadataPrivate.h"

// Apple documents the names. The ID3 keys are the frame names of the ID3 v2.3 and v2.4 standards (id3.org).
// No document gives the other values. Key spaces, formats, common keys and identifiers are only handed between an
// app and this framework, so their own names stand in for them. An identifier is its key space, a slash and the key
AVMetadataKeySpace const AVMetadataKeySpaceCommon = @"AVMetadataKeySpaceCommon";
AVMetadataKeySpace const AVMetadataKeySpaceAudioFile = @"AVMetadataKeySpaceAudioFile";
AVMetadataKeySpace const AVMetadataKeySpaceHLSDateRange = @"AVMetadataKeySpaceHLSDateRange";
AVMetadataKeySpace const AVMetadataKeySpaceiTunes = @"AVMetadataKeySpaceiTunes";
AVMetadataKeySpace const AVMetadataKeySpaceIcy = @"AVMetadataKeySpaceIcy";
AVMetadataKeySpace const AVMetadataKeySpaceID3 = @"AVMetadataKeySpaceID3";
AVMetadataKeySpace const AVMetadataKeySpaceISOUserData = @"AVMetadataKeySpaceISOUserData";
AVMetadataKeySpace const AVMetadataKeySpaceQuickTimeMetadata = @"AVMetadataKeySpaceQuickTimeMetadata";
AVMetadataKeySpace const AVMetadataKeySpaceQuickTimeUserData = @"AVMetadataKeySpaceQuickTimeUserData";
AVMetadataFormat const AVMetadataFormatHLSMetadata = @"AVMetadataFormatHLSMetadata";
AVMetadataFormat const AVMetadataFormatiTunesMetadata = @"AVMetadataFormatiTunesMetadata";
AVMetadataFormat const AVMetadataFormatID3Metadata = @"AVMetadataFormatID3Metadata";
AVMetadataFormat const AVMetadataFormatISOUserData = @"AVMetadataFormatISOUserData";
AVMetadataFormat const AVMetadataFormatQuickTimeMetadata = @"AVMetadataFormatQuickTimeMetadata";
AVMetadataFormat const AVMetadataFormatQuickTimeUserData = @"AVMetadataFormatQuickTimeUserData";
AVMetadataFormat const AVMetadataFormatUnknown = @"AVMetadataFormatUnknown";
AVMetadataExtraAttributeKey const AVMetadataExtraAttributeInfoKey = @"AVMetadataExtraAttributeInfoKey";
AVMetadataKey const AVMetadataCommonKeyAccessibilityDescription = @"AVMetadataCommonKeyAccessibilityDescription";
AVMetadataKey const AVMetadataCommonKeyAlbumName = @"AVMetadataCommonKeyAlbumName";
AVMetadataKey const AVMetadataCommonKeyArtist = @"AVMetadataCommonKeyArtist";
AVMetadataKey const AVMetadataCommonKeyArtwork = @"AVMetadataCommonKeyArtwork";
AVMetadataKey const AVMetadataCommonKeyAuthor = @"AVMetadataCommonKeyAuthor";
AVMetadataKey const AVMetadataCommonKeyContributor = @"AVMetadataCommonKeyContributor";
AVMetadataKey const AVMetadataCommonKeyCopyrights = @"AVMetadataCommonKeyCopyrights";
AVMetadataKey const AVMetadataCommonKeyCreationDate = @"AVMetadataCommonKeyCreationDate";
AVMetadataKey const AVMetadataCommonKeyCreator = @"AVMetadataCommonKeyCreator";
AVMetadataKey const AVMetadataCommonKeyDescription = @"AVMetadataCommonKeyDescription";
AVMetadataKey const AVMetadataCommonKeyFormat = @"AVMetadataCommonKeyFormat";
AVMetadataKey const AVMetadataCommonKeyIdentifier = @"AVMetadataCommonKeyIdentifier";
AVMetadataKey const AVMetadataCommonKeyLanguage = @"AVMetadataCommonKeyLanguage";
AVMetadataKey const AVMetadataCommonKeyLastModifiedDate = @"AVMetadataCommonKeyLastModifiedDate";
AVMetadataKey const AVMetadataCommonKeyLocation = @"AVMetadataCommonKeyLocation";
AVMetadataKey const AVMetadataCommonKeyMake = @"AVMetadataCommonKeyMake";
AVMetadataKey const AVMetadataCommonKeyModel = @"AVMetadataCommonKeyModel";
AVMetadataKey const AVMetadataCommonKeyPublisher = @"AVMetadataCommonKeyPublisher";
AVMetadataKey const AVMetadataCommonKeyRelation = @"AVMetadataCommonKeyRelation";
AVMetadataKey const AVMetadataCommonKeySoftware = @"AVMetadataCommonKeySoftware";
AVMetadataKey const AVMetadataCommonKeySource = @"AVMetadataCommonKeySource";
AVMetadataKey const AVMetadataCommonKeySubject = @"AVMetadataCommonKeySubject";
AVMetadataKey const AVMetadataCommonKeyTitle = @"AVMetadataCommonKeyTitle";
AVMetadataKey const AVMetadataCommonKeyType = @"AVMetadataCommonKeyType";
AVMetadataIdentifier const AVMetadataCommonIdentifierAccessibilityDescription = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeyAccessibilityDescription";
AVMetadataIdentifier const AVMetadataCommonIdentifierAlbumName = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeyAlbumName";
AVMetadataIdentifier const AVMetadataCommonIdentifierArtist = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeyArtist";
AVMetadataIdentifier const AVMetadataCommonIdentifierArtwork = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeyArtwork";
AVMetadataIdentifier const AVMetadataCommonIdentifierAssetIdentifier = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeyIdentifier";
AVMetadataIdentifier const AVMetadataCommonIdentifierAuthor = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeyAuthor";
AVMetadataIdentifier const AVMetadataCommonIdentifierContributor = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeyContributor";
AVMetadataIdentifier const AVMetadataCommonIdentifierCopyrights = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeyCopyrights";
AVMetadataIdentifier const AVMetadataCommonIdentifierCreationDate = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeyCreationDate";
AVMetadataIdentifier const AVMetadataCommonIdentifierCreator = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeyCreator";
AVMetadataIdentifier const AVMetadataCommonIdentifierDescription = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeyDescription";
AVMetadataIdentifier const AVMetadataCommonIdentifierFormat = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeyFormat";
AVMetadataIdentifier const AVMetadataCommonIdentifierLanguage = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeyLanguage";
AVMetadataIdentifier const AVMetadataCommonIdentifierLastModifiedDate = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeyLastModifiedDate";
AVMetadataIdentifier const AVMetadataCommonIdentifierLocation = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeyLocation";
AVMetadataIdentifier const AVMetadataCommonIdentifierMake = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeyMake";
AVMetadataIdentifier const AVMetadataCommonIdentifierModel = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeyModel";
AVMetadataIdentifier const AVMetadataCommonIdentifierPublisher = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeyPublisher";
AVMetadataIdentifier const AVMetadataCommonIdentifierRelation = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeyRelation";
AVMetadataIdentifier const AVMetadataCommonIdentifierSoftware = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeySoftware";
AVMetadataIdentifier const AVMetadataCommonIdentifierSource = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeySource";
AVMetadataIdentifier const AVMetadataCommonIdentifierSubject = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeySubject";
AVMetadataIdentifier const AVMetadataCommonIdentifierTitle = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeyTitle";
AVMetadataIdentifier const AVMetadataCommonIdentifierType = @"AVMetadataKeySpaceCommon/AVMetadataCommonKeyType";
AVMetadataKey const AVMetadataID3MetadataKeyAlbumSortOrder = @"TSOA";
AVMetadataKey const AVMetadataID3MetadataKeyAlbumTitle = @"TALB";
AVMetadataKey const AVMetadataID3MetadataKeyAttachedPicture = @"APIC";
AVMetadataKey const AVMetadataID3MetadataKeyAudioEncryption = @"AENC";
AVMetadataKey const AVMetadataID3MetadataKeyAudioSeekPointIndex = @"ASPI";
AVMetadataKey const AVMetadataID3MetadataKeyBand = @"TPE2";
AVMetadataKey const AVMetadataID3MetadataKeyBeatsPerMinute = @"TBPM";
AVMetadataKey const AVMetadataID3MetadataKeyComments = @"COMM";
AVMetadataKey const AVMetadataID3MetadataKeyCommercial = @"COMR";
AVMetadataKey const AVMetadataID3MetadataKeyCommercialInformation = @"WCOM";
AVMetadataKey const AVMetadataID3MetadataKeyComposer = @"TCOM";
AVMetadataKey const AVMetadataID3MetadataKeyConductor = @"TPE3";
AVMetadataKey const AVMetadataID3MetadataKeyContentGroupDescription = @"TIT1";
AVMetadataKey const AVMetadataID3MetadataKeyContentType = @"TCON";
AVMetadataKey const AVMetadataID3MetadataKeyCopyright = @"TCOP";
AVMetadataKey const AVMetadataID3MetadataKeyCopyrightInformation = @"WCOP";
AVMetadataKey const AVMetadataID3MetadataKeyDate = @"TDAT";
AVMetadataKey const AVMetadataID3MetadataKeyEncodedBy = @"TENC";
AVMetadataKey const AVMetadataID3MetadataKeyEncodedWith = @"TSSE";
AVMetadataKey const AVMetadataID3MetadataKeyEncodingTime = @"TDEN";
AVMetadataKey const AVMetadataID3MetadataKeyEncryption = @"ENCR";
AVMetadataKey const AVMetadataID3MetadataKeyEqualization = @"EQUA";
AVMetadataKey const AVMetadataID3MetadataKeyEqualization2 = @"EQU2";
AVMetadataKey const AVMetadataID3MetadataKeyEventTimingCodes = @"ETCO";
AVMetadataKey const AVMetadataID3MetadataKeyFileOwner = @"TOWN";
AVMetadataKey const AVMetadataID3MetadataKeyFileType = @"TFLT";
AVMetadataKey const AVMetadataID3MetadataKeyGeneralEncapsulatedObject = @"GEOB";
AVMetadataKey const AVMetadataID3MetadataKeyGroupIdentifier = @"GRID";
AVMetadataKey const AVMetadataID3MetadataKeyInitialKey = @"TKEY";
AVMetadataKey const AVMetadataID3MetadataKeyInternationalStandardRecordingCode = @"TSRC";
AVMetadataKey const AVMetadataID3MetadataKeyInternetRadioStationName = @"TRSN";
AVMetadataKey const AVMetadataID3MetadataKeyInternetRadioStationOwner = @"TRSO";
AVMetadataKey const AVMetadataID3MetadataKeyInvolvedPeopleList_v23 = @"IPLS";
AVMetadataKey const AVMetadataID3MetadataKeyInvolvedPeopleList_v24 = @"TIPL";
AVMetadataKey const AVMetadataID3MetadataKeyLanguage = @"TLAN";
AVMetadataKey const AVMetadataID3MetadataKeyLeadPerformer = @"TPE1";
AVMetadataKey const AVMetadataID3MetadataKeyLength = @"TLEN";
AVMetadataKey const AVMetadataID3MetadataKeyLink = @"LINK";
AVMetadataKey const AVMetadataID3MetadataKeyLyricist = @"TEXT";
AVMetadataKey const AVMetadataID3MetadataKeyMediaType = @"TMED";
AVMetadataKey const AVMetadataID3MetadataKeyModifiedBy = @"TPE4";
AVMetadataKey const AVMetadataID3MetadataKeyMood = @"TMOO";
AVMetadataKey const AVMetadataID3MetadataKeyMPEGLocationLookupTable = @"MLLT";
AVMetadataKey const AVMetadataID3MetadataKeyMusicCDIdentifier = @"MCDI";
AVMetadataKey const AVMetadataID3MetadataKeyMusicianCreditsList = @"TMCL";
AVMetadataKey const AVMetadataID3MetadataKeyOfficialArtistWebpage = @"WOAR";
AVMetadataKey const AVMetadataID3MetadataKeyOfficialAudioFileWebpage = @"WOAF";
AVMetadataKey const AVMetadataID3MetadataKeyOfficialAudioSourceWebpage = @"WOAS";
AVMetadataKey const AVMetadataID3MetadataKeyOfficialInternetRadioStationHomepage = @"WORS";
AVMetadataKey const AVMetadataID3MetadataKeyOfficialPublisherWebpage = @"WPUB";
AVMetadataKey const AVMetadataID3MetadataKeyOriginalAlbumTitle = @"TOAL";
AVMetadataKey const AVMetadataID3MetadataKeyOriginalArtist = @"TOPE";
AVMetadataKey const AVMetadataID3MetadataKeyOriginalFilename = @"TOFN";
AVMetadataKey const AVMetadataID3MetadataKeyOriginalLyricist = @"TOLY";
AVMetadataKey const AVMetadataID3MetadataKeyOriginalReleaseTime = @"TDOR";
AVMetadataKey const AVMetadataID3MetadataKeyOriginalReleaseYear = @"TORY";
AVMetadataKey const AVMetadataID3MetadataKeyOwnership = @"OWNE";
AVMetadataKey const AVMetadataID3MetadataKeyPartOfASet = @"TPOS";
AVMetadataKey const AVMetadataID3MetadataKeyPayment = @"WPAY";
AVMetadataKey const AVMetadataID3MetadataKeyPerformerSortOrder = @"TSOP";
AVMetadataKey const AVMetadataID3MetadataKeyPlayCounter = @"PCNT";
AVMetadataKey const AVMetadataID3MetadataKeyPlaylistDelay = @"TDLY";
AVMetadataKey const AVMetadataID3MetadataKeyPopularimeter = @"POPM";
AVMetadataKey const AVMetadataID3MetadataKeyPositionSynchronization = @"POSS";
AVMetadataKey const AVMetadataID3MetadataKeyPrivate = @"PRIV";
AVMetadataKey const AVMetadataID3MetadataKeyProducedNotice = @"TPRO";
AVMetadataKey const AVMetadataID3MetadataKeyPublisher = @"TPUB";
AVMetadataKey const AVMetadataID3MetadataKeyRecommendedBufferSize = @"RBUF";
AVMetadataKey const AVMetadataID3MetadataKeyRecordingDates = @"TRDA";
AVMetadataKey const AVMetadataID3MetadataKeyRecordingTime = @"TDRC";
AVMetadataKey const AVMetadataID3MetadataKeyRelativeVolumeAdjustment = @"RVAD";
AVMetadataKey const AVMetadataID3MetadataKeyRelativeVolumeAdjustment2 = @"RVA2";
AVMetadataKey const AVMetadataID3MetadataKeyReleaseTime = @"TDRL";
AVMetadataKey const AVMetadataID3MetadataKeyReverb = @"RVRB";
AVMetadataKey const AVMetadataID3MetadataKeySeek = @"SEEK";
AVMetadataKey const AVMetadataID3MetadataKeySetSubtitle = @"TSST";
AVMetadataKey const AVMetadataID3MetadataKeySignature = @"SIGN";
AVMetadataKey const AVMetadataID3MetadataKeySize = @"TSIZ";
AVMetadataKey const AVMetadataID3MetadataKeySubTitle = @"TIT3";
AVMetadataKey const AVMetadataID3MetadataKeySynchronizedLyric = @"SYLT";
AVMetadataKey const AVMetadataID3MetadataKeySynchronizedTempoCodes = @"SYTC";
AVMetadataKey const AVMetadataID3MetadataKeyTaggingTime = @"TDTG";
AVMetadataKey const AVMetadataID3MetadataKeyTermsOfUse = @"USER";
AVMetadataKey const AVMetadataID3MetadataKeyTime = @"TIME";
AVMetadataKey const AVMetadataID3MetadataKeyTitleDescription = @"TIT2";
AVMetadataKey const AVMetadataID3MetadataKeyTitleSortOrder = @"TSOT";
AVMetadataKey const AVMetadataID3MetadataKeyTrackNumber = @"TRCK";
AVMetadataKey const AVMetadataID3MetadataKeyUniqueFileIdentifier = @"UFID";
AVMetadataKey const AVMetadataID3MetadataKeyUnsynchronizedLyric = @"USLT";
AVMetadataKey const AVMetadataID3MetadataKeyUserText = @"TXXX";
AVMetadataKey const AVMetadataID3MetadataKeyUserURL = @"WXXX";
AVMetadataKey const AVMetadataID3MetadataKeyYear = @"TYER";
AVMetadataKey const AVMetadataID3MetadataKeyCommerical = @"COMR";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataAlbumSortOrder = @"AVMetadataKeySpaceID3/TSOA";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataAlbumTitle = @"AVMetadataKeySpaceID3/TALB";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataAttachedPicture = @"AVMetadataKeySpaceID3/APIC";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataAudioEncryption = @"AVMetadataKeySpaceID3/AENC";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataAudioSeekPointIndex = @"AVMetadataKeySpaceID3/ASPI";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataBand = @"AVMetadataKeySpaceID3/TPE2";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataBeatsPerMinute = @"AVMetadataKeySpaceID3/TBPM";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataComments = @"AVMetadataKeySpaceID3/COMM";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataCommercial = @"AVMetadataKeySpaceID3/COMR";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataCommercialInformation = @"AVMetadataKeySpaceID3/WCOM";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataComposer = @"AVMetadataKeySpaceID3/TCOM";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataConductor = @"AVMetadataKeySpaceID3/TPE3";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataContentGroupDescription = @"AVMetadataKeySpaceID3/TIT1";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataContentType = @"AVMetadataKeySpaceID3/TCON";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataCopyright = @"AVMetadataKeySpaceID3/TCOP";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataCopyrightInformation = @"AVMetadataKeySpaceID3/WCOP";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataDate = @"AVMetadataKeySpaceID3/TDAT";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataEncodedBy = @"AVMetadataKeySpaceID3/TENC";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataEncodedWith = @"AVMetadataKeySpaceID3/TSSE";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataEncodingTime = @"AVMetadataKeySpaceID3/TDEN";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataEncryption = @"AVMetadataKeySpaceID3/ENCR";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataEqualization = @"AVMetadataKeySpaceID3/EQUA";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataEqualization2 = @"AVMetadataKeySpaceID3/EQU2";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataEventTimingCodes = @"AVMetadataKeySpaceID3/ETCO";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataFileOwner = @"AVMetadataKeySpaceID3/TOWN";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataFileType = @"AVMetadataKeySpaceID3/TFLT";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataGeneralEncapsulatedObject = @"AVMetadataKeySpaceID3/GEOB";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataGroupIdentifier = @"AVMetadataKeySpaceID3/GRID";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataInitialKey = @"AVMetadataKeySpaceID3/TKEY";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataInternationalStandardRecordingCode = @"AVMetadataKeySpaceID3/TSRC";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataInternetRadioStationName = @"AVMetadataKeySpaceID3/TRSN";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataInternetRadioStationOwner = @"AVMetadataKeySpaceID3/TRSO";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataInvolvedPeopleList_v23 = @"AVMetadataKeySpaceID3/IPLS";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataInvolvedPeopleList_v24 = @"AVMetadataKeySpaceID3/TIPL";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataLanguage = @"AVMetadataKeySpaceID3/TLAN";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataLeadPerformer = @"AVMetadataKeySpaceID3/TPE1";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataLength = @"AVMetadataKeySpaceID3/TLEN";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataLink = @"AVMetadataKeySpaceID3/LINK";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataLyricist = @"AVMetadataKeySpaceID3/TEXT";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataMediaType = @"AVMetadataKeySpaceID3/TMED";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataModifiedBy = @"AVMetadataKeySpaceID3/TPE4";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataMood = @"AVMetadataKeySpaceID3/TMOO";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataMPEGLocationLookupTable = @"AVMetadataKeySpaceID3/MLLT";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataMusicCDIdentifier = @"AVMetadataKeySpaceID3/MCDI";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataMusicianCreditsList = @"AVMetadataKeySpaceID3/TMCL";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataOfficialArtistWebpage = @"AVMetadataKeySpaceID3/WOAR";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataOfficialAudioFileWebpage = @"AVMetadataKeySpaceID3/WOAF";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataOfficialAudioSourceWebpage = @"AVMetadataKeySpaceID3/WOAS";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataOfficialInternetRadioStationHomepage = @"AVMetadataKeySpaceID3/WORS";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataOfficialPublisherWebpage = @"AVMetadataKeySpaceID3/WPUB";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataOriginalAlbumTitle = @"AVMetadataKeySpaceID3/TOAL";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataOriginalArtist = @"AVMetadataKeySpaceID3/TOPE";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataOriginalFilename = @"AVMetadataKeySpaceID3/TOFN";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataOriginalLyricist = @"AVMetadataKeySpaceID3/TOLY";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataOriginalReleaseTime = @"AVMetadataKeySpaceID3/TDOR";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataOriginalReleaseYear = @"AVMetadataKeySpaceID3/TORY";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataOwnership = @"AVMetadataKeySpaceID3/OWNE";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataPartOfASet = @"AVMetadataKeySpaceID3/TPOS";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataPayment = @"AVMetadataKeySpaceID3/WPAY";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataPerformerSortOrder = @"AVMetadataKeySpaceID3/TSOP";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataPlayCounter = @"AVMetadataKeySpaceID3/PCNT";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataPlaylistDelay = @"AVMetadataKeySpaceID3/TDLY";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataPopularimeter = @"AVMetadataKeySpaceID3/POPM";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataPositionSynchronization = @"AVMetadataKeySpaceID3/POSS";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataPrivate = @"AVMetadataKeySpaceID3/PRIV";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataProducedNotice = @"AVMetadataKeySpaceID3/TPRO";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataPublisher = @"AVMetadataKeySpaceID3/TPUB";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataRecommendedBufferSize = @"AVMetadataKeySpaceID3/RBUF";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataRecordingDates = @"AVMetadataKeySpaceID3/TRDA";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataRecordingTime = @"AVMetadataKeySpaceID3/TDRC";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataRelativeVolumeAdjustment = @"AVMetadataKeySpaceID3/RVAD";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataRelativeVolumeAdjustment2 = @"AVMetadataKeySpaceID3/RVA2";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataReleaseTime = @"AVMetadataKeySpaceID3/TDRL";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataReverb = @"AVMetadataKeySpaceID3/RVRB";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataSeek = @"AVMetadataKeySpaceID3/SEEK";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataSetSubtitle = @"AVMetadataKeySpaceID3/TSST";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataSignature = @"AVMetadataKeySpaceID3/SIGN";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataSize = @"AVMetadataKeySpaceID3/TSIZ";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataSubTitle = @"AVMetadataKeySpaceID3/TIT3";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataSynchronizedLyric = @"AVMetadataKeySpaceID3/SYLT";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataSynchronizedTempoCodes = @"AVMetadataKeySpaceID3/SYTC";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataTaggingTime = @"AVMetadataKeySpaceID3/TDTG";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataTermsOfUse = @"AVMetadataKeySpaceID3/USER";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataTime = @"AVMetadataKeySpaceID3/TIME";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataTitleDescription = @"AVMetadataKeySpaceID3/TIT2";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataTitleSortOrder = @"AVMetadataKeySpaceID3/TSOT";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataTrackNumber = @"AVMetadataKeySpaceID3/TRCK";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataUniqueFileIdentifier = @"AVMetadataKeySpaceID3/UFID";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataUnsynchronizedLyric = @"AVMetadataKeySpaceID3/USLT";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataUserText = @"AVMetadataKeySpaceID3/TXXX";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataUserURL = @"AVMetadataKeySpaceID3/WXXX";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataYear = @"AVMetadataKeySpaceID3/TYER";
AVMetadataIdentifier const AVMetadataIdentifierID3MetadataCommerical = @"AVMetadataKeySpaceID3/COMR";

// only the frames whose description in the standard says the same as the common key
static NSDictionary *CommonKeys(void)
{
    static NSDictionary *keys;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        keys = [[NSDictionary alloc] initWithObjectsAndKeys:AVMetadataCommonKeyTitle, @"TIT2", AVMetadataCommonKeyAlbumName, @"TALB",
            AVMetadataCommonKeyArtist, @"TPE1", AVMetadataCommonKeyPublisher, @"TPUB",
            AVMetadataCommonKeyCopyrights, @"TCOP", AVMetadataCommonKeyType, @"TCON", AVMetadataCommonKeyArtwork, @"APIC", nil];
    });
    return keys;
}

@implementation AVMetadataItem

- (instancetype)_initWithKey:(NSString *)key value:(id)value extra:(NSDictionary *)extra
{
    if ((self = [super init])) {
        _keySpace = [AVMetadataKeySpaceID3 copy];
        _key = [key copy];
        _value = [value copy];
        _extraAttributes = [extra copy];
    }
    return self;
}

- (void)dealloc
{
    [_keySpace release];
    [_key release];
    [_value release];
    [_extraAttributes release];
    [super dealloc];
}

- (id)copyWithZone:(NSZone *)zone { return [self retain]; }
- (AVMetadataKeySpace)keySpace { return _keySpace; }
- (id)key { return _key; }
- (id)value { return _value; }
- (NSDictionary *)extraAttributes { return _extraAttributes; }
- (AVMetadataKey)commonKey { return [CommonKeys() objectForKey:_key]; }
- (AVMetadataIdentifier)identifier { return [AVMetadataItem identifierForKey:_key keySpace:_keySpace]; }
- (NSString *)stringValue { return [_value isKindOfClass:[NSString class]] ? _value : nil; }
- (NSData *)dataValue { return [_value isKindOfClass:[NSData class]] ? _value : nil; }

- (NSNumber *)numberValue
{
    NSString *text = [self stringValue];
    NSScanner *scanner = text != nil ? [NSScanner scannerWithString:text] : nil;
    double number;

    return [scanner scanDouble:&number] && [scanner isAtEnd] ? [NSNumber numberWithDouble:number] : nil;
}

- (NSString *)description
{
    return [NSString stringWithFormat:@"<%@: %p, identifier=%@, commonKey=%@, value=%@>", [self class], self, [self identifier], [self commonKey],
        [self dataValue] != nil ? [NSString stringWithFormat:@"%lu bytes", (unsigned long)[_value length]] : _value];
}

+ (AVMetadataIdentifier)identifierForKey:(id)key keySpace:(AVMetadataKeySpace)keySpace
{
    return key != nil && keySpace != nil ? [NSString stringWithFormat:@"%@/%@", keySpace, key] : nil;
}

+ (AVMetadataKeySpace)keySpaceForIdentifier:(AVMetadataIdentifier)identifier
{
    NSRange slash = [identifier rangeOfString:@"/"];

    return slash.length != 0 ? [identifier substringToIndex:slash.location] : nil;
}

+ (id)keyForIdentifier:(AVMetadataIdentifier)identifier
{
    NSRange slash = [identifier rangeOfString:@"/"];

    return slash.length != 0 ? [identifier substringFromIndex:NSMaxRange(slash)] : nil;
}

// nil for the key or the key space means any
+ (NSArray *)metadataItemsFromArray:(NSArray *)items withKey:(id)key keySpace:(AVMetadataKeySpace)keySpace
{
    NSMutableArray *result = [NSMutableArray array];
    BOOL common = [keySpace isEqual:AVMetadataKeySpaceCommon];
    AVMetadataItem *item;

    for (item in items) {
        id its = common ? [item commonKey] : [item key];

        if (its != nil && (keySpace == nil || common || [keySpace isEqual:[item keySpace]]) && (key == nil || [key isEqual:its]))
            [result addObject:item];
    }
    return result;
}

+ (NSArray *)metadataItemsFromArray:(NSArray *)items filteredByIdentifier:(AVMetadataIdentifier)identifier
{
    return [self metadataItemsFromArray:items withKey:[self keyForIdentifier:identifier] keySpace:[self keySpaceForIdentifier:identifier]];
}

@end

static size_t Number(const uint8_t *p, int bits)
{
    return (size_t)p[0] << 3 * bits | (size_t)p[1] << 2 * bits | (size_t)p[2] << bits | p[3];
}

// the length of a string in one of the four ID3 encodings, without its terminator
static size_t TextLength(int encoding, const uint8_t *p, size_t size)
{
    size_t i;

    if (encoding == 0 || encoding == 3)
        return strnlen((const char *)p, size);
    for (i = 0; i + 1 < size; i += 2)
        if (p[i] == 0 && p[i + 1] == 0)
            return i;
    return size;
}

static NSString *Text(int encoding, const uint8_t *p, size_t size)
{
    static const NSStringEncoding encodings[] = { NSISOLatin1StringEncoding, NSUTF16StringEncoding, NSUTF16BigEndianStringEncoding, NSUTF8StringEncoding };

    if (encoding < 0 || encoding > 3)
        return nil;
    return [[[NSString alloc] initWithBytes:p length:TextLength(encoding, p, size) encoding:encodings[encoding]] autorelease];
}

static AVMetadataItem *Frame(NSString *name, const uint8_t *p, size_t size)
{
    int encoding = size > 0 ? p[0] : 0, wide = encoding == 1 || encoding == 2 ? 2 : 1;
    unichar kind = [name characterAtIndex:0];
    NSMutableDictionary *extra = [NSMutableDictionary dictionary];
    id value = nil;
    size_t at = 1, length;

    if (kind == 'T' && ![name isEqual:@"TXXX"])
        value = size > 1 ? Text(encoding, p + 1, size - 1) : @"";
    else if (kind == 'W' && ![name isEqual:@"WXXX"])
        value = Text(0, p, size);
    else if ([name isEqual:@"TXXX"] || [name isEqual:@"WXXX"] || [name isEqual:@"COMM"] || [name isEqual:@"USLT"]) {
        // an encoding, a language for the last two, a description, then the text
        if (kind != 'T' && kind != 'W')
            at += 3;
        if (at > size)
            return nil;
        length = TextLength(encoding, p + at, size - at);
        if (at + length + wide > size)
            return nil;
        if (Text(encoding, p + at, length) != nil)
            [extra setObject:Text(encoding, p + at, length) forKey:AVMetadataExtraAttributeInfoKey];
        at += length + wide;
        value = Text(kind == 'W' ? 0 : encoding, p + at, size - at);
    }
    else if ([name isEqual:@"APIC"]) {
        // an encoding, a MIME type, a picture type, a description, then the picture
        if (size < 1)
            return nil;
        at += strnlen((const char *)p + at, size - at) + 2;
        if (at > size)
            return nil;
        at += TextLength(encoding, p + at, size - at) + wide;
        if (at > size)
            return nil;
        value = [NSData dataWithBytes:p + at length:size - at];
    }
    else
        value = [NSData dataWithBytes:p length:size];
    return value != nil ? [[[AVMetadataItem alloc] _initWithKey:name value:value extra:extra] autorelease] : nil;
}

static NSData *Synchronised(const uint8_t *p, size_t size)
{
    NSMutableData *data = [NSMutableData dataWithLength:size];
    uint8_t *to = [data mutableBytes];
    size_t i, n = 0;

    for (i = 0; i < size; i++) {
        to[n++] = p[i];
        if (p[i] == 0xff && i + 1 < size && p[i + 1] == 0)
            i++;
    }
    [data setLength:n];
    return data;
}

NSArray *AVMetadataItemsOfFile(NSURL *url)
{
    NSMutableArray *items = [NSMutableArray array];
    NSFileHandle *file = [url isFileURL] ? [NSFileHandle fileHandleForReadingAtPath:[url path]] : nil;
    NSData *data = [file readDataOfLength:10];
    const uint8_t *p = [data bytes];
    size_t size, at = 0;
    int version, flags;

    // versions 2.3 and 2.4, the older 2.2 has other frame names
    if ([data length] < 10 || memcmp(p, "ID3", 3) != 0 || (p[3] != 3 && p[3] != 4))
        return items;
    version = p[3], flags = p[5];
    data = [file readDataOfLength:Number(p + 6, 7)];
    if (version == 3 && (flags & 0x80))
        data = Synchronised([data bytes], [data length]);
    p = [data bytes], size = [data length];
    if ((flags & 0x40) && size >= 4)
        at = version == 4 ? Number(p, 7) : Number(p, 8) + 4;
    while (at + 10 <= size && p[at] >= 'A' && p[at] <= 'Z') {
        const uint8_t *body = p + at + 10;
        size_t length = Number(p + at + 4, version == 4 ? 7 : 8);
        int format = p[at + 9];
        NSString *name = [[[NSString alloc] initWithBytes:p + at length:4 encoding:NSASCIIStringEncoding] autorelease];
        AVMetadataItem *item = nil;

        if (length > size - at - 10)
            break;
        at += 10 + length;
        // compressed and encrypted frames are left out
        if (name == nil || (format & (version == 4 ? 0x0c : 0xc0)))
            continue;
        if (format & (version == 4 ? 0x40 : 0x20)) {
            if (length < 1)
                continue;
            body++, length--;
        }
        if (version == 4 && (format & 0x01)) {
            if (length < 4)
                continue;
            body += 4, length -= 4;
        }
        if (version == 4 && (format & 0x02)) {
            NSData *plain = Synchronised(body, length);

            item = Frame(name, [plain bytes], [plain length]);
        }
        else
            item = Frame(name, body, length);
        if (item != nil)
            [items addObject:item];
    }
    return items;
}
