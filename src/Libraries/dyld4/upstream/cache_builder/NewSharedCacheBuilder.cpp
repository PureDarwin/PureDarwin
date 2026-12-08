/* -*- mode: C++; c-basic-offset: 4; indent-tabs-mode: nil -*-
 *
 * Copyright (c) 2014 Apple Inc. All rights reserved.
 *
 * @APPLE_LICENSE_HEADER_START@
 *
 * This file contains Original Code and/or Modifications of Original Code
 * as defined in and that are subject to the Apple Public Source License
 * Version 2.0 (the 'License'). You may not use this file except in
 * compliance with the License. Please obtain a copy of the License at
 * http://www.opensource.apple.com/apsl/ and read it before using this
 * file.
 *
 * The Original Code and all software distributed under the License are
 * distributed on an 'AS IS' basis, WITHOUT WARRANTY OF ANY KIND, EITHER
 * EXPRESS OR IMPLIED, AND APPLE HEREBY DISCLAIMS ALL SUCH WARRANTIES,
 * INCLUDING WITHOUT LIMITATION, ANY WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE, QUIET ENJOYMENT OR NON-INFRINGEMENT.
 * Please see the License for the specific language governing rights and
 * limitations under the License.
 *
 * @APPLE_LICENSE_HEADER_END@
 */

#include "Defines.h"
#include "NewSharedCacheBuilder.h"
#include "MachOFile.h"
#include "NewAdjustDylibSegments.h"
#include "CacheDylib.h"
#include "ClosureFileSystem.h"
#include "JSONReader.h"
#include "JSONWriter.h"
#include "StringUtils.h"
#include "Array.h"
#include "DyldSharedCache.h"
#include "dyld_cache_format.h"
#include "OptimizerObjC.h"
#include "ObjCVisitor.h"
#include "Trie.hpp"
#include "JustInTimeLoader.h"
#include "OptimizerObjC.h"
#include "OptimizerSwift.h"
#include "Platform.h"
#include "PrebuiltLoader.h"
#include "DyldProcessConfig.h"
#include "DyldRuntimeState.h"
#include "SwiftVisitor.h"
#include "ParallelUtils.h"
#include "CString.h"
#include "Version32.h"
#include "ExternalGenericMetadataBuilderImport.h"
#include "SnapshotShared.h"
#include "AAREncoder.h"
#include <SharedCacheLinker/SharedCacheLinker.h>
#include "ThreadLocalVariables.h"
#include "Algorithm.h"

// mach_o
#include "ExportsTrie.h"
#include "Header.h"
#include "Image.h"
#include "Misc.h"

// FIXME: Remove this once we don't write to the old objc header struct.  See emitObjCOptsHeader()
#include "objc-shared-cache.h"

#include <_simple.h>
#include <list>
#include <mach-o/nlist.h>
#include <sstream>
#include <sys/fcntl.h>
#include <sys/stat.h>
#include <unordered_set>

using dyld3::MachOFile;

using dyld4::JustInTimeLoader;
using dyld4::KernelArgs;
using dyld4::Loader;
using dyld4::ProcessConfig;
using dyld4::RuntimeLocks;
using dyld4::RuntimeState;
using dyld4::SyscallDelegate;
using dyld4::RuntimeLocks;

using lsl::Allocator;

using mach_o::Header;
using mach_o::Platform;
using mach_o::Image;
using mach_o::ExportsTrie;
using mach_o::Symbol;
using mach_o::LinkedDylibAttributes;
using mach_o::Version32;
using error::Error;

using metadata_visitor::SwiftConformance;
using metadata_visitor::SwiftVisitor;

using namespace cache_builder;
using namespace error;

//
// MARK: --- SharedCacheBuilder setup methods ---
//

SharedCacheBuilder::SharedCacheBuilder(BuilderOptions& options, const dyld3::closure::FileSystem& fileSystem)
    : options(options)
    , fileSystem(fileSystem)
    , config(options)
{
}

void SharedCacheBuilder::forEachWarning(void (^callback)(const std::string_view& str)) const
{
    for ( const InputFile& inputFile : this->allInputFiles ) {
        if ( inputFile.hasError() ) {
            // Note, don't change the form of this message without checking in with MRM, as they
            // parse it.  We really need to add structured errors/warnings some time
            std::string reason = "Dylib located at '" + inputFile.path + "' not placed in shared cache because: ";
            for ( const error::Error& err : inputFile.getErrors() )
                callback(reason + err.message());
        }
    }

    for ( const std::string& warning : this->warnings )
        callback(warning);
}

void SharedCacheBuilder::forEachError(void (^callback)(const std::string_view& str)) const
{
    for ( const std::string& str : this->errors ) {
        callback(str);
    }
}

void SharedCacheBuilder::forEachCacheDylib(void (^callback)(const std::string_view& path)) const
{
    for ( const CacheDylib& cacheDylib : this->cacheDylibs ) {
        // skip Swift prespecialized dylib if it's been built
        // it's synthesized by the builder, so mrm doesn't need to remove it
        if ( swiftPrespecializedDylib && &cacheDylib == swiftPrespecializedDylib )
            continue;

        // Note this has to return the path, not the install name, as MRM uses this to delete
        // the path from disk
        callback(cacheDylib.inputFile->path);
    }
}

void SharedCacheBuilder::forEachCacheSymlink(void (^callback)(const std::string_view& path)) const
{
    for ( const auto& aliasAndRealPath : this->dylibAliases ) {
        callback(aliasAndRealPath.first);
    }
}

struct DylibSizes
{
    uint64_t textSegment        = 0;
    uint64_t dataSegment        = 0;
    uint64_t dataConstSegment   = 0;
    uint64_t dataDirtySegment   = 0;
    uint64_t authSegment        = 0;
    uint64_t authConstSegment   = 0;
    uint64_t linkeditSegment    = 0;

    // any other segment not in the above
    uint64_t otherSegment       = 0;

    // Just the __TEXT __text section
    uint64_t textSection        = 0;

    // parts of the linkedit
    uint64_t exportTrie         = 0;
    uint64_t symbolTable        = 0;
    uint64_t symbolStrings      = 0;
};

static DylibSizes getDylibSizes(std::span<const SubCache> subCaches,
                                std::span<const CacheDylib> cacheDylibs)
{
    __block DylibSizes dylibSizes;
    __block std::unordered_set<uint64_t> linkeditSizes;

    // segment sizes
    for ( const CacheDylib& cacheDylib : cacheDylibs ) {
        cacheDylib.cacheHdr->forEachSegment(^(const Header::SegmentInfo& info, bool& stop) {
            if ( info.segmentName == "__TEXT" )
                dylibSizes.textSegment += info.vmsize;
            else if ( info.segmentName == "__DATA" )
                dylibSizes.dataSegment += info.vmsize;
            else if ( info.segmentName == "__DATA_CONST" )
                dylibSizes.dataConstSegment += info.vmsize;
            else if ( info.segmentName == "__DATA_DIRTY" )
                dylibSizes.dataDirtySegment += info.vmsize;
            else if ( info.segmentName == "__AUTH" )
                dylibSizes.authSegment += info.vmsize;
            else if ( info.segmentName == "__AUTH_CONST" )
                dylibSizes.authConstSegment += info.vmsize;
            else if ( info.segmentName == "__LINKEDIT" )
                linkeditSizes.insert(info.vmsize);
            else
                dylibSizes.otherSegment += info.vmsize;
        });
    }
    for ( uint64_t size : linkeditSizes )
        dylibSizes.linkeditSegment += size;

    // section sizes
    for ( const CacheDylib& cacheDylib : cacheDylibs ) {
        cacheDylib.cacheHdr->forEachSection(^(const Header::SectionInfo& info, bool& stop) {
            if ( (info.segmentName == "__TEXT") && (info.sectionName == "__text") )
                dylibSizes.textSection += info.size;
        });
    }

    // linkedit sizes
    for ( const CacheDylib& cacheDylib : cacheDylibs ) {
        for ( const LinkeditDataChunk& chunk : cacheDylib.linkeditChunks ) {
            if ( chunk.kind == Chunk::Kind::linkeditExportTrie )
                dylibSizes.exportTrie += chunk.cacheVMSize.rawValue();
        }

        if ( !cacheDylib.optimizedSymbols.nlist64.empty() ) {
            dylibSizes.symbolTable += (sizeof(struct nlist_64) * cacheDylib.optimizedSymbols.nlist64.size());
        } else {
            dylibSizes.symbolTable += (sizeof(struct nlist) * cacheDylib.optimizedSymbols.nlist64.size());
        }
    }

    for ( const SubCache& subCache : subCaches ) {
        if ( subCache.optimizedSymbolStrings )
            dylibSizes.symbolStrings += subCache.optimizedSymbolStrings->cacheVMSize.rawValue();
    }

    return dylibSizes;
}

std::string SharedCacheBuilder::stats(uint64_t startTimeNanos) const
{
    uint64_t endTimeNanos = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    uint64_t totalTime = (endTimeNanos - startTimeNanos) / 1000000000;

    DylibSizes dylibSizes = getDylibSizes(this->subCaches, this->cacheDylibs);

    std::string result;
    result += "{\n";

    // add all the top level fields
    result += std::string("  \"version\": 1,\n");
    result += std::string("  \"minor-version\": 0,\n");
    result += std::string("  \"update\": \"") + this->options.updateName + "\",\n";
    result += std::string("  \"device\": \"") + this->options.deviceName + "\",\n";
    result += std::string("  \"platform\": \"") + this->options.platform.name().c_str() + "\",\n";
    result += std::string("  \"arch\": \"") + this->options.arch.name() + "\",\n";

    // main stats
    result += std::string("  \"dylibs-count\": ") + std::to_string(this->cacheDylibs.size()) + ",\n";
    result += std::string("  \"total-vm-size\": ") + std::to_string(this->totalVMSize.rawValue()) + ",\n";
    result += std::string("  \"total-text-segment-size\": ") + std::to_string(dylibSizes.textSegment) + ",\n";
    result += std::string("  \"total-data-segment-size\": ") + std::to_string(dylibSizes.dataSegment) + ",\n";
    result += std::string("  \"total-data-dirty-segment-size\": ") + std::to_string(dylibSizes.dataDirtySegment) + ",\n";
    result += std::string("  \"total-data-const-segment-size\": ") + std::to_string(dylibSizes.dataConstSegment) + ",\n";
    result += std::string("  \"total-auth-segment-size\": ") + std::to_string(dylibSizes.authSegment) + ",\n";
    result += std::string("  \"total-auth-const-segment-size\": ") + std::to_string(dylibSizes.authConstSegment) + ",\n";
    result += std::string("  \"total-other-segment-size\": ") + std::to_string(dylibSizes.otherSegment) + ",\n";
    result += std::string("  \"total-linkedit-segment-size\": ") + std::to_string(dylibSizes.linkeditSegment) + ",\n";
    result += std::string("  \"total-text-section-size\": ") + std::to_string(dylibSizes.textSection) + ",\n";

    // optimization stats
    result += std::string("  \"objc-selector-hash-table-size\": ") + std::to_string(this->objcSelectorOptimizer.selectorHashTableTotalByteSize) + ",\n";
    result += std::string("  \"objc-class-hash-table-size\": ") + std::to_string(this->objcClassOptimizer.classHashTableTotalByteSize) + ",\n";
    result += std::string("  \"objc-protocol-hash-table-size\": ") + std::to_string(this->objcProtocolOptimizer.protocolHashTableTotalByteSize) + ",\n";
    result += std::string("  \"objc-selectors-count\": ") + std::to_string(this->objcSelectorOptimizer.selectorsMap.size()) + ",\n";
    result += std::string("  \"objc-classes-count\": ") + std::to_string(this->objcClassOptimizer.namesMap.size()) + ",\n";
    result += std::string("  \"objc-protocols-count\": ") + std::to_string(this->objcProtocolOptimizer.namesMap.size()) + ",\n";

    // linkedit breakdown
    result += std::string("  \"linkedit-export-trie-size\": ") + std::to_string(dylibSizes.exportTrie) + ",\n";
    result += std::string("  \"linkedit-symbol-table-size\": ") + std::to_string(dylibSizes.symbolTable) + ",\n";
    result += std::string("  \"linkedit-symbol-strings-size\": ") + std::to_string(dylibSizes.symbolStrings) + ",\n";

    // cache metadata
    result += std::string("  \"patch-table-size\": ") + std::to_string(this->patchTableOptimizer.patchTableChunk->cacheVMSize.rawValue()) + ",\n";
    result += std::string("  \"dylib-loaders-size\": ") + std::to_string(this->prebuiltLoaderBuilder.cacheDylibsLoaderSize) + ",\n";
    result += std::string("  \"executable-loaders-size\": ") + std::to_string(this->prebuiltLoaderBuilder.executablesLoaderSize) + ",\n";

    // Times
    result += std::string("  \"total-build-time\": ") + std::to_string(totalTime) + "\n";

    result += "}\n";
    return result;
}

void SharedCacheBuilder::addFile(const void* buffer, size_t bufferSize, std::string_view path,
                                 uint64_t inode, uint64_t modTime, bool forceNotCacheEligible)
{
    const bool  isOSBinary = false;
    uint64_t    sliceOffset = 0;
    uint64_t    sliceLen = 0;

    // On macOS, also allow iOSMac dylibs
    if ( this->options.platform == Platform::macOS ) {
        Diagnostics diag;
        if ( const MachOFile* mf = MachOFile::compatibleSlice(diag, sliceOffset, sliceLen, buffer, bufferSize, path.data(),
                                                              Platform::macCatalyst, isOSBinary,
                                                              this->options.gradedArchs) ) {
            InputFile inputFile;
            inputFile.mf                    = mf;
            inputFile.inode                 = inode;
            inputFile.mtime                 = modTime;
            inputFile.size                  = sliceLen;
            inputFile.path                  = path;
            inputFile.forceNotCacheEligible = forceNotCacheEligible;
            allInputFiles.push_back(std::move(inputFile));
            return;
        }
    }

    Diagnostics diag;
    if ( const MachOFile* mf = MachOFile::compatibleSlice(diag, sliceOffset, sliceLen, buffer, bufferSize, path.data(),
                                                          this->options.platform, isOSBinary,
                                                          this->options.gradedArchs) ) {
        InputFile inputFile;
        inputFile.mf                    = mf;
        inputFile.inode                 = inode;
        inputFile.mtime                 = modTime;
        inputFile.size                  = sliceLen;
        inputFile.path                  = path;
        inputFile.forceNotCacheEligible = forceNotCacheEligible;
        allInputFiles.push_back(std::move(inputFile));
        return;
    }

    // If we have an error, then add an input file just in case its useful for later
    if ( diag.hasError() ) {
        // Only add dylibs to track for later error emission
        __block bool isDylib = false;
        const std::span<uint8_t> bufferSpan = { (uint8_t*)buffer, bufferSize };
        mach_o::Error parseErr = mach_o::forEachHeader(bufferSpan, path,
                                                       ^(const mach_o::Header* mh, size_t sliceHeader, bool& stop) {
            if ( mh->isDylib() ) {
                isDylib = true;
                stop = true;
            }
        });

        if ( !isDylib )
            return;

        InputFile inputFile;
        inputFile.mf                    = nullptr;
        inputFile.inode                 = 0;
        inputFile.mtime                 = 0;
        inputFile.size                  = 0;
        inputFile.path                  = path;
        inputFile.forceNotCacheEligible = true;
        inputFile.addError(Error("%s", (const char*)diag.errorMessageCStr()));
        allInputFiles.push_back(std::move(inputFile));
        return;
    }
}

void SharedCacheBuilder::setAliases(const std::vector<FileAlias>& aliases,
                                    const std::vector<FileAlias>& intermediateAliases)
{
    this->inputAliases = aliases;
    this->inputIntermediateAliases = intermediateAliases;
}


//
// MARK: --- SharedCacheBuilder build methods ---
//

// This is phase 1 of the build() process.  It looks at the input files and calculates
// the set of dylibs/executables we'll use.
// Inputs:  allInputFiles
// Outputs: cacheDylibs, exeInputFiles, nonCacheDylibInputFiles
Error SharedCacheBuilder::calculateInputs()
{
    if ( this->allInputFiles.empty() )
        return Error("Cannot build cache with no inputs");

    // Reserve a slot for the Swift prespecialized dylib early, so that it can be ordered
    this->reserveSwiftPrespecializedInputFile();

    this->categorizeInputs();
    this->verifySelfContained();

    if ( this->cacheDylibs.empty() )
        return Error("Cannot build cache with no dylibs");

    this->sortDylibs();
    this->sortExecutables();

    // Note this needs to be after sorting, so the order of objc dylibs is consistent with all dylibs list
    this->findObjCDylibs();

    // ObjC dylibs order is now set, so we can create the Swift prespecialized dylib
    // Note this needs to happen after order is known because the Swift dylib needs to
    // known indices of other shared cache dylibs. To create the dylib earlier we would need
    // to add split seg support for dylib indices.
    if ( Error error = this->createSwiftPrespecializedDylib() ) {
        swiftPrespecializedDylibBuildError = error.message();
        return error;
    }

    // Note this needs to be after sorting, as aliases point to the cache dylibs
    this->calculateDylibAliases();

    if ( Error error = this->calculateDylibDependents() )
        return error;

    this->categorizeDylibSegments();
    this->categorizeDylibLinkedit();

    return Error();
}

// This is phase 2 of the build() process.  It looks at the input dylibs and populates
// the various Optimizer objects with estimates of the size of the global optimisations.
// Note this is not estimates for per-subCache optimizations
// Inputs:  cacheDylibs
// Outputs: Various Optimizer objects
Error SharedCacheBuilder::estimateGlobalOptimizations()
{
    this->estimateIMPCaches();
    this->findCanonicalObjCSelectors();
    this->findCanonicalObjCClassNames();
    this->findCanonicalObjCProtocolNames();
    this->findObjCClasses();
    this->findObjCProtocols();
    this->findObjCCategories();
    this->estimateObjCHashTableSizes();
    this->calculateObjCCanonicalProtocolsSize();
    this->calculateObjCCategoriesSize();

    // Note, swift hash tables depends on findObjCClasses()
    this->estimateSwiftHashTableSizes();

    this->calculateCacheDylibsTrie();
    this->estimateFunctionVariantsSize();
    this->estimateCacheLoadersSize();
    this->estimatePrewarmingSize();

    this->setupStubOptimizer();

    return Error();
}

// This is phase 3 of the build() process.  It takes the inputs and Optimizers
// from the previous phases, and creates the SubCache objects
// Inputs:  cacheDylibs, various Optimizers
// Outputs: subCaches
Error SharedCacheBuilder::createSubCaches()
{
    Timer::Scope timedScope(this->config, "createSubCaches time");
    Timer::AggregateTimer aggregateTimerOwner(this->config);
    auto& aggregateTimer = aggregateTimerOwner;

    this->computeSubCaches();

    // Per-subCache optimizations
    if ( Error error = this->calculateSubCacheSymbolStrings(); error.hasError() )
        return error;
    if ( Error error = this->calculateUniqueGOTs(); error.hasError() )
        return error;

    // Finalize the subcaches, by removing any unused regions
    for ( SubCache& subCache : this->subCaches ) {
        // Add slide info for each DATA/AUTH segment.  Do this after we've added any other DATA*
        // segments
        if ( this->config.slideInfo.slideInfoFormat.has_value() )
            subCache.addSlideInfoChunks();

        subCache.removeEmptyRegions();
    }

    // Analyze the dylibs to work out binds and patch table info
    {
        this->initializePatchTableOptimizer();

        // Because blocks...
        std::vector<const CacheDylib*> builderCacheDylibsOwner;
        auto& builderCacheDylibs = builderCacheDylibsOwner;
        for ( const CacheDylib& cacheDylib : this->cacheDylibs )
            builderCacheDylibs.push_back(&cacheDylib);

        Error err = parallel::forEach(this->cacheDylibs, ^(size_t index, CacheDylib& cacheDylib) {
            Diagnostics diag;
            PatchInfo& dylibPatchInfo = this->patchTableOptimizer.patchInfos[cacheDylib.cacheIndex];

            std::vector<Error> symbolErrors = cacheDylib.calculateBindTargets(diag, this->config, aggregateTimer, builderCacheDylibs,
                                                                              dylibPatchInfo);
            if ( !symbolErrors.empty() ) {
                for ( const Error& symbolErr : symbolErrors )
                    this->errors.push_back(symbolErr.message());
            }
            if ( diag.hasError() )
                return Error("%s", diag.errorMessageCStr());

            cacheDylib.calcuatePatchInfo(diag, this->config, aggregateTimer, dylibPatchInfo);
            if ( diag.hasError() )
                return Error("%s", diag.errorMessageCStr());

            return Error();
        });

        if ( err )
            return err;
    }

    this->sortSubCacheSegments();
    this->calculateSlideInfoSize();
    if ( Error error = this->calculatePatchTableSize(); error.hasError() )
        return error;
    this->calculateCodeSignatureSize();
    this->printSubCaches();
    if ( Error error = this->computeSubCacheLayout(); error.hasError() )
        return error;
    if ( Error error = this->allocateSubCacheBuffers(); error.hasError() )
        return error;

    return Error();
}

// This is phase 4 of the build() process. It takes the inputs and Optimizers
// from the previous phases, and emits them to the cache buffers
// Inputs:  subCaches, various Optimizers
// Outputs: emitted objc strings in the subCache buffers
Error SharedCacheBuilder::preDylibEmitChunks()
{
    this->setupDylibLinkedit();

    // Note this must be after setupDylibLinkedit()
    this->setupSplitSegAdjustors();
    this->adjustObjCClasses();
    this->adjustObjCProtocols();
    this->adjustObjCCategories();

    // Note this could be after dylib passes, but having the strings emitted now makes
    // it easier to debug the ObjC dylib passes
    this->emitObjCSelectorStrings();
    this->emitObjCClassNameStrings();
    this->emitObjCProtocolNameStrings();
    this->emitObjCSwiftDemangledNameStrings();

    return Error();
}

// This is phase 5 of the build() process.
// It runs the passes on each of the cache Dylibs
// Inputs:  subCaches, various Optimizers
// Outputs: emitted objc strings in the subCache buffers
Error SharedCacheBuilder::runDylibPasses()
{
    Timer::Scope timedScope(this->config, "runDylibPasses time");
    Timer::AggregateTimer aggregateTimerOwner(this->config);
    auto& aggregateTimer = aggregateTimerOwner;

    Error err = parallel::forEach(this->cacheDylibs, ^(size_t index, CacheDylib& cacheDylib) {
        Diagnostics diag;

        cacheDylib.copyRawSegments(this->config, aggregateTimer);

        // patch linked dylibs (load commands) as soon as the raw segments were coppied
        // so next steps have accurate view of the dylib
        if ( Error patchErr = this->patchLinkedDylibs(cacheDylib) )
            return patchErr;

        PatchInfo& dylibPatchInfo = this->patchTableOptimizer.patchInfos[cacheDylib.cacheIndex];
        cacheDylib.applySplitSegInfo(diag, this->options, this->config,
                                     aggregateTimer, this->unmappedSymbolsOptimizer);
        if ( diag.hasError() )
            return Error("%s", diag.errorMessageCStr());

        cacheDylib.updateSymbolTables(diag, this->config, aggregateTimer);
        if ( diag.hasError() )
            return Error("%s", diag.errorMessageCStr());

        cacheDylib.bind(diag, this->config, aggregateTimer, dylibPatchInfo, this->functionVariantsOptimizer);
        if ( diag.hasError() )
            return Error("%s", diag.errorMessageCStr());

        // Disable objc optimizations from EK shared cache
#if __PUREDARWIN__
        bool emitObjcOpts = false; // as for ExclaveKit, PureDarwin's libobjc reads no cache tables
#else
        bool emitObjcOpts = !this->options.platform.isExclaveKit();
#endif
        if ( emitObjcOpts ) {
            cacheDylib.updateObjCSelectorReferences(diag, this->config, aggregateTimer, this->objcSelectorOptimizer);
            if ( diag.hasError() )
                return Error("%s", diag.errorMessageCStr());

            cacheDylib.convertObjCMethodListsToOffsets(diag, this->config, aggregateTimer, this->objcSelectorOptimizer.selectorStringsChunk);
            if ( diag.hasError() )
                return Error("%s", diag.errorMessageCStr());

            // Note, must be after updating selector references and converting relative methods to selector offsets
            cacheDylib.sortObjCMethodLists(diag, this->config, aggregateTimer, this->objcSelectorOptimizer.selectorStringsChunk);
            if ( diag.hasError() )
                return Error("%s", diag.errorMessageCStr());

            cacheDylib.optimizeLoadsFromConstants(this->config, aggregateTimer,
                                                  this->objcSelectorOptimizer.selectorStringsChunk);

            Error error = cacheDylib.emitObjCIMPCaches(this->config, aggregateTimer, this->objcIMPCachesOptimizer,
                                                       this->objcSelectorOptimizer.selectorStringsChunk);
            if ( error.hasError() )
                return error;
        }

        cacheDylib.optimizeStubs(this->options, this->config, aggregateTimer, this->stubOptimizer,
                                 dylibPatchInfo);

        // FIPS seal corecrypto, This must be done after stub elimination (so that __TEXT,__text is not changed after sealing)
        cacheDylib.fipsSign(aggregateTimer);

        return Error();
    });

    return err;
}

// This is phase 6 of the build() process. It takes the Optimizers
// from the previous phases, and emits them to the cache buffers
// Inputs:  subCaches, various Optimizers
// Outputs: emitted optimizations in the subCache buffers
Error SharedCacheBuilder::postDylibEmitChunks()
{
    // Disable objc optimizations from EK shared cache
#if __PUREDARWIN__
    bool emitObjcOpts = false; // as for ExclaveKit, PureDarwin's libobjc reads no cache tables
#else
    bool emitObjcOpts = !this->options.platform.isExclaveKit();
#endif

    if ( Error error = this->emitPrewarmingData(); error.hasError() )
        return error;

    this->optimizeTLVs();

    if ( Error error = this->emitUniquedGOTs(); error.hasError() )
        return error;

    if ( emitObjcOpts ) {
        // Note this has to be before we emit the protocol hash table
        if ( Error error = this->emitCanonicalObjCProtocols(); error.hasError() )
            return error;
    }

    this->emitCacheDylibsTrie();
    if ( Error error = this->emitPatchTable() )
        return error;

    this->emitFunctionVariants();

    // Note, this must be after we emit the patch table
    if ( Error error = this->emitCacheDylibsPrebuiltLoaders(); error.hasError() )
        return error;

    if ( emitObjcOpts ) {
        this->emitObjCHashTables();
        
        // Note this has to be after anyone walking the objc metadata format
        if ( Error error = this->emitPreAttachedObjCCategories(); error.hasError() )
            return error;

        // Note, this must be after emitCacheDylibsPrebuiltLoaders() as it needs the offset to the SectionLocations*
        // in the PrebuiltLoader*
        this->emitObjCHeaderInfo();
        if ( Error error = this->computeObjCClassLayout(); error.hasError() )
        return error;

        // Note this must be after computeObjCClassLayout() as we need it to set the flags for whether
        // we have missing weak superclasses or not
        this->emitObjCOptsHeader();

        // Note, this has to be after we've emitted the objc class hash table, and after emitting
        // the objc header info
        if ( Error error = this->emitSwiftHashTables(); error.hasError() )
            return error;
    }

    // Note, this has to be after we've emitted the objc hash tables and the objc header infos
    if ( Error error = this->emitExecutablePrebuiltLoaders(); error.hasError() )
        return error;

    // This has to be after anyone using the pointers in the cache, eg, walking the objc metadata
    // As otherwise it will convert pointers to an unknown format
    this->computeSlideInfo();

    this->emitSymbolTable();
    this->emitUnmappedLocalSymbols();

    return Error();
}

// This is phase 7 of the build() process. It does any final work
// to emit the sub caches
// Inputs: everything else
// Outputs: final emitted data in the sub caches
Error SharedCacheBuilder::finalize()
{
    // Do objc very late, as it adds segments to the mach-o, which aren't in sync with
    // the segments on the CacheDylib
    this->addObjcSegments();
    this->computeCacheHeaders();
    this->codeSign();
    this->buildAtlas();

    return Error();
}

Error SharedCacheBuilder::build()
{
    Timer::Scope timedScope(this->config, "total build time");

    if ( Error error = this->calculateInputs(); error.hasError() )
        return error;

    if ( Error error = this->estimateGlobalOptimizations(); error.hasError() )
        return error;

    if ( Error error = this->createSubCaches(); error.hasError() )
        return error;

    if ( Error error = this->preDylibEmitChunks(); error.hasError() )
        return error;

    if ( Error error = this->runDylibPasses(); error.hasError() )
        return error;

    if ( Error error = this->postDylibEmitChunks(); error.hasError() )
        return error;

    if ( Error error = this->finalize(); error.hasError() )
        return error;

    return Error();
}

static inline uint64_t alignPage(uint64_t value)
{
    // Align to 16KB even on x86_64.  That makes it easier for arm64 machines to map in the cache.
    const uint64_t MinRegionAlignment = 0x4000;

    return ((value + MinRegionAlignment - 1) & (-MinRegionAlignment));
}

static inline CacheVMSize alignPage(CacheVMSize value)
{
    return CacheVMSize(alignPage(value.rawValue()));
}

static inline CacheFileSize alignPage(CacheFileSize value)
{
    return CacheFileSize(alignPage(value.rawValue()));
}

// Note minAlignment here is the alignment in bytes, not a shifted value.  Eg, 0x4000 for 16k alignment, not 14
static inline uint64_t alignTo(uint64_t value, uint64_t minAlignment)
{
    return (value + (minAlignment - 1)) & (-minAlignment);
}

static inline CacheVMSize alignTo(CacheVMSize value, uint64_t minAlignment)
{
    return CacheVMSize(alignTo(value.rawValue(), minAlignment));
}

static inline CacheFileSize alignTo(CacheFileSize value, uint64_t minAlignment)
{
    return CacheFileSize(alignTo(value.rawValue(), minAlignment));
}

static inline CacheVMAddress alignTo(CacheVMAddress value, uint64_t minAlignment)
{
    return CacheVMAddress(alignTo(value.rawValue(), minAlignment));
}

void SharedCacheBuilder::categorizeInputs()
{
    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "categorizeInputs time");

    struct Chunk
    {
        std::vector<CacheDylib>                         cacheDylibs;
        std::vector<InputFile*>                         exeInputFiles;
        std::vector<InputFile*>                         nonCacheDylibInputFiles;
    };

    mapReduce(std::span(allInputFiles), 32, ^(size_t i, Chunk& chunk, std::span<InputFile> files){
        for ( InputFile& inputFile : files ) {
            if ( inputFile.mf == nullptr ) continue;

            // only process valid images
            if ( ((Header*)inputFile.mf)->isDyldManaged() ) {
                // don't try to validate kernel or firmware mach-o binaries
                Image image(inputFile.mf, inputFile.size, Image::MappingKind::wholeSliceMapped);
                if ( mach_o::Error err = image.validate() ) {
                    inputFile.addError(Error("%s", err.message()));
                    continue;
                }
            }

            if ( inputFile.mf->isDylib() || inputFile.mf->isDyld() ) {
                auto failureHandler = ^(const char* format, ...) __attribute__((format(printf, 1, 2))) {
                    char*   output_string;
                    va_list list;
                    va_start(list, format);
                    vasprintf(&output_string, format, list);
                    va_end(list);
                    inputFile.addError(Error("%s", (const char*)output_string));
                    free(output_string);
                };

                std::string_view installName = ((const Header*)inputFile.mf)->installName();
                std::string_view dylibPath = inputFile.path;
                if ( (installName != dylibPath) && ((this->options.platform == Platform::macOS) || startsWith(dylibPath, "/System/Cryptexes/OS/")) ) {
                    // We now typically require that install names and paths match.  However symlinks may allow us to bring in a path which
                    // doesn't match its install name.
                    // For example:
                    //   /usr/lib/libstdc++.6.0.9.dylib is a real file with install name /usr/lib/libstdc++.6.dylib
                    //   /usr/lib/libstdc++.6.dylib is a symlink to /usr/lib/libstdc++.6.0.9.dylib
                    // So long as we add both paths (with one as an alias) then this will work, even if dylibs are removed from disk
                    // but the symlink remains.
                    // Apply the same symlink crawling for dylibs that will install their contents to Cryptex paths but will have
                    // install names with the cryptex paths removed.
                    char resolvedSymlinkPath[PATH_MAX];
                    if ( fileSystem.getRealPath(installName.data(), resolvedSymlinkPath) ) {
                        if ( resolvedSymlinkPath == dylibPath ) {
                            // Symlink is the install name and points to the on-disk dylib
                            //fprintf(stderr, "Symlink works: %s == %s\n", inputFile.path, installName.c_str());
                            dylibPath = installName;
                        }
                    }
                }

                if ( !inputFile.forceNotCacheEligible && inputFile.mf->canBePlacedInDyldCache(dylibPath.data(), true /* check objc */, failureHandler) ) {
                    CacheDylib cacheDylib(inputFile);
                    chunk.cacheDylibs.push_back(std::move(cacheDylib));
                }
                else {
                    chunk.nonCacheDylibInputFiles.push_back(&inputFile);
                }
                continue;
            }

            if ( inputFile.mf->isDynamicExecutable() ) {
                auto failureHandler = ^(const char* reason) {
                    inputFile.addError(Error("%s", reason));
                };
                if ( inputFile.mf->canHavePrebuiltExecutableLoader(options.platform, inputFile.path, failureHandler) ) {
                    chunk.exeInputFiles.push_back(&inputFile);
                }

                continue;
            }
        }
    }, ^(std::span<Chunk> chunks) {
        size_t cacheDylibsSize = 0;
        size_t nonCacheSize = 0;
        size_t exeSize = 0;
        for ( Chunk& chunk : chunks ) {
            cacheDylibsSize += chunk.cacheDylibs.size();
            nonCacheSize += chunk.nonCacheDylibInputFiles.size();
            exeSize += chunk.exeInputFiles.size();
        }

        cacheDylibs.reserve(cacheDylibsSize);
        nonCacheDylibInputFiles.reserve(cacheDylibsSize);
        exeInputFiles.reserve(exeSize);

        for ( Chunk& chunk : chunks ) {
            std::move(chunk.cacheDylibs.begin(), chunk.cacheDylibs.end(), std::back_inserter(cacheDylibs));
            std::move(chunk.nonCacheDylibInputFiles.begin(), chunk.nonCacheDylibInputFiles.end(), std::back_inserter(nonCacheDylibInputFiles));
            std::move(chunk.exeInputFiles.begin(), chunk.exeInputFiles.end(), std::back_inserter(exeInputFiles));
        }
    });

    if ( this->config.log.printStats ) {
        stats.add("  inputs: found %lld cache eligible dylibs\n", (uint64_t)this->cacheDylibs.size());
        stats.add("  inputs: found %lld other dylibs\n", (uint64_t)this->nonCacheDylibInputFiles.size());
        stats.add("  inputs: using %lld eligible executables\n", (uint64_t)this->exeInputFiles.size());
    }
}

void SharedCacheBuilder::verifySelfContained()
{
    Timer::Scope timedScope(this->config, "verifySelfContained time");

    __block std::unordered_set<std::string_view> badDylibs;

    __block std::unordered_map<std::string_view, const InputFile*> allDylibs;
    allDylibs.reserve(this->allInputFiles.size());
    for ( const InputFile& inputFile : this->allInputFiles ) {
        if ( inputFile.mf == nullptr ) {
            // Add the file if its path looks like it might be cache eligible. This is
            // better than getting no errors at all later
            if ( inputFile.hasError() && Header::isSharedCacheEligiblePath(inputFile.path.data()) ) {
                allDylibs.insert({ inputFile.path, &inputFile });
                badDylibs.insert(inputFile.path);
            }
            continue;
        }

        if ( inputFile.mf->isDylib() )
            allDylibs.insert({ ((const Header*)inputFile.mf)->installName(), &inputFile });
    }

    __block std::unordered_set<std::string_view> potentialCacheDylibs;
    potentialCacheDylibs.reserve(this->cacheDylibs.size());
    for ( const CacheDylib& cacheDylib : this->cacheDylibs )
        potentialCacheDylibs.insert(cacheDylib.installName);


    // Keep track of all errors in case we need them to diagnose libsystem being missing
    __block std::unordered_map<std::string_view, std::list<std::string>> missingDependencies;
    __block std::unordered_map<std::string_view, std::list<std::string>> ineligibleDependencies;

    // check all dependencies to assure every dylib in cache only depends on other dylibs in cache
    __block bool doAgain = true;
    while ( doAgain ) {
        doAgain = false;
        // scan dylib list making sure all dependents are in dylib list
        for ( const CacheDylib& cacheDylib : this->cacheDylibs ) {
            if ( cacheDylib.inputFile == nullptr ) continue;

            //Timer::Scope timedScope(this->config, cacheDylib.installName);
            // Skip dylibs we marked bad from a previous iteration
            if ( cacheDylib.inputFile->hasError() )
                continue;

            cacheDylib.inputMF->forEachDependentDylib(^(const char* loadPath, bool isWeak, bool isReExport, bool isUpward, uint32_t compatVersion, uint32_t curVersion, bool& stop) {
                char resolvedSymlinkPath[PATH_MAX];
                if ( potentialCacheDylibs.count(loadPath) == 0 ) {
                    // The loadPath was embedded when the dylib was built, but we may be in the process of moving
                    // a dylib with symlinks from old to new paths
                    // In this case, the realpath will tell us the new location
                    if ( fileSystem.getRealPath(loadPath, resolvedSymlinkPath) ) {
                        if ( strcmp(resolvedSymlinkPath, loadPath) != 0 ) {
                            loadPath = resolvedSymlinkPath;
                        }
                    }
                }

                // Break weak edges, but only if we haven't seen the dylib.
                if ( isWeak && (allDylibs.count(loadPath) == 0) )
                    return;
                // the published source never declares allowedMissingWeakDylibs, a missing weak dylib has returned above

                if ( badDylibs.count(loadPath) ) {
                    std::string reason          = std::string("Depends on ineligible/bad dylib '") + loadPath + "'";
                    cacheDylib.inputFile->addError(Error("%s", reason.c_str()));
                    badDylibs.insert(cacheDylib.installName);
                    ineligibleDependencies[cacheDylib.installName].push_back(loadPath);
                    doAgain = true;
                    return;
                }

                if ( potentialCacheDylibs.count(loadPath) == 0 ) {
                    std::string reason          = std::string("Could not find dependency '") + loadPath + "'";
                    cacheDylib.inputFile->addError(Error("%s", reason.c_str()));
                    badDylibs.insert(cacheDylib.installName);
                    missingDependencies[cacheDylib.installName].push_back(loadPath);
                    doAgain = true;
                    return;
                }
            });
        }
    }

    // If libsystem is bad, give up, but try make a better error
    for ( const CacheDylib& cacheDylib : this->cacheDylibs ) {
        if ( cacheDylib.inputFile == nullptr )
            continue;

        if ( !cacheDylib.inputFile->hasError() )
            continue;

        bool isLibSystem = cacheDylib.installName.ends_with("/usr/lib/libSystem.dylib") || cacheDylib.installName.ends_with("/usr/lib/libSystem.B.dylib");
        if ( !isLibSystem )
            continue;

        // Walk the dependency tree to try find the real error which caused us to fail
        std::unordered_set<std::string> seenFiles;
        std::list<std::string> worklist;
        worklist.push_back(std::string(cacheDylib.installName));
        while ( !worklist.empty() ) {
            std::string dylibInstallName = worklist.back();
            worklist.pop_back();

            // Check if the dylib depends on something missing
            // If so, we've found an issue
            if ( auto it = missingDependencies.find(dylibInstallName); it != missingDependencies.end() ) {
                for ( auto depInstallName : it->second ) {
                    std::string reason = "Dylib located at '";
                    reason += dylibInstallName;
                    reason += "' not placed in shared cache because: ";
                    reason += "Could not find dependency '";
                    reason += depInstallName;
                    reason += "'";
                    this->errors.push_back(reason);
                }
            }

            // Add bad dependencies to the worklist, hoping to eventually walk to the root cause
            if ( auto dylibIt = ineligibleDependencies.find(dylibInstallName); dylibIt != ineligibleDependencies.end() ) {
                for ( auto depInstallName : dylibIt->second ) {
                    if ( seenFiles.count(depInstallName) )
                        continue;

                    seenFiles.insert(depInstallName);
                    worklist.push_back(depInstallName);

                    if ( auto depIt = allDylibs.find(depInstallName); depIt != allDylibs.end() ) {
                        const InputFile* inputFile = depIt->second;
                        // Walk the errors on this depenency, skip deps which are just more bad dylibs, and see if we can
                        // find the root cause
                        for ( const error::Error& err : inputFile->getErrors() ) {
                            if ( err.messageContains("Depends on ineligible/bad dylib") )
                                continue;

                            std::string reason = "Dylib located at '";
                            reason += depInstallName;
                            reason += "' not placed in shared cache because: ";
                            reason += err.message();
                            this->errors.push_back(reason);
                        }
                    }
                }
            }
        }

        cacheDylibs.clear();
    }

    // Add bad dylibs to the "other" dylibs for use in prebuilt loaders
    for ( const CacheDylib& cacheDylib : this->cacheDylibs ) {
        if ( cacheDylib.inputFile == nullptr ) continue;

        if ( cacheDylib.inputFile->hasError() ) {
            this->nonCacheDylibInputFiles.push_back(cacheDylib.inputFile);
            this->dylibHasMissingDependency = true;
        }
    }

    this->cacheDylibs.erase(std::remove_if(this->cacheDylibs.begin(), this->cacheDylibs.end(), [&](const CacheDylib& dylib) {
                                // Dylibs with errors must be removed from the cache
                                return dylib.inputFile != nullptr && dylib.inputFile->hasError();
                            }),
                            this->cacheDylibs.end());

    // verify that there's at least one dylib that has an input file
    if ( !std::any_of(cacheDylibs.begin(), cacheDylibs.end(), [](const CacheDylib& dylib) {
                    return dylib.inputFile != nullptr;
                    }) ) {
        // the only remaining dylib is the synthesized Swift prespecialized dylib
        // so remove it too
        cacheDylibs.clear();
    }
}

void SharedCacheBuilder::calculateDylibAliases()
{
    Timer::Scope timedScope(this->config, "calculateDylibAliases time");

    std::unordered_map<std::string_view, CacheDylib*> dylibMap;
    for ( CacheDylib& cacheDylib : this->cacheDylibs )
        dylibMap[cacheDylib.installName] = &cacheDylib;

    for ( const cache_builder::FileAlias& alias : this->inputAliases ) {
        auto it = dylibMap.find(alias.realPath);
        if ( it != dylibMap.end() )
            this->dylibAliases[alias.aliasPath] = it->second;
    }
}

void SharedCacheBuilder::sortDylibs()
{
    Timer::Scope timedScope(this->config, "sortDylibs time");

    auto sortOrder = [this](const CacheDylib& dylib) -> uint64_t {
        // HACK: See addObjCOptimizationsToSubCache() and addObjCTextChunk()
        // We put the libobjc __TEXT first in the sub cache so that offsets from it to OBJC_RO are
        // positive.  But dyld4 and objc HeaderInfo data structures rely on the cache dylibs being
        // sorted by mach_header, and moving objc first breaks the order we determine here.  So hack
        // this too and put libobjc first for now.
        if ( endsWith(dylib.installName, "/usr/lib/libobjc.A.dylib") )
            return (1ULL << 32);
        // rdar://147457741 (dyld shared cache builder should guarnatee that dyld and libdyld end up in the same split cache)
        if ( endsWith(dylib.installName, "/usr/lib/system/libdyld.dylib") )
            return (2ULL << 32);
        if ( endsWith(dylib.installName, "/usr/lib/dyld") )
            return (3ULL << 32);

        // fixed order first
        if ( const auto& fixedOrder = options.dylibOrdering.find(std::string(dylib.installName)); fixedOrder != options.dylibOrdering.end() )
            return (4ULL << 32) + fixedOrder->second;

        // Sort mac before iOSMac
        if ( startsWith(dylib.installName, "/System/iOSSupport/") )
            return (6ULL << 32);
        return (5ULL << 32);
    };

    std::sort(this->cacheDylibs.begin(), this->cacheDylibs.end(), [&](const CacheDylib& a, const CacheDylib& b) {
        uint64_t aOrder = sortOrder(a);
        uint64_t bOrder = sortOrder(b);

        if ( aOrder != bOrder )
            return aOrder < bOrder;

        // Finally sort by install name if there's no explicit ordering
        return a.installName < b.installName;
    });

    // Set the indices after sorting
    uint32_t cacheIndex = 0;
    for ( CacheDylib& cacheDylib : cacheDylibs )
        cacheDylib.cacheIndex = cacheIndex++;
}

void SharedCacheBuilder::sortExecutables()
{
    Timer::Scope timedScope(this->config, "sortExecutables time");

    // make a list of the position on all binaries for anything we don't explicitly sort
    std::unordered_map<const InputFile*, uint32_t> originalPositions;
    for ( const InputFile* file : this->exeInputFiles )
        originalPositions[file] = (uint32_t)originalPositions.size();

    // TODO: Use a file from the perf teams if we have one
    auto sortOrder = [&originalPositions](const InputFile* file) -> uint64_t {
        uint32_t originalPos = originalPositions.at(file);

        // Sort some paths first
        if ( file->path.starts_with("/usr/libexec/") )
            return (1ULL << 32) + originalPos;
        if ( file->path.starts_with("/Applications/") )
            return (2ULL << 32) + originalPos;
        if ( file->path.starts_with("/private/var/staged_system_apps/") )
            return (3ULL << 32) + originalPos;
        if ( file->path.starts_with("/usr/bin/") )
            return (4ULL << 32) + originalPos;

        // Sort some other paths last
        if ( file->path.starts_with("/AppleInternal/") )
            return (62ULL << 32) + originalPos;
        if ( file->path.starts_with("/usr/local/bin/") )
            return (63ULL << 32) + originalPos;

        // Any path not in the lists above gets sorted by original position
        return (32ULL << 32) + originalPos;
    };

    // Just in case we overflow the buffer in emitExecutablePrebuiltLoaders(), sort the exe files to prioritize
    // daemons and other common apps
    std::sort(this->exeInputFiles.begin(), this->exeInputFiles.end(), [&](const InputFile* a, const InputFile* b) {
        return sortOrder(a) < sortOrder(b);
    });
}

Error SharedCacheBuilder::calculateDylibDependents()
{
    Timer::Scope timedScope(this->config, "calculateDylibDependents time");

    std::unordered_map<std::string_view, const CacheDylib*> dylibMapOwner;
    auto& dylibMap = dylibMapOwner;
    for ( const CacheDylib& cacheDylib : cacheDylibs )
        dylibMap[cacheDylib.installName] = &cacheDylib;

    // Add install names too, just in case dylibs are moving
    dylibMap.insert(this->dylibAliases.begin(), this->dylibAliases.end());

    Error err = parallel::forEach(this->cacheDylibs, ^(size_t index, CacheDylib& cacheDylib) {
        __block Diagnostics diag;

        cacheDylib.inputMF->forEachDependentDylib(^(const char* loadPath, bool isWeak, bool isReExport,
                                                    bool isUpward, uint32_t compatVersion, uint32_t curVersion, bool& stop) {
            CacheDylib::DependentDylib depDylib;
            if ( isUpward )
                depDylib.kind = CacheDylib::DependentDylib::Kind::upward;
            else if ( isReExport )
                depDylib.kind = CacheDylib::DependentDylib::Kind::reexport;
            else if ( isWeak )
                depDylib.kind = CacheDylib::DependentDylib::Kind::weakLink;
            else
                depDylib.kind = CacheDylib::DependentDylib::Kind::normal;

            auto it = dylibMap.find(loadPath);
            // If the dylib is missing, try real path.  This is to support moved dylibs
            // with symlinks pointing from old to new location
            if ( it == dylibMap.end() ) {
                char resolvedSymlinkPath[PATH_MAX];
                if ( fileSystem.getRealPath(loadPath, resolvedSymlinkPath) ) {
                    if ( strcmp(resolvedSymlinkPath, loadPath) != 0 ) {
                        it = dylibMap.find(resolvedSymlinkPath);
                    }
                }
            }
            if ( it != dylibMap.end() ) {
                // Found a dylib with the correct install name
                depDylib.dylib = it->second;
            }

            if ( (depDylib.dylib != nullptr) || isWeak ) {
                cacheDylib.dependents.push_back(std::move(depDylib));
            }
            else {
                diag.error("dependent dylib '%s' not found", loadPath);
                stop = true;
            }
        });

        // copy the original list of dependents
        cacheDylib.inputDependents = cacheDylib.dependents;

        // note: below changes to dependents need to be kept in sync with load command patching in `patchLinkedDylibs`
        // we might want to generalize that if more libraries require patching

        // force swiftCore link the prespecialized dylib
        if ( swiftPrespecializedDylib && cacheDylib.installName.find("libswiftCore.dylib") != std::string_view::npos ) {
            CacheDylib::DependentDylib depDylib;
            depDylib.kind  = CacheDylib::DependentDylib::Kind::normal;
            depDylib.dylib = swiftPrespecializedDylib;
            cacheDylib.dependents.push_back(std::move(depDylib));
        }

        // clear all dependents of the prespecialized dylib except libSystem
        // otherwise loading the library would pull in lots of other dependencies
        if ( swiftPrespecializedDylib && &cacheDylib == swiftPrespecializedDylib ) {
            if ( cacheDylib.dependents.empty() || cacheDylib.dependents.front().dylib->installName.find("libSystem") == std::string_view::npos ) {
                diag.error("expected libSystem as the first linked dylib of %s", cacheDylib.inputHdr->installName());
            } else {
                cacheDylib.dependents.erase(cacheDylib.dependents.begin()+1, cacheDylib.dependents.end());
            }
        }

        if ( diag.hasError() )
            return Error("%s", diag.errorMessageCStr());

        return Error();
    });

    return err;
}

static void getInputDylibVisitorState(const CacheDylib& cacheDylib,
                                      std::vector<metadata_visitor::Segment>& dylibSegments,
                                      std::vector<uint64_t>& bindTargets)
{
    // Get the segment ranges.  We need this as the dylib's segments are in different buffers, not in VM layout
    __block Diagnostics diag;
    cacheDylib.inputMF->withFileLayout(diag, ^(const mach_o::Layout &layout) {
        dylibSegments.reserve(layout.segments.size());

        mach_o::Fixups fixups(layout);
        uint16_t chainedPointerFormat = 0;
        if ( cacheDylib.inputMF->hasChainedFixups() )
            chainedPointerFormat = fixups.chainedPointerFormat();

        for ( uint32_t segIndex = 0; segIndex != layout.segments.size(); ++segIndex ) {
            const mach_o::SegmentLayout& inputSegment = layout.segments[segIndex];

            metadata_visitor::Segment segment;
            segment.startVMAddr = VMAddress(inputSegment.vmAddr);
            segment.endVMAddr   = VMAddress(inputSegment.vmAddr + inputSegment.vmSize);
            segment.bufferStart = (uint8_t*)inputSegment.buffer;
            segment.onDiskDylibChainedPointerFormat = chainedPointerFormat;
            segment.segIndex = segIndex;

            dylibSegments.push_back(std::move(segment));
        }

        // ObjC patching needs the bind targets for interposable references to the classes
        // build targets table
        if ( cacheDylib.inputMF->hasChainedFixupsLoadCommand() ) {
            fixups.forEachBindTarget_ChainedFixups(diag, ^(const mach_o::Fixups::BindTargetInfo &info, bool &stop) {
                if ( info.libOrdinal == BIND_SPECIAL_DYLIB_SELF ) {
                    std::optional<CacheDylib::BindTargetAndName> bindTargetAndName;
                    bindTargetAndName = cacheDylib.hasExportedSymbol(diag, info.symbolName, CacheDylib::SearchMode::selfAndReexports);
                    if ( bindTargetAndName.has_value() ) {
                        const CacheDylib::BindTarget& bindTarget = bindTargetAndName->first;
                        InputDylibVMAddress resultVMAddr;
                        switch ( bindTarget.kind ) {
                            case CacheDylib::BindTarget::Kind::absolute:
                                resultVMAddr = InputDylibVMAddress(bindTarget.absolute.value);
                                break;
                            case CacheDylib::BindTarget::Kind::inputImage:{
                                // Convert from an input dylib offset to the cache dylib offset
                                const CacheDylib::BindTarget::InputImage& inputImage = bindTarget.inputImage;
                                resultVMAddr = inputImage.targetDylib->inputLoadAddress + inputImage.targetRuntimeOffset;
                                break;
                            }
                            case CacheDylib::BindTarget::Kind::cacheImage:
                                // We shouldn't find a value in a cache image, only input images.
                                diag.error("Shouldn't see cacheImage fixups at this point");
                                break;
                        }

                        bindTargets.push_back(resultVMAddr.rawValue());
                    } else {
                        bindTargets.push_back(0);
                    }
                } else {
                    bindTargets.push_back(0);
                }
            });
        }
    });
    diag.assertNoError();
}

static objc_visitor::Visitor makeInputDylibObjCVisitor(const CacheDylib& cacheDylib)
{
    std::vector<metadata_visitor::Segment> dylibSegments;
    std::vector<uint64_t> bindTargets;

    getInputDylibVisitorState(cacheDylib, dylibSegments, bindTargets);

    objc_visitor::Visitor objcVisitor(VMAddress(cacheDylib.inputLoadAddress.rawValue()),
                                      cacheDylib.inputMF,
                                      std::move(dylibSegments), std::nullopt, std::move(bindTargets));
    return objcVisitor;
}

static SwiftVisitor makeInputDylibSwiftVisitor(const CacheDylib& cacheDylib)
{
    std::vector<metadata_visitor::Segment> dylibSegments;
    std::vector<uint64_t> bindTargets;

    getInputDylibVisitorState(cacheDylib, dylibSegments, bindTargets);

    SwiftVisitor swiftVisitor(VMAddress(cacheDylib.inputLoadAddress.rawValue()),
                              cacheDylib.inputMF,
                              std::move(dylibSegments),
                              std::nullopt, std::move(bindTargets));
    return swiftVisitor;
}

// Walk every segment in the inputs, and work out which kind of segment it is
void SharedCacheBuilder::categorizeDylibSegments()
{
    Timer::Scope timedScope(this->config, "categorizeDylibSegments time");

    Error err = parallel::forEach(this->cacheDylibs, ^(size_t index, CacheDylib& cacheDylib) {
        objc_visitor::Visitor objcVisitor = makeInputDylibObjCVisitor(cacheDylib);
        cacheDylib.categorizeSegments(this->config, objcVisitor);

        return Error();
    });

    assert(!err.hasError());
}

// Walk every LINKEDIT load command in the inputs, and work out which kind of segment it is
void SharedCacheBuilder::categorizeDylibLinkedit()
{
    Timer::Scope timedScope(this->config, "categorizeDylibLinkedit time");

    Error err = parallel::forEach(this->cacheDylibs, ^(size_t index, CacheDylib& cacheDylib) {
        cacheDylib.categorizeLinkedit(this->config);
        return Error();
    });

    assert(!err.hasError());
}

static void forEachObjCMethodName(const CacheDylib& cacheDylib,
                                  void (^callback)(const char* str))
{
    __block objc_visitor::Visitor objcVisitor = makeInputDylibObjCVisitor(cacheDylib);

    auto visitPointerBasedMethod = ^(const objc_visitor::Method& method) {
        const char* selectorString = method.getName(objcVisitor);
        callback(selectorString);
    };

    auto visitMethodList = ^(const objc_visitor::MethodList& methodList) {
        if ( methodList.numMethods() == 0 )
            return;
        if ( methodList.usesRelativeOffsets() )
            return;

        // Check pointer based method lists
        uint32_t numMethods = methodList.numMethods();
        for ( uint32_t i = 0; i != numMethods; ++i ) {
            const objc_visitor::Method& method = methodList.getMethod(objcVisitor, i);
            visitPointerBasedMethod(method);
        }
    };

    // selector references
    objcVisitor.forEachSelectorReference(^(VMAddress selRefVMAddr, VMAddress selRefTargetVMAddr,
                                           const char* selectorString) {
        callback(selectorString);
    });

    // classes/categories/protocols/swift generics
    objcVisitor.forEachMethodList(^(objc_visitor::MethodList& objcMethodList,
                                    std::optional<metadata_visitor::ResolvedValue> extendedMethodTypes) {
        visitMethodList(objcMethodList);
    });
}

struct FoundSymbol
{
    const CacheDylib* foundInDylib = nullptr;
    VMOffset          offsetInDylib;
};

static FoundSymbol findTargetClass(Diagnostics& diag,
                                   const std::vector<CacheDylib>& cacheDylibs,
                                   std::string_view symbolName, std::optional<uint32_t> cacheIndex)
{
    if ( !cacheIndex.has_value() )
        return { };

    const CacheDylib& cacheDylib = cacheDylibs[cacheIndex.value()];
    std::optional<CacheDylib::BindTargetAndName> bindTargetAndName = cacheDylib.hasExportedSymbol(diag, symbolName.data(), CacheDylib::SearchMode::selfAndReexports);
    if ( diag.hasError() )
        return { };

    if ( !bindTargetAndName.has_value() )
        return { };

    const CacheDylib::BindTarget& bindTarget = bindTargetAndName->first;
    switch ( bindTarget.kind ) {
        case CacheDylib::BindTarget::Kind::absolute:
            // We can't have an absolute target class!  Just return nothing
            return { };
        case CacheDylib::BindTarget::Kind::inputImage:{
            // Convert from an input dylib offset to the cache dylib offset
            const CacheDylib::BindTarget::InputImage& inputImage = bindTarget.inputImage;
            return { inputImage.targetDylib, inputImage.targetRuntimeOffset };
        }
        case CacheDylib::BindTarget::Kind::cacheImage:
            // We shouldn't find a value in a cache image, only input images.
            diag.error("Shouldn't see cacheImage fixups at this point");
            return { };
    }
}

void SharedCacheBuilder::estimateIMPCaches()
{
    // Only LP64 is supported by the runtime
    if ( !this->config.layout.is64 )
        return;

    // Limited by ImpCacheEntry_v2::impOffset which is 38-bits.  For now limit to 16GB
    // as that is the maximum we know slide info v5 can get to
    if ( this->config.layout.cacheSize.rawValue() > 16_GB )
        return;

    // Only arm64* are is supported by the runtime
    if ( !this->options.arch.sameCpu(mach_o::Architecture::arm64) )
        return;

    // Skip everything if the JSON file is empty
    if ( this->options.objcOptimizations.map.empty() )
        return;

    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "estimateIMPCaches time");

    // Make sure libobjc has the section we need
    for ( const CacheDylib& cacheDylib : this->cacheDylibs ) {
        if ( cacheDylib.installName != "/usr/lib/libobjc.A.dylib" )
            continue;

        std::string_view segmentName = this->objcIMPCachesOptimizer.sharedCacheOffsetsSegmentName;
        std::string_view sectionName = this->objcIMPCachesOptimizer.sharedCacheOffsetsSectionName;
        if ( !cacheDylib.inputMF->hasSection(segmentName.data(), sectionName.data()) ) {
            // FIXME: Surface a warning here
            // diag.warning("libobjc's magical IMP caches shared cache offsets list section missing (metadata not optimized)");
            return;
        }

        // Also find the _objc_opt_preopt_caches_version symbol, which has the IMP caches version
        __block Diagnostics diag;
        cacheDylib.inputMF->withFileLayout(diag, ^(const mach_o::Layout &layout) {
            mach_o::Layout::FoundSymbol foundInfo;
            if ( !layout.findExportedSymbol(diag, "_objc_opt_preopt_caches_version", false, foundInfo) )
                return;

            // We only support header offsets in this dylib, as we are looking for self binds
            // which are likely only to classes
            if ( foundInfo.kind != mach_o::Layout::FoundSymbol::Kind::headerOffset )
                return;

            uint64_t vmAddr = layout.textUnslidVMAddr() + foundInfo.value;

            __block objc_visitor::Visitor objcVisitor = makeInputDylibObjCVisitor(cacheDylib);
            metadata_visitor::ResolvedValue value = objcVisitor.getValueFor(VMAddress(vmAddr));
            this->objcIMPCachesOptimizer.libobjcImpCachesVersion = *(int*)value.value();
        });
        if ( diag.hasError() )
            return;
    }

    // Find all the objc dylibs, classes, categories
    std::vector<imp_caches::Dylib>& dylibs = this->objcIMPCachesOptimizer.dylibs;
    dylibs.reserve(this->cacheDylibs.size());

    for ( const CacheDylib& cacheDylib : this->cacheDylibs ) {
        imp_caches::Dylib& dylib = dylibs.emplace_back(cacheDylib.installName);

        // Skip dylibs without chained fixups.  This simplifies binding superclasses across dylibs
        if ( !cacheDylib.inputMF->hasChainedFixupsLoadCommand() )
            continue;

        __block objc_visitor::Visitor objcVisitor = makeInputDylibObjCVisitor(cacheDylib);

        objcVisitor.forEachClassAndMetaClass(^(const objc_visitor::Class& objcClass, bool& stopClass) {
            bool isRootClass = objcClass.isRootClass(objcVisitor);
            imp_caches::Class impCacheClass(objcClass.getName(objcVisitor), objcClass.isMetaClass, isRootClass);

            objc_visitor::MethodList objcMethodList = objcClass.getBaseMethods(objcVisitor);
            uint32_t numMethods = objcMethodList.numMethods();
            impCacheClass.methods.reserve(numMethods);
            for ( uint32_t i = 0; i != numMethods; ++i ) {
                objc_visitor::Method objcMethod = objcMethodList.getMethod(objcVisitor, i);

                imp_caches::Method impCacheMethod(objcMethod.getName(objcVisitor));
                impCacheClass.methods.push_back(std::move(impCacheMethod));
            }

            dylib.classes.push_back(std::move(impCacheClass));

            // Add to the map in case anyone needs to reference this later
            imp_caches::FallbackClass classKey = {
                .installName = cacheDylib.installName,
                .className = impCacheClass.name,
                .isMetaClass = impCacheClass.isMetaClass
            };
            ObjCIMPCachesOptimizer::InputDylibLocation inputDylibLocation = {
                &cacheDylib,
                InputDylibVMAddress(objcClass.getVMAddress().rawValue())
            };
            objcIMPCachesOptimizer.classMap[classKey] = inputDylibLocation;
        });

        objcVisitor.forEachCategory(^(const objc_visitor::Category& objcCategory, bool& stopCategory) {
            if ( objcCategory.isForSwiftStubClass() )
                return;

            imp_caches::Category impCacheCategory(objcCategory.getName(objcVisitor));

            // instance methods
            {
                objc_visitor::MethodList objcMethodList = objcCategory.getInstanceMethods(objcVisitor);
                uint32_t numMethods = objcMethodList.numMethods();
                impCacheCategory.instanceMethods.reserve(numMethods);
                for ( uint32_t i = 0; i != numMethods; ++i ) {
                    objc_visitor::Method objcMethod = objcMethodList.getMethod(objcVisitor, i);

                    imp_caches::Method impCacheMethod(objcMethod.getName(objcVisitor));
                    impCacheCategory.instanceMethods.push_back(std::move(impCacheMethod));
                }
            }

            // class methods
            {
                objc_visitor::MethodList objcMethodList = objcCategory.getClassMethods(objcVisitor);
                uint32_t numMethods = objcMethodList.numMethods();
                impCacheCategory.classMethods.reserve(numMethods);
                for ( uint32_t i = 0; i != numMethods; ++i ) {
                    objc_visitor::Method objcMethod = objcMethodList.getMethod(objcVisitor, i);

                    imp_caches::Method impCacheMethod(objcMethod.getName(objcVisitor));
                    impCacheCategory.classMethods.push_back(std::move(impCacheMethod));
                }
            }

            dylib.categories.push_back(std::move(impCacheCategory));
        });
    }

    // Add every class to a map so that we can look them up in the next phase
    typedef std::unordered_map<VMOffset, const imp_caches::Class*, VMOffsetHash, VMOffsetEqual> DylibClasses;
    __block std::vector<DylibClasses> dylibClassMaps;
    dylibClassMaps.resize(this->cacheDylibs.size());

    for ( const CacheDylib& cacheDylib : this->cacheDylibs ) {
        imp_caches::Dylib& dylib = dylibs[cacheDylib.cacheIndex];
        DylibClasses& classMap = dylibClassMaps[cacheDylib.cacheIndex];

        __block objc_visitor::Visitor objcVisitor = makeInputDylibObjCVisitor(cacheDylib);

        __block uint32_t classIndex = 0;
        objcVisitor.forEachClassAndMetaClass(^(const objc_visitor::Class& objcClass, bool& stopClass) {
            imp_caches::Class& impCacheClass = dylib.classes[classIndex];
            VMOffset offsetInDylib = objcClass.getVMAddress() - objcVisitor.getOnDiskDylibChainedPointerBaseAddress();
            classMap[offsetInDylib] = &impCacheClass;
            ++classIndex;
        });
    }

    // Now that all the classes and categories have been added, link them together by finding class pointers
    // and superclass pointers
    for ( const CacheDylib& cacheDylib : this->cacheDylibs ) {
        imp_caches::Dylib& dylib = dylibs[cacheDylib.cacheIndex];

        // Skip dylibs with nothing to do
        if ( dylib.classes.empty() && dylib.categories.empty() )
            continue;

        struct BindTarget {
            std::string_view        symbolName;
            std::optional<uint32_t> targetDylibIndex;
            bool                    isWeakImport     = false;
        };

        auto& dylibMethodMap = objcIMPCachesOptimizer.methodMap[cacheDylib.installName];
        __block std::vector<BindTarget> bindTargets;
        __block Diagnostics diag;
        cacheDylib.inputMF->withFileLayout(diag, ^(const mach_o::Layout& layout) {
            mach_o::Fixups fixups(layout);

            fixups.forEachBindTarget(diag, false, 0, ^(const mach_o::Fixups::BindTargetInfo& info, bool& stop) {
                if ( info.libOrdinal == BIND_SPECIAL_DYLIB_SELF ) {
                    bindTargets.push_back({ info.symbolName, cacheDylib.cacheIndex, info.weakImport });
                } else if ( info.libOrdinal < 0 ) {
                    // A special ordinal such as weak.  Just put in a placeholder for now
                    bindTargets.push_back({ info.symbolName, std::nullopt, info.weakImport });
                } else {
                    assert(info.libOrdinal <= (int)cacheDylib.dependents.size());
                    const CacheDylib *targetDylib = cacheDylib.dependents[info.libOrdinal-1].dylib;
                    assert(info.weakImport || (targetDylib != nullptr));
                    std::optional<uint32_t> targetDylibIndex;
                    if ( targetDylib != nullptr )
                        targetDylibIndex = targetDylib->cacheIndex;
                    bindTargets.push_back({ info.symbolName, targetDylibIndex, info.weakImport });
                }

                if ( diag.hasError() )
                    stop = true;
            }, ^(const mach_o::Fixups::BindTargetInfo& info, bool& stop) {
                // This shouldn't happen with chained fixups
                assert(0);
            });
        });
        diag.assertNoError();

        __block objc_visitor::Visitor objcVisitor = makeInputDylibObjCVisitor(cacheDylib);

        // Walk each class and set the metaclass and superclass
        __block uint32_t classIndex = 0;
        objcVisitor.forEachClassAndMetaClass(^(const objc_visitor::Class& objcClass, bool& stopClass) {
            imp_caches::Class& impCacheClass = dylib.classes[classIndex];
            const DylibClasses& classMap = dylibClassMaps[cacheDylib.cacheIndex];

            // Regular classes need to set their metaclass pointer
            if ( !objcClass.isMetaClass ) {
                bool unusedPatchableClass = false;
                metadata_visitor::ResolvedValue isa = objcClass.getISA(objcVisitor, unusedPatchableClass);
                VMOffset offsetInDylib = isa.vmAddress() - objcVisitor.getOnDiskDylibChainedPointerBaseAddress();
                const imp_caches::Class* metaclass = classMap.at(offsetInDylib);
                impCacheClass.metaClass = metaclass;
            }

            // Classes and metaclasses need their superclass pointers set
            objcClass.withSuperclass(objcVisitor, ^(const dyld3::MachOFile::ChainedFixupPointerOnDisk *fixup, uint16_t pointerFormat) {
                // Skip null values
                if ( fixup->raw64 == 0 )
                    return;

                uint64_t runtimeOffset = 0;
                if ( fixup->isRebase(pointerFormat, objcVisitor.getOnDiskDylibChainedPointerBaseAddress().rawValue(), runtimeOffset) ) {
                    // Superclass is a rebase to a class in this image
                    VMOffset offsetInDylib(runtimeOffset);
                    const imp_caches::Class* superclass = classMap.at(offsetInDylib);
                    impCacheClass.superClass = superclass;
                    impCacheClass.superClassDylib = &dylib;
                } else {
                    // Hopefully a bind...
                    uint32_t bindOrdinal = 0;
                    int64_t bindAddend = 0;
                    if ( fixup->isBind(pointerFormat, bindOrdinal, bindAddend) ) {
                        const BindTarget& bindTarget = bindTargets[bindOrdinal];
                        FoundSymbol foundSymbol = findTargetClass(diag, this->cacheDylibs,
                                                                  bindTarget.symbolName, bindTarget.targetDylibIndex);
                        if ( foundSymbol.foundInDylib != nullptr ) {
                            const DylibClasses& targetDylibClassMap = dylibClassMaps[foundSymbol.foundInDylib->cacheIndex];
                            const imp_caches::Class* superclass = targetDylibClassMap.at(foundSymbol.offsetInDylib);
                            impCacheClass.superClass = superclass;
                            impCacheClass.superClassDylib = &dylibs.at(foundSymbol.foundInDylib->cacheIndex);
                        }
                    } else {
                        // Not a rebase, or a bind, or null.  What to do?
                        // For now, just don't set the superclass, as then the IMP caches builder will just skip this class
                    }
                }
            });
            diag.assertNoError();

            // Add methods to the map in case anyone needs to reference this later
            {
                objc_visitor::MethodList objcMethodList = objcClass.getBaseMethods(objcVisitor);
                uint32_t numMethods = objcMethodList.numMethods();
                for ( uint32_t i = 0; i != numMethods; ++i ) {
                    objc_visitor::Method objcMethod = objcMethodList.getMethod(objcVisitor, i);

                    imp_caches::BucketMethod methodKey = {
                        .className = impCacheClass.name,
                        .methodName = objcMethod.getName(objcVisitor),
                        .isInstanceMethod = !impCacheClass.isMetaClass
                    };

                    VMAddress impVMAddr = objcMethod.getIMPVMAddr(objcVisitor).value();
                    ObjCIMPCachesOptimizer::InputDylibLocation inputDylibLocation = {
                        &cacheDylib,
                        InputDylibVMAddress(impVMAddr.rawValue())
                    };
                    dylibMethodMap[methodKey] = inputDylibLocation;
                }
            }

            ++classIndex;
        });

        // Walk each category and set the class pointer
        __block uint32_t categoryIndex = 0;
        objcVisitor.forEachCategory(^(const objc_visitor::Category& objcCategory, bool& stopCategory) {
            if ( objcCategory.isForSwiftStubClass() )
                return;

            imp_caches::Category& impCacheCategory = dylib.categories[categoryIndex];
            const DylibClasses& classMap = dylibClassMaps[cacheDylib.cacheIndex];

            objcCategory.withClass(objcVisitor, ^(const dyld3::MachOFile::ChainedFixupPointerOnDisk *fixup, uint16_t pointerFormat) {
                // Skip null values
                if ( fixup->raw64 == 0 )
                    return;

                uint64_t runtimeOffset = 0;
                if ( fixup->isRebase(pointerFormat, objcVisitor.getOnDiskDylibChainedPointerBaseAddress().rawValue(), runtimeOffset) ) {
                    // Rebase to a class in this image. Should have been optimized by ld64, but oh well.  Perhaps there's multiple
                    // +load methods to prevent that optimization
                    VMOffset offsetInDylib(runtimeOffset);

                    // Note its ok for the class to be missing.  This seems to happen with Swift
                    auto it = classMap.find(offsetInDylib);
                    if ( it != classMap.end() ) {
                        const imp_caches::Class* cls = it->second;
                        impCacheCategory.cls = cls;
                        impCacheCategory.classDylib = &dylib;
                    }
                } else {
                    // Hopefully a bind...
                    uint32_t bindOrdinal = 0;
                    int64_t bindAddend = 0;
                    if ( fixup->isBind(pointerFormat, bindOrdinal, bindAddend) ) {
                        const BindTarget& bindTarget = bindTargets[bindOrdinal];
                        FoundSymbol foundSymbol = findTargetClass(diag, this->cacheDylibs,
                                                                  bindTarget.symbolName, bindTarget.targetDylibIndex);
                        if ( foundSymbol.foundInDylib != nullptr ) {
                            const DylibClasses& targetDylibClassMap = dylibClassMaps[foundSymbol.foundInDylib->cacheIndex];
                            const imp_caches::Class* cls = targetDylibClassMap.at(foundSymbol.offsetInDylib);
                            impCacheCategory.cls = cls;
                            impCacheCategory.classDylib = &dylibs.at(foundSymbol.foundInDylib->cacheIndex);
                        }
                    } else {
                        // Not a rebase, or a bind, or null.  What to do?
                        // For now, just don't set the class, as then the IMP caches builder will just skip this category
                    }
                }
            });

            // Add methods to the map in case anyone needs to reference this later
            if ( impCacheCategory.cls != nullptr ) {
                // instance methods
                {
                    objc_visitor::MethodList objcMethodList = objcCategory.getInstanceMethods(objcVisitor);
                    uint32_t numMethods = objcMethodList.numMethods();
                    for ( uint32_t i = 0; i != numMethods; ++i ) {
                        objc_visitor::Method objcMethod = objcMethodList.getMethod(objcVisitor, i);

                        imp_caches::BucketMethod methodKey = {
                            .className = impCacheCategory.cls->name,
                            .methodName = objcMethod.getName(objcVisitor),
                            .isInstanceMethod = true
                        };
                        VMAddress impVMAddr = objcMethod.getIMPVMAddr(objcVisitor).value();
                        ObjCIMPCachesOptimizer::InputDylibLocation inputDylibLocation = {
                            &cacheDylib,
                            InputDylibVMAddress(impVMAddr.rawValue())
                        };
                        dylibMethodMap[methodKey] = inputDylibLocation;
                    }
                }

                // class methods
                {
                    objc_visitor::MethodList objcMethodList = objcCategory.getClassMethods(objcVisitor);
                    uint32_t numMethods = objcMethodList.numMethods();
                    for ( uint32_t i = 0; i != numMethods; ++i ) {
                        objc_visitor::Method objcMethod = objcMethodList.getMethod(objcVisitor, i);

                        imp_caches::BucketMethod methodKey = {
                            .className = impCacheCategory.cls->name,
                            .methodName = objcMethod.getName(objcVisitor),
                            .isInstanceMethod = false
                        };
                        VMAddress impVMAddr = objcMethod.getIMPVMAddr(objcVisitor).value();
                        ObjCIMPCachesOptimizer::InputDylibLocation inputDylibLocation = {
                            &cacheDylib,
                            InputDylibVMAddress(impVMAddr.rawValue())
                        };
                        dylibMethodMap[methodKey] = inputDylibLocation;
                    }
                }
            }

            ++categoryIndex;
        });
    }

    this->objcIMPCachesOptimizer.builder = std::make_unique<imp_caches::Builder>(dylibs, this->options.objcOptimizations);

    // TODO: We could probably move the perfect hash later, and calculate it in parallel, if we can put a good estimate or upper bound on it
    // We should probably keep the piece here to walk the classes as that can perhaps give us a good estimate of the size of the IMP caches
    // themselves, minus the strings which need their own buffer
    this->objcIMPCachesOptimizer.builder->buildImpCaches();

    for ( const std::string& warning : this->objcIMPCachesOptimizer.builder->diags.warnings() ) {
        this->warning("IMP caches: %s", warning.data());
    }

    // Push all the IMP cache selectors in to the main selectors buffer.
    // We could try have an IMP cache selectors buffer and a regular selectors buffer, but that complicates
    // a bunch of code, such as choosing canonical selectors, as we'd have 2 places to look
    // We expect to run before the selectors pass, as the IMP cache selectors have to be placed first
    assert(this->objcSelectorOptimizer.selectorsMap.empty());
    assert(this->objcSelectorOptimizer.selectorsArray.empty());

    // First push the selectors in to the array in any order.  We'll sort by offset later
    this->objcIMPCachesOptimizer.builder->forEachSelector(^(std::string_view str, uint32_t bufferOffset) {
        this->objcSelectorOptimizer.selectorsArray.emplace_back(str, bufferOffset);
        this->objcSelectorOptimizer.selectorsMap[str] = VMOffset((uint64_t)bufferOffset);
    });

    std::sort(this->objcSelectorOptimizer.selectorsArray.begin(),
              this->objcSelectorOptimizer.selectorsArray.end(),
              [](const objc::ObjCString& a, const objc::ObjCString& b) {
        return a.second < b.second;
    });

    // The selectors after this point need to start where the IMP caches ended
    assert(this->objcSelectorOptimizer.selectorStringsTotalByteSize == 0);
    if ( !this->objcSelectorOptimizer.selectorsArray.empty() ) {
        const objc::ObjCString& lastString = this->objcSelectorOptimizer.selectorsArray.back();
        uint64_t lastStringEnd = lastString.second + lastString.first.size() + 1;
        this->objcSelectorOptimizer.selectorStringsTotalByteSize = (uint32_t)lastStringEnd;
    }

    // Add space for the IMP caches themselves
    this->objcIMPCachesOptimizer.dylibIMPCaches.resize(dylibs.size());
    size_t discardedCaches = 0;
    for ( uint32_t dylibIndex = 0; dylibIndex != dylibs.size(); ++dylibIndex ) {
        imp_caches::Dylib& dylib = dylibs[dylibIndex];
        ObjCIMPCachesOptimizer::IMPCacheMap& dylibIMPCaches = objcIMPCachesOptimizer.dylibIMPCaches[dylibIndex];
        for ( imp_caches::Class& cls : dylib.classes ) {
            std::optional<imp_caches::IMPCache> impCache = this->objcIMPCachesOptimizer.builder->getIMPCache(dylibIndex, cls.name, cls.isMetaClass);
            if ( !impCache.has_value() )
                continue;

            // rdar://147219191 (Selector bucket overflows in IMP caches result in malformed tables)
            // validate selector offsets point to matching buckets
            bool discard = false;
            for ( uint32_t slot = 0; slot < impCache->buckets.size(); ++slot ) {
                const imp_caches::Bucket& bucket = impCache->buckets[slot];
                if ( !bucket.isEmptyBucket ) {
                    uint32_t expectedSlot = (bucket.selOffset >> impCache->cache_shift) & impCache->cache_mask;
                    if ( expectedSlot != slot ) {
                        discard = true;
                        break;
                    }
                }
            }
            if ( discard ) {
                ++discardedCaches;
                continue;
            }

            VMOffset currentOffset((uint64_t)this->objcIMPCachesOptimizer.impCachesTotalByteSize);
            assert((this->objcIMPCachesOptimizer.impCachesTotalByteSize % 8) == 0);
            this->objcIMPCachesOptimizer.impCachesTotalByteSize += sizeof(ImpCacheHeader_v2);
            this->objcIMPCachesOptimizer.impCachesTotalByteSize += sizeof(ImpCacheEntry_v2) * impCache->buckets.size();

            const ObjCIMPCachesOptimizer::ClassKey classKey = { cls.name, cls.isMetaClass };
            ObjCIMPCachesOptimizer::IMPCacheAndOffset impCacheAndOffset = { std::move(impCache).value(), currentOffset };
            dylibIMPCaches[classKey] = std::move(impCacheAndOffset);
        }
    }

    if ( discardedCaches != 0 ) {
        this->warning("[ERROR] discarded IMP caches: %lu", discardedCaches);
    }

    if ( this->config.log.printStats ) {
        stats.add("  objc: found %lld imp cache selectors\n", (uint64_t)this->objcSelectorOptimizer.selectorsMap.size());
        stats.add("  objc: using %lld bytes\n", this->objcSelectorOptimizer.selectorStringsTotalByteSize);
    }
}

// Finds all the dylibs containing objc
void SharedCacheBuilder::findObjCDylibs()
{
    // driverKit has no objc
    if ( this->options.platform == Platform::driverKit )
        return;
#if __PUREDARWIN__
    // PureDarwin's libobjc reads none of the cache's selector, class or protocol tables,
    // with no objc dylibs every objc pass leaves the cache alone
    return;
#endif

    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "findObjCDylibs time");

    assert(this->objcOptimizer.objcDylibs.empty());
    for ( CacheDylib& cacheDylib : this->cacheDylibs ) {
        if ( cacheDylib.inputHdr == nullptr ) continue;

        if ( cacheDylib.inputHdr->hasObjC() )
            this->objcOptimizer.objcDylibs.push_back(&cacheDylib);
    }

    // While we're here, track how much space we need for the opts header and header info RO/RW
    this->objcOptimizer.optsHeaderByteSize = sizeof(ObjCOptimizationHeader);
    if ( config.layout.is64 ) {
        this->objcOptimizer.headerInfoReadOnlyByteSize = sizeof(ObjCOptimizer::header_info_ro_list_t);
        this->objcOptimizer.headerInfoReadOnlyByteSize += (uint32_t)this->objcOptimizer.objcDylibs.size() * sizeof(ObjCOptimizer::header_info_ro_64_t);

        this->objcOptimizer.headerInfoReadWriteByteSize = sizeof(ObjCOptimizer::header_info_rw_list_t);
        this->objcOptimizer.headerInfoReadWriteByteSize += (uint32_t)this->objcOptimizer.objcDylibs.size() * sizeof(ObjCOptimizer::header_info_rw_64_t);
    }
    else {
        this->objcOptimizer.headerInfoReadOnlyByteSize = sizeof(ObjCOptimizer::header_info_ro_list_t);
        this->objcOptimizer.headerInfoReadOnlyByteSize += (uint32_t)this->objcOptimizer.objcDylibs.size() * sizeof(ObjCOptimizer::header_info_ro_32_t);

        this->objcOptimizer.headerInfoReadWriteByteSize = sizeof(ObjCOptimizer::header_info_rw_list_t);
        this->objcOptimizer.headerInfoReadWriteByteSize += (uint32_t)this->objcOptimizer.objcDylibs.size() * sizeof(ObjCOptimizer::header_info_rw_32_t);
    }

    this->objcOptimizer.imageInfoSize = this->objcOptimizer.objcDylibs.size() * sizeof(objc::objc_image_info);

    if ( this->config.log.printStats ) {
        stats.add("  objc: found %lld objc dylibs\n", (uint64_t)this->objcOptimizer.objcDylibs.size());
    }
}

// Walk all the dylibs and build a map of canonical selectors
void SharedCacheBuilder::findCanonicalObjCSelectors()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return;

    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "findCanonicalObjCSelectors time");

    BLOCK_ACCCESSIBLE_ARRAY(std::vector<std::string_view>, dylibSelectors, cacheDylibs.size());
    Error err = parallel::forEach(this->cacheDylibs, ^(size_t index, CacheDylib& cacheDylib) {
        std::vector<std::string_view>& strings = dylibSelectors[index];

        __block std::unordered_set<const void*> seenStrings;
        forEachObjCMethodName(cacheDylib, ^(const char* str) {
            auto itAndInserted = seenStrings.insert(str);
            if ( itAndInserted.second )
                strings.push_back(str);
        });

        // sort strings as we used to walk the __objc_methname section in order, so by sorting we
        // should get close to possible to the old order
        std::sort(strings.begin(), strings.end(), [](const std::string_view& a, const std::string_view& b) {
            // note pointer comparison as we want the string location in the binary not its contents
            return a.data() < b.data();
        });

        return Error();
    });

    assert(!err.hasError());

    // Merge the results in serial

    // Reserve space for 2m selectors, as we have 1.4m as of writing
    const uint32_t numSelectorsToReserve = 1 << 21;
    this->objcSelectorOptimizer.selectorsMap.reserve(numSelectorsToReserve);
    this->objcSelectorOptimizer.selectorsArray.reserve(numSelectorsToReserve);

    // Process the magic selector first, so that we know its the base of all other strings
    // This is used later for relative method lists
    // Note this may have been added by IMP caches
    constexpr std::string_view magicSelector = "\xf0\x9f\xa4\xaf";
    if ( !this->objcSelectorOptimizer.selectorsArray.empty() ) {
        const objc::ObjCString& firstString = this->objcSelectorOptimizer.selectorsArray.front();
        assert(firstString.first == magicSelector);
        assert(firstString.second == 0);
    } else {
        assert(this->objcSelectorOptimizer.selectorsMap.empty());
        assert(this->objcSelectorOptimizer.selectorsArray.empty());
        assert(this->objcSelectorOptimizer.selectorStringsTotalByteSize == 0);
        this->objcSelectorOptimizer.selectorsMap.insert({ magicSelector, VMOffset((uint64_t)this->objcSelectorOptimizer.selectorStringsTotalByteSize) });
        this->objcSelectorOptimizer.selectorsArray.emplace_back(magicSelector, this->objcSelectorOptimizer.selectorStringsTotalByteSize);
        this->objcSelectorOptimizer.selectorStringsTotalByteSize += magicSelector.size() + 1;
    }

    for ( uint32_t i = 0; i != cacheDylibs.size(); ++i ) {
        const std::vector<std::string_view>& strings = dylibSelectors[i];
        for ( const std::string_view& string : strings ) {
            auto itAndInserted = this->objcSelectorOptimizer.selectorsMap.insert({ string, VMOffset((uint64_t)this->objcSelectorOptimizer.selectorStringsTotalByteSize) });
            if ( itAndInserted.second ) {
                // We inserted the string, so push the string in to the vector
                this->objcSelectorOptimizer.selectorsArray.emplace_back(string, this->objcSelectorOptimizer.selectorStringsTotalByteSize);
                this->objcSelectorOptimizer.selectorStringsTotalByteSize += string.size() + 1;
            }
        }
    }

    if ( this->config.log.printStats ) {
        uint64_t total = 0;
        for ( uint32_t i = 0; i != cacheDylibs.size(); ++i )
            total += dylibSelectors[i].size();

        stats.add("  objc: found %lld unique selectors\n", (uint64_t)this->objcSelectorOptimizer.selectorsArray.size());
        stats.add("  objc: from %lld input selectors\n", total);
    }
}

// Walk all the dylibs and build a map of canonical class names
void SharedCacheBuilder::findCanonicalObjCClassNames()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return;

    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "findCanonicalObjCClassNames time");

    BLOCK_ACCCESSIBLE_ARRAY(std::vector<std::string_view>, dylibObjectNames, cacheDylibs.size());
    Error err = parallel::forEach(this->cacheDylibs, ^(size_t index, CacheDylib& cacheDylib) {
        std::vector<std::string_view>& strings = dylibObjectNames[index];

        __block objc_visitor::Visitor objcVisitor = makeInputDylibObjCVisitor(cacheDylib);

        objcVisitor.forEachClassAndMetaClass(^(const objc_visitor::Class& objcClass, bool& stopClass) {
            strings.push_back(objcClass.getName(objcVisitor));
        });

        return Error();
    });

    assert(!err.hasError());

    // Merge the results in serial

    // Reserve space for 100k name strings, as we have 100k as of writing
    const uint32_t numNameStringsToReserve = 1 << 17;
    this->objcClassOptimizer.namesMap.reserve(numNameStringsToReserve);
    this->objcClassOptimizer.namesArray.reserve(numNameStringsToReserve);

    for ( uint32_t i = 0; i != cacheDylibs.size(); ++i ) {
        const std::vector<std::string_view>& strings = dylibObjectNames[i];
        for ( const std::string_view& string : strings ) {
            auto itAndInserted = this->objcClassOptimizer.namesMap.insert({ string, VMOffset((uint64_t)this->objcClassOptimizer.nameStringsTotalByteSize) });
            if ( itAndInserted.second ) {
                // We inserted the string, so push the string in to the vector
                this->objcClassOptimizer.namesArray.emplace_back(string, this->objcClassOptimizer.nameStringsTotalByteSize);
                this->objcClassOptimizer.nameStringsTotalByteSize += string.size() + 1;
            }
        }
    }

    if ( this->config.log.printStats ) {
        uint64_t total = 0;
        for ( uint32_t i = 0; i != cacheDylibs.size(); ++i )
            total += dylibObjectNames[i].size();

        stats.add("  objc: found %lld unique class names\n", (uint64_t)this->objcClassOptimizer.namesArray.size());
        stats.add("  objc: from %lld input class names\n", total);
    }
}

// Walk all the dylibs and build a map of canonical protocol names
void SharedCacheBuilder::findCanonicalObjCProtocolNames()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return;

    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "findCanonicalObjCProtocolNames time");

    BLOCK_ACCCESSIBLE_ARRAY(std::vector<std::string_view>, dylibObjectNames, cacheDylibs.size());
    Error err = parallel::forEach(this->cacheDylibs, ^(size_t index, CacheDylib& cacheDylib) {
        std::vector<std::string_view>& strings = dylibObjectNames[index];

        __block objc_visitor::Visitor objcVisitor = makeInputDylibObjCVisitor(cacheDylib);

        objcVisitor.forEachProtocol(^(const objc_visitor::Protocol& objcProtocol, bool& stopProtocol) {
            strings.push_back(objcProtocol.getName(objcVisitor));
        });

        return Error();
    });

    assert(!err.hasError());

    // Merge the results in serial

    // Reserve space for 100k name strings, as we have 100k as of writing
    const uint32_t numNameStringsToReserve = 1 << 17;
    this->objcProtocolOptimizer.namesMap.reserve(numNameStringsToReserve);
    this->objcProtocolOptimizer.namesArray.reserve(numNameStringsToReserve);

    for ( uint32_t i = 0; i != cacheDylibs.size(); ++i ) {
        const std::vector<std::string_view>& strings = dylibObjectNames[i];
        for ( const std::string_view& string : strings ) {
            auto itAndInserted = this->objcProtocolOptimizer.namesMap.insert({ string, VMOffset((uint64_t)this->objcProtocolOptimizer.nameStringsTotalByteSize) });
            if ( itAndInserted.second ) {
                // We inserted the string, so push the string in to the vector
                this->objcProtocolOptimizer.namesArray.emplace_back(string, this->objcProtocolOptimizer.nameStringsTotalByteSize);
                this->objcProtocolOptimizer.nameStringsTotalByteSize += string.size() + 1;
            }
        }
    }

    if ( this->config.log.printStats ) {
        uint64_t total = 0;
        for ( uint32_t i = 0; i != cacheDylibs.size(); ++i )
            total += dylibObjectNames[i].size();

        stats.add("  objc: found %lld unique protocol names\n", (uint64_t)this->objcProtocolOptimizer.namesArray.size());
        stats.add("  objc: from %lld input protocol names\n", total);
    }
}

// Walk all the dylibs and build a map of ObjC classes
void SharedCacheBuilder::findObjCClasses()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return;

    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "findObjCClasses time");

    struct ClassInfo
    {
        const char* name;
        VMAddress   vmAddr;
    };

    BLOCK_ACCCESSIBLE_ARRAY(std::vector<ClassInfo>, dylibClasses, this->objcOptimizer.objcDylibs.size());
    Error err = parallel::forEach(this->objcOptimizer.objcDylibs, ^(size_t index, CacheDylib*& cacheDylib) {
        std::vector<ClassInfo>& classInfos = dylibClasses[index];

        __block objc_visitor::Visitor objCVisitor = makeInputDylibObjCVisitor(*cacheDylib);

        objCVisitor.forEachClass(^(const objc_visitor::Class& objcClass, bool& stopClass) {
            ClassInfo classInfo = { objcClass.getName(objCVisitor), objcClass.getVMAddress() };
            classInfos.push_back(classInfo);
        });

        return Error();
    });

    assert(!err.hasError());

    // Merge the results in serial

    // Reserve space for 100k classes, as we have 100k as of writing
    const uint32_t numClassesToReserve = 1 << 17;
    this->objcClassOptimizer.classes.reserve(numClassesToReserve);

    for ( uint32_t i = 0; i != this->objcOptimizer.objcDylibs.size(); ++i ) {
        const std::vector<ClassInfo>& classInfos = dylibClasses[i];
        for ( const ClassInfo& classInfo : classInfos ) {
            this->objcClassOptimizer.classes.insert({ classInfo.name, { classInfo.vmAddr.rawValue(), i } });
        }
    }

    if ( this->config.log.printStats ) {
        stats.add("  objc: found %lld classes\n", (uint64_t)this->objcClassOptimizer.classes.size());
    }
}

// Scan a C++ or Swift length-mangled field.
static bool scanMangledField(const char*& string, const char* end,
                             const char*& field, int& length)
{
    // Leading zero not allowed.
    if ( *string == '0' )
        return false;

    length = 0;
    field  = string;
    while ( field < end ) {
        char c = *field;
        if ( !isdigit(c) )
            break;
        field++;
        if ( __builtin_smul_overflow(length, 10, &length) )
            return false;
        if ( __builtin_sadd_overflow(length, c - '0', &length) )
            return false;
    }

    string = field + length;
    return (length > 0) && (string <= end);
}

// copySwiftDemangledName
// Returns the pretty form of the given Swift-mangled class or protocol name.
// Returns std::nullopt if the string doesn't look like a mangled Swift name.
static std::optional<std::string> copySwiftDemangledName(const char* string, bool isProtocol = false)
{
    if ( !string )
        return std::nullopt;

    // Swift mangling prefix.
    if ( strncmp(string, isProtocol ? "_TtP" : "_TtC", 4) != 0 )
        return std::nullopt;
    string += 4;

    const char* end = string + strlen(string);

    // Module name.
    const char* prefix;
    int         prefixLength;
    if ( string[0] == 's' ) {
        // "s" is the Swift module.
        prefix       = "Swift";
        prefixLength = 5;
        string += 1;
    }
    else {
        if ( !scanMangledField(string, end, prefix, prefixLength) )
            return std::nullopt;
    }

    // Class or protocol name.
    const char* suffix;
    int         suffixLength;
    if ( !scanMangledField(string, end, suffix, suffixLength) )
        return std::nullopt;

    if ( isProtocol ) {
        // Remainder must be "_".
        if ( strcmp(string, "_") != 0 )
            return std::nullopt;
    }
    else {
        // Remainder must be empty.
        if ( string != end )
            return std::nullopt;
    }

    std::stringstream ss;
    ss << std::string_view(prefix, prefixLength) << '.' << std::string_view(suffix, suffixLength);
    return ss.str();
}

// Walk all the dylibs and build a map of ObjC protocols
void SharedCacheBuilder::findObjCProtocols()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return;

    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "findObjCProtocols time");

    struct ProtocolInfo
    {
        const char* name;
        VMAddress   vmAddr;
        std::string swiftDemangledName;
    };

    BLOCK_ACCCESSIBLE_ARRAY(std::vector<ProtocolInfo>, dylibProtocols, this->objcOptimizer.objcDylibs.size());
    Error err = parallel::forEach(this->objcOptimizer.objcDylibs, ^(size_t index, CacheDylib*& cacheDylib) {
        std::vector<ProtocolInfo>& protocoInfos = dylibProtocols[index];

        __block objc_visitor::Visitor objcVisitor = makeInputDylibObjCVisitor(*cacheDylib);

        objcVisitor.forEachProtocol(^(const objc_visitor::Protocol& objCProtocol, bool& stopProtocol) {
            // Some protocols are missing Swift demangled names.  Add it if they don't have it

            std::string swiftDemangledName;
            if ( !objCProtocol.getDemangledName(objcVisitor) ) {
                if ( std::optional<std::string> demangledName = copySwiftDemangledName(objCProtocol.getName(objcVisitor), true) ) {
                    swiftDemangledName = std::move(*demangledName);
                }
            }

            ProtocolInfo protocolInfo = { objCProtocol.getName(objcVisitor), objCProtocol.getVMAddress(), std::move(swiftDemangledName) };
            protocoInfos.push_back(std::move(protocolInfo));
        });

        return Error();
    });

    assert(!err.hasError());

    // Merge the results in serial

    // FIXME: This is a lie
    // Reserve space for 32k protocols, as we have 30k as of writing
    const uint32_t numClassesToReserve = 1 << 15;
    this->objcProtocolOptimizer.protocols.reserve(numClassesToReserve);

    for ( uint32_t i = 0; i != this->objcOptimizer.objcDylibs.size(); ++i ) {
        const std::vector<ProtocolInfo>& protocolInfos = dylibProtocols[i];
        for ( const ProtocolInfo& protocolInfo : protocolInfos ) {
            this->objcProtocolOptimizer.protocols.insert({ protocolInfo.name, { protocolInfo.vmAddr.rawValue(), i } });

            if ( !protocolInfo.swiftDemangledName.empty() ) {
                if ( !this->objcProtocolOptimizer.swiftDemangledNamesMap.contains(protocolInfo.swiftDemangledName) ) {
                    // We will insert the string, so push the string in to the list
                    this->objcProtocolOptimizer.swiftDemangledNames.push_back(protocolInfo.swiftDemangledName);

                    // Get the string from the list as it owns the string memory
                    std::string_view string(this->objcProtocolOptimizer.swiftDemangledNames.back());

                    this->objcProtocolOptimizer.swiftDemangledNamesMap[string] = VMOffset((uint64_t)this->objcProtocolOptimizer.swiftDemangledNameStringsTotalByteSize);
                    this->objcProtocolOptimizer.swiftDemangledNameStringsTotalByteSize += protocolInfo.swiftDemangledName.size() + 1;
                }
            }
        }
    }

    if ( this->config.log.printStats ) {
        stats.add("  objc: found %lld protocols\n", (uint64_t)this->objcProtocolOptimizer.protocols.size());
    }
}

// Walk all the dylibs and build a map of ObjC categories
void SharedCacheBuilder::findObjCCategories()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return;

    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "findObjCCategories time");

    // Reserve space for 15k categories, as we have 10k as of writing
    const uint32_t numCategoriesToReserve = 1 << 14;
    this->objcCategoryOptimizer.categories.reserve(numCategoriesToReserve);
    size_t objcIndex = 0;
    for (size_t cacheIndex = 0; cacheIndex < this->cacheDylibs.size(); cacheIndex++) {
        CacheDylib& cacheDylib = this->cacheDylibs[cacheIndex];
        if ( !cacheDylib.inputHdr->hasObjC() )
            continue;

        // Skip dylibs with opcode fixups, as the Category visitor operates on chained fixups to find classes
        if ( cacheDylib.inputMF->hasOpcodeFixups() ) {
            this->objcCategoryOptimizer.excludedDylibs.insert(objcIndex);
            objcIndex++;
            continue;
        }
        struct BindTarget {
            std::string_view        symbolName;
            std::optional<uint32_t> targetDylibIndex;
            bool                    isWeakImport     = false;
        };
        __block std::vector<BindTarget> bindTargets;
        __block Diagnostics diag;
        cacheDylib.inputMF->withFileLayout(diag, ^(const mach_o::Layout& layout) {
            mach_o::Fixups fixups(layout);

            fixups.forEachBindTarget(diag, false, 0, ^(const mach_o::Fixups::BindTargetInfo& info, bool& stop) {
                if ( info.libOrdinal == BIND_SPECIAL_DYLIB_SELF ) {
                    bindTargets.push_back({ info.symbolName, cacheDylib.cacheIndex, info.weakImport });
                } else if ( info.libOrdinal < 0 ) {
                    // A special ordinal such as weak.  Just put in a placeholder for now
                    bindTargets.push_back({ info.symbolName, std::nullopt, info.weakImport });
                } else {
                    assert(info.libOrdinal <= (int)cacheDylib.dependents.size());
                    const CacheDylib *targetDylib = cacheDylib.dependents[info.libOrdinal-1].dylib;
                    assert(info.weakImport || (targetDylib != nullptr));
                    std::optional<uint32_t> targetDylibIndex;
                    if ( targetDylib != nullptr )
                        targetDylibIndex = targetDylib->cacheIndex;
                    bindTargets.push_back({ info.symbolName, targetDylibIndex, info.weakImport });
                }

                if ( diag.hasError() )
                    stop = true;
            }, ^(const mach_o::Fixups::BindTargetInfo& info, bool& stop) {
                // This shouldn't happen with chained fixups
                assert(0);
            });
        });
        diag.assertNoError();

        __block objc_visitor::Visitor objCVisitor = makeInputDylibObjCVisitor(cacheDylib);

        __block bool categoriesHaveClassProperties = false;
        objCVisitor.withImageInfo(^(const uint32_t version, const uint32_t flags) {
            const uint64_t hasCategoryClassPropertiesFlag = (1 << 6);
            categoriesHaveClassProperties = (flags & hasCategoryClassPropertiesFlag);
        });

        objCVisitor.forEachCategory(^(const objc_visitor::Category &objcCategory, bool &stopCategory) {

            // Skip catlist2 entries.  These are only for Swift stub classes
            if ( objcCategory.isForSwiftStubClass() )
                return;

            __block ObjCCategoryOptimizer::Category objCCategoryInfo(objcCategory.getName(objCVisitor));
            objCCategoryInfo.dylibObjcIndex = objcIndex;
            objCCategoryInfo.vmAddress = objcCategory.getVMAddress();

            objcCategory.withClass(objCVisitor, ^(const dyld3::MachOFile::ChainedFixupPointerOnDisk *fixup, uint16_t pointerFormat) {
                assert(fixup->raw64 != 0);

                uint64_t runtimeOffset = 0;
                if ( fixup->isRebase(pointerFormat, objCVisitor.getOnDiskDylibChainedPointerBaseAddress().rawValue(), runtimeOffset) ) {
                    // Rebase to a class in this image.
                    objCCategoryInfo.classDylibIndex = cacheDylib.cacheIndex;
                    objCCategoryInfo.classVMAddress = VMAddress(runtimeOffset);
                } else {
                    uint32_t bindOrdinal = 0;
                    int64_t bindAddend = 0;
                    if ( fixup->isBind(pointerFormat, bindOrdinal, bindAddend) ) {
                        BindTarget& bindTarget = bindTargets[bindOrdinal];
                        FoundSymbol foundSymbol = findTargetClass(diag, this->cacheDylibs,
                                                                  bindTarget.symbolName,
                                                                  bindTarget.targetDylibIndex);
                        if ( foundSymbol.foundInDylib == nullptr ) {
                            // Ignore category if class is missing. Usually due to a weak-link
                            if ( !bindTarget.isWeakImport ) {
                                this->warning("Class %s could not be found for category %s in %s.", bindTarget.symbolName.data(), objCCategoryInfo.name.data(), cacheDylib.installName.data());
                            }
                            return;
                        }
                        objCCategoryInfo.classVMAddress = VMAddress(foundSymbol.offsetInDylib.rawValue());
                        objCCategoryInfo.classDylibIndex = foundSymbol.foundInDylib->cacheIndex;
                    } else {
                        assert(0);
                    }
                }
            });

            if ( !objCCategoryInfo.classVMAddress.has_value() )
                return;

            // instance methods
            {
                objc_visitor::MethodList objcMethodList = objcCategory.getInstanceMethods(objCVisitor);
                uint32_t numMethods = objcMethodList.numMethods();
                if ( numMethods > 0 )
                    objCCategoryInfo.iMethodListVMAddress = objcMethodList.getVMAddress().value();
            }
            
            // class methods
            {
                objc_visitor::MethodList objcMethodList = objcCategory.getClassMethods(objCVisitor);
                uint32_t numMethods = objcMethodList.numMethods();
                if ( numMethods > 0 )
                    objCCategoryInfo.cMethodListVMAddress = objcMethodList.getVMAddress().value();
            }

            // protocols
            {
                objc_visitor::ProtocolList protocols = objcCategory.getProtocols(objCVisitor);
                uint64_t numProtocols = protocols.numProtocols(objCVisitor);
                if ( numProtocols > 0 )
                    objCCategoryInfo.protocolListVMAddress = protocols.getVMAddress().value();
            }

            // instance properties
            {
                objc_visitor::PropertyList objcPropertyList = objcCategory.getInstanceProperties(objCVisitor);
                uint64_t numProperties = objcPropertyList.numProperties();
                if ( numProperties > 0 )
                    objCCategoryInfo.iPropertyListVMAddress = objcPropertyList.getVMAddress().value();
            }

            // class properties
            if ( categoriesHaveClassProperties ) {
                objc_visitor::PropertyList objcPropertyList = objcCategory.getClassProperties(objCVisitor);
                uint64_t numProperties = objcPropertyList.numProperties();
                if ( numProperties > 0 )
                    objCCategoryInfo.cPropertyListVMAddress = objcPropertyList.getVMAddress().value();
            }
            this->objcCategoryOptimizer.categories.push_back(std::move(objCCategoryInfo));
        });
        objcIndex++;
    }

    if ( this->config.log.printStats ) {
        stats.add("  objc: found %lld categories\n", (uint64_t)this->objcCategoryOptimizer.categories.size());
    }
}

static uint32_t hashTableSize(uint32_t maxElements, uint32_t perElementData)
{
    uint32_t elementsWithPadding = maxElements * 11 / 10; // if close to power of 2, perfect hash may fail, so don't get within 10% of that
    uint32_t powTwoCapacity      = 1 << (32 - __builtin_clz(elementsWithPadding - 1));
    uint32_t headerSize          = 4 * (8 + 256);
    uint32_t totalSize = headerSize + powTwoCapacity / 2 + powTwoCapacity + powTwoCapacity * perElementData;

    // Add in a little extra room for very small tables when we are building unit tests
    return std::max(totalSize, 4096U);
}

void SharedCacheBuilder::estimateObjCHashTableSizes()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return;

    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "estimateObjCHashTableSizes time");

    // Class/protocol tables have duplicates, which need extra entries
    uint32_t numClassesWithDuplicates = 0;
    for ( uint64_t i = 0, e = this->objcClassOptimizer.classes.bucket_count(); i != e; ++i ) {
        size_t bucketSize = this->objcClassOptimizer.classes.bucket_size(i);
        if ( bucketSize > 1 )
            numClassesWithDuplicates += (uint32_t)bucketSize;
    }
    uint32_t numProtocolsWithDuplicates = 0;
    for ( uint64_t i = 0, e = this->objcProtocolOptimizer.protocols.bucket_count(); i != e; ++i ) {
        size_t bucketSize = this->objcProtocolOptimizer.protocols.bucket_size(i);
        if ( bucketSize > 1 )
            numProtocolsWithDuplicates += (uint32_t)bucketSize;
    }

    this->objcSelectorOptimizer.selectorHashTableTotalByteSize = hashTableSize((uint32_t)this->objcSelectorOptimizer.selectorsArray.size(), 5);
    this->objcClassOptimizer.classHashTableTotalByteSize       = hashTableSize((uint32_t)this->objcClassOptimizer.classes.size(), 13) + (numClassesWithDuplicates * sizeof(uint64_t));
    this->objcProtocolOptimizer.protocolHashTableTotalByteSize = hashTableSize((uint32_t)this->objcProtocolOptimizer.protocols.size(), 13) + (numProtocolsWithDuplicates * sizeof(uint64_t));

    if ( this->config.log.printStats ) {
        stats.add("  objc: selector hash table estimated size: %lld\n", (uint64_t)this->objcSelectorOptimizer.selectorHashTableTotalByteSize);
        stats.add("  objc: class hash table estimated size: %lld\n", (uint64_t)this->objcClassOptimizer.classHashTableTotalByteSize);
        stats.add("  objc: protocol hash table estimated size: %lld\n", (uint64_t)this->objcProtocolOptimizer.protocolHashTableTotalByteSize);
    }
}

void SharedCacheBuilder::calculateObjCCanonicalProtocolsSize()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return;

    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "calculateObjCCanonicalProtocolsSize time");

    uint64_t protocolSize = objc_visitor::Protocol::getSize(this->config.layout.is64);

    // We emit 1 protocol for each name, choosing an arbitrary one as the canonical one
    this->objcProtocolOptimizer.canonicalProtocolsTotalByteSize = (uint32_t)(this->objcProtocolOptimizer.namesArray.size() * protocolSize);

    if ( this->config.log.printStats ) {
        stats.add("  objc: canonical protocols size: %lld\n", (uint64_t)this->objcProtocolOptimizer.canonicalProtocolsTotalByteSize);
    }
}

void SharedCacheBuilder::calculateObjCCategoriesSize()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return;

    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "calculateObjCCanonicalCategoriesSize time");

    uint64_t sizeAndCountSize = sizeof(struct ListOfListsEntry);
    uint64_t listEntrySize = sizeof(struct ListOfListsEntry);

    // Add an empty method list that all lists of lists can use if the need it
    // This is used for classes when they don't have method lists, but we want them to
    // FIXME: Get the size from somewhere.  Its really the { uint32_t entsize; uint32_t count }
    this->objcCategoryOptimizer.categoriesTotalByteSize += 8;

    // This will allocate one listEntrySize for each category list.
    // We might end up using less if the category does not extend a specific list.
    // This will also allocate one listEntrySize and one sizeAndCountSize
    // for every list in the original class.
    // We might end up using less due to multiple categories extending the same class.
    for ( auto& categoryInfo : this->objcCategoryOptimizer.categories ) {

        if ( categoryInfo.iMethodListVMAddress.has_value()) {
            // instance methods
            this->objcCategoryOptimizer.categoriesTotalByteSize += sizeAndCountSize;
            this->objcCategoryOptimizer.categoriesTotalByteSize += listEntrySize;
            // original instance methods
            this->objcCategoryOptimizer.categoriesTotalByteSize += listEntrySize;
        }
        if ( categoryInfo.cMethodListVMAddress.has_value()) {
            // class methods
            this->objcCategoryOptimizer.categoriesTotalByteSize += sizeAndCountSize;
            this->objcCategoryOptimizer.categoriesTotalByteSize += listEntrySize;
            // original class methods
            this->objcCategoryOptimizer.categoriesTotalByteSize += listEntrySize;
        }
        if ( categoryInfo.protocolListVMAddress.has_value()) {
            // protocols
            this->objcCategoryOptimizer.categoriesTotalByteSize += sizeAndCountSize;
            this->objcCategoryOptimizer.categoriesTotalByteSize += listEntrySize;
            // original protocols
            this->objcCategoryOptimizer.categoriesTotalByteSize += listEntrySize;
        }
        if ( categoryInfo.iPropertyListVMAddress.has_value()) {
            // instance properties
            this->objcCategoryOptimizer.categoriesTotalByteSize += sizeAndCountSize;
            this->objcCategoryOptimizer.categoriesTotalByteSize += listEntrySize;
            // original instance properties
            this->objcCategoryOptimizer.categoriesTotalByteSize += listEntrySize;
        }
        if ( categoryInfo.cPropertyListVMAddress.has_value()) {
            // instance properties
            this->objcCategoryOptimizer.categoriesTotalByteSize += sizeAndCountSize;
            this->objcCategoryOptimizer.categoriesTotalByteSize += listEntrySize;
            // original class properties
            this->objcCategoryOptimizer.categoriesTotalByteSize += listEntrySize;
        }
    }

    if ( this->config.log.printStats ) {
        stats.add("  objc: categories size: %lld\n", (uint64_t)this->objcCategoryOptimizer.categoriesTotalByteSize);
    }
}

// Each conformance entry is 3 uint64_t's internally, plus the space for the hash table
static uint32_t swiftHashTableSize(uint32_t maxElements)
{
    // Each bucket is 5-bytes large.  1-byte for the check byte, and 4 for the offset
    const uint32_t perElementData = 5;

    // Small tables break the estimate.  Assume they are slightly larger
    maxElements = std::max(maxElements, 16U);

    uint32_t elementsWithPadding = maxElements*11/10; // if close to power of 2, perfect hash may fail, so don't get within 10% of that
    uint32_t powTwoCapacity = 1 << (32 - __builtin_clz(elementsWithPadding - 1));
    uint32_t headerSize = 4*(8+256);
    uint32_t hashTableSize = headerSize + powTwoCapacity/2 + powTwoCapacity + powTwoCapacity*perElementData;

    // Add in the 3 uint64_t's for the payload
    return hashTableSize + (3 * sizeof(uint64_t) * maxElements);
}

static uint32_t ptrHashTableSize(uint32_t maxElement, uint32_t numPointerKeys)
{
    return swiftHashTableSize(maxElement) + numPointerKeys * sizeof(uint64_t);
}

void SharedCacheBuilder::estimateSwiftHashTableSizes()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return;

    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "estimateSwiftHashTableSizes time");

    this->swiftOptimizer.optsHeaderByteSize = sizeof(SwiftOptimizationHeader);

    __block uint32_t numTypeConformances = 0;
    __block uint32_t numMetadataConformances = 0;
    __block uint32_t numForeignConformances = 0;

    for ( const CacheDylib& cacheDylib : this->cacheDylibs ) {
        __block SwiftVisitor swiftVisitor = makeInputDylibSwiftVisitor(cacheDylib);

        swiftVisitor.forEachProtocolConformance(^(const SwiftConformance &swiftConformance,
                                                  bool &stopConformance) {
            typedef SwiftConformance::SwiftProtocolConformanceFlags SwiftProtocolConformanceFlags;
            typedef SwiftConformance::SwiftTypeRefPointer SwiftTypeRefPointer;

            auto flags = swiftConformance.getProtocolConformanceFlags(swiftVisitor);
            switch ( flags.typeReferenceKind() ) {
                case SwiftProtocolConformanceFlags::TypeReferenceKind::directTypeDescriptor:
                case SwiftProtocolConformanceFlags::TypeReferenceKind::indirectTypeDescriptor:
                    ++numTypeConformances;

                    // We don't know for sure if we have foreign metadata, as we don't know
                    // if something like a NULL weak import will happen.  For now just assume
                    // all type entries have a foreign type
                    ++numForeignConformances;
                    break;
                case SwiftProtocolConformanceFlags::TypeReferenceKind::directObjCClassName: {
                    // We have 1 metadata conformance for each class with that name
                    SwiftTypeRefPointer typeRef = swiftConformance.getTypeRef(swiftVisitor);
                    const char* className = typeRef.getClassName(swiftVisitor);
                    size_t classCount = this->objcClassOptimizer.classes.count(className);

                    // Assume we always have at least 1 class with the name.  It would be
                    // odd not to have one
                    if ( classCount == 0 )
                        classCount = 1;

                    numMetadataConformances += classCount;
                    break;
                }
                case SwiftProtocolConformanceFlags::TypeReferenceKind::indirectObjCClass:
                    ++numMetadataConformances;
                    break;
            }
        });
    }

    auto& optimizer = this->swiftOptimizer;

    if ( swiftPrespecializedDylib ) {
        Diagnostics diagVal;
        Diagnostics& diag = diagVal;
        SwiftVisitor swiftVisitorVal = makeInputDylibSwiftVisitor(*swiftPrespecializedDylib);
        SwiftVisitor& swiftVisitor = swiftVisitorVal;
        swiftVisitor.forEachPointerHashTable(diag, ^(metadata_visitor::ResolvedValue sectionBase, size_t tableIndex, uint8_t *tableStart, size_t numEntries) {
            assert(optimizer.prespecializedMetadataHashTables.size() == tableIndex);

            PointerHashTableOptimizerInfo& tableInfo = optimizer.prespecializedMetadataHashTables.emplace_back();
            swiftVisitor.forEachPointerHashTableRelativeEntry(diag, tableStart, VMAddress(0ull), ^(size_t index, std::span<uint64_t> keys, uint64_t value) {
                assert(!keys.empty() && "pointer keys can't be empty");

                ++tableInfo.numEntries;
                tableInfo.numPointerKeys += (uint32_t)keys.size();
            });

            tableInfo.size = ptrHashTableSize(tableInfo.numEntries, tableInfo.numPointerKeys);
            assert(tableInfo.numEntries == numEntries);
        });
    }

    optimizer.typeConformancesHashTableSize = swiftHashTableSize(numTypeConformances);
    optimizer.metadataConformancesHashTableSize = swiftHashTableSize(numMetadataConformances);
    optimizer.foreignTypeConformancesHashTableSize = swiftHashTableSize(numForeignConformances);

    if ( this->config.log.printStats ) {
        stats.add("  swift: type hash table estimated size: %lld (from %d entries)\n",
                  (uint64_t)optimizer.typeConformancesHashTableSize, numTypeConformances);
        stats.add("  swift: metadata hash table estimated size: %lld (from %d entries)\n", (uint64_t)optimizer.metadataConformancesHashTableSize, numMetadataConformances);
        stats.add("  swift: foreign metadata hash table estimated size: %lld (from %d entries)\n", (uint64_t)optimizer.foreignTypeConformancesHashTableSize, numForeignConformances);

        stats.add("  swift: prespecialized metadata hash tables %lu\n", optimizer.prespecializedMetadataHashTables.size());
        for ( int i = 0; i < optimizer.prespecializedMetadataHashTables.size(); ++i ) {
            const PointerHashTableOptimizerInfo& tableInfo = optimizer.prespecializedMetadataHashTables[i];
            stats.add("  swift: prespecialized metadata hash table #%d. estimated size: %lld (from %u entries)\n", i, (uint64_t)tableInfo.size, tableInfo.numEntries);
        }
    }
}

void SharedCacheBuilder::calculateCacheDylibsTrie()
{
    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "calculateCacheDylibsTrie time");

    // build up all Entries in trie
    std::vector<DylibIndexTrie::Entry>        dylibEntries;
    std::unordered_map<std::string, uint32_t> dylibPathToDylibIndex;
    for ( uint32_t index = 0; index != this->cacheDylibs.size(); ++index ) {
        // FIXME: Change the Trie to std::string_view then stop making this temporary string
        const CacheDylib& cacheDylib = this->cacheDylibs[index];
        std::string installName(cacheDylib.installName);
        dylibEntries.push_back(DylibIndexTrie::Entry(installName, DylibIndex(index)));
        dylibPathToDylibIndex[installName] = index;

        // The dylib install name might not match its path, eg, libstdc++ or Cryptex paths
        // Add the path too if we have it
        if ( installName != cacheDylib.inputFile->path ) {
            dylibEntries.push_back(DylibIndexTrie::Entry(cacheDylib.inputFile->path, DylibIndex(index)));
            dylibPathToDylibIndex[cacheDylib.inputFile->path] = index;
        }
    }

    for ( const FileAlias& alias : inputAliases ) {
        const auto& pos = dylibPathToDylibIndex.find(alias.realPath);
        if ( pos != dylibPathToDylibIndex.end() ) {
            dylibEntries.push_back(DylibIndexTrie::Entry(alias.aliasPath.c_str(), pos->second));
        }
    }

    // For each alias, also see if we have intermediate aliases
    // This is the "Current -> A" symlink in say "/S/L/F/CF.fw/Current/CF"
    if ( this->options.platform == Platform::macOS ) {
        for ( const cache_builder::FileAlias& alias : this->inputIntermediateAliases ) {
            const auto& pos = dylibPathToDylibIndex.find(alias.realPath);
            if ( pos != dylibPathToDylibIndex.end() ) {
                dylibEntries.push_back(DylibIndexTrie::Entry(alias.aliasPath.c_str(), pos->second));
            }
        }
    }

    DylibIndexTrie        dylibsTrie(dylibEntries);
    std::vector<uint8_t>& trieBytes = this->dylibTrieOptimizer.dylibsTrie;
    dylibsTrie.emit(trieBytes);
    while ( (trieBytes.size() % 8) != 0 )
        trieBytes.push_back(0);

    if ( this->config.log.printStats ) {
        stats.add("  dylibs trie estimated size: %lld\n", (uint64_t)this->dylibTrieOptimizer.dylibsTrie.size());
    }
}

void SharedCacheBuilder::initializePatchTableOptimizer()
{
    // Reserve space for the patch infos, one per dylib
    // TODO: Just move these to the dylib.  We don't really need them to be owned by the PatchTableOptimizer
    this->patchTableOptimizer.patchInfos.resize(this->cacheDylibs.size());
}

void SharedCacheBuilder::estimateFunctionVariantsSize()
{
    this->functionVariantsOptimizer.fvInfoTotalByteSize = sizeof(dyld_cache_function_variant_entry) * 256;  // FIXME
}

void SharedCacheBuilder::estimatePrewarmingSize()
{
    // Skip everything if the JSON file is empty
    if ( this->options.prewarmingOptimizations.empty() )
        return;

    using json::Node;
    using json::NodeValueType;

    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "estimatePrewarmingSize time");

    Diagnostics diag;
    Node rootNode = json::readJSON(diag, this->options.prewarmingOptimizations.data(),
                                   this->options.prewarmingOptimizations.size(),
                                   false /* useJSON5 */);
    if ( diag.hasError() )
        return;

    // Format is something like:
    // [
    //     {
    //         "install_name": "..."
    //         "locations": [
    //             {
    //                 "name": "symbol name",
    //                 "offset": 0
    //             }
    //         ]
    //     },
    // ...
    // ]
    if ( rootNode.type != NodeValueType::Array )
        return;

    uint64_t numElements = 0;
    for ( const Node& fileNode : rootNode.array ) {
        auto locationsIt = fileNode.map.find("locations");
        if ( locationsIt == fileNode.map.end() ) {
            // FIXME: Should we error out if the JSON isn't what we expect
            // For now just skip bad data
            continue;
        }

        if ( locationsIt->second.type != NodeValueType::Array ) {
            // FIXME: Should we error out if the JSON isn't what we expect
            // For now just skip bad data
            continue;
        }

        numElements += locationsIt->second.array.size();
    }

    this->prewarmingOptimizer.prewarmingByteSize = 0;
    this->prewarmingOptimizer.prewarmingByteSize += sizeof(dyld_prewarming_header);
    this->prewarmingOptimizer.prewarmingByteSize += numElements * sizeof(dyld_prewarming_entry);
    this->prewarmingOptimizer.prewarmingByteSize = (uint32_t)alignTo((uint64_t)this->prewarmingOptimizer.prewarmingByteSize, 8);

    if ( this->config.log.printStats ) {
        stats.add("  dyld4 prewarming estimated size: %lld\n", (uint64_t)this->prewarmingOptimizer.prewarmingByteSize);
    }
}

void SharedCacheBuilder::estimateCacheLoadersSize()
{
    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "estimateCacheLoadersSize time");

    // Dylib loaders are normally just a PrebuiltLoader, a path, and an array of dependents
    // But on macOS they may also contain patch tables
    {
        __block uint64_t size = sizeof(dyld4::PrebuiltLoaderSet);
        for ( const CacheDylib& cacheDylib : this->cacheDylibs ) {
            size += sizeof(dyld4::PrebuiltLoader);
            size += cacheDylib.installName.size() + 1;
            size += cacheDylib.inputFile->path.size() + 1;
            size = alignTo(size, alignof(dyld4::Loader::LoaderRef));
            size += sizeof(dyld4::Loader::LoaderRef) * cacheDylib.dependents.size();
            size += sizeof(Loader::LinkedDylibAttributes) * cacheDylib.dependents.size();
            size += sizeof(Loader::FileValidationInfo);
            size += sizeof(Loader::Region) * cacheDylib.segments.size();

            // iOSMac dylibs likely contain a patch table
            if ( (this->options.platform == Platform::macOS)
                && startsWith(cacheDylib.installName, "/System/iOSSupport") ) {
                __block Diagnostics diag;
                cacheDylib.inputMF->withFileLayout(diag, ^(const mach_o::Layout& layout) {
                    mach_o::ExportTrie exportTrie(layout);
                    exportTrie.forEachExportedSymbol(diag,
                                                     ^(const char *symbolName, uint64_t imageOffset,
                                                       uint64_t flags, uint64_t other,
                                                       const char *importName, bool &stop) {
                        size += sizeof(Loader::DylibPatch);
                    });
                });
            }
        }

        this->prebuiltLoaderBuilder.cacheDylibsLoaderSize = size;
    }

    // Estimating the size of executable loaders is hard as they may contain ObjC/Swift hash tables,
    // patch tables, etc.  For now, 20KB/executable seems about right
    // FIXME: Small programs like daemons need just 500 bytes or so, but large /Applications need up to 1MB
    // Come up with a better estimate
    this->prebuiltLoaderBuilder.executablesLoaderSize = 30_KB * this->exeInputFiles.size();

    // Estimate the trie size
    // Assume they are all at a high offset
    const uint32_t fakeOffset = 1 << 24;
    __block std::vector<DylibIndexTrie::Entry> trieEntrys;
    for ( const InputFile* inputFile : this->exeInputFiles ) {
        trieEntrys.push_back(DylibIndexTrie::Entry(inputFile->path, DylibIndex(fakeOffset)));

        // Add cdHashes to the trie so that we can look up by cdHash at runtime
        // Assumes that cdHash strings at runtime use lowercase a-f digits
        uint32_t codeSignFileOffset = 0;
        uint32_t codeSignFileSize   = 0;
        if ( ((const Header*)inputFile->mf)->hasCodeSignature(codeSignFileOffset, codeSignFileSize) ) {
            auto handler = ^(const uint8_t cdHash[20]) {
                std::string cdHashStr = "/cdhash/";
                cdHashStr.reserve(24);
                for ( int i = 0; i < 20; ++i ) {
                    uint8_t byte    = cdHash[i];
                    uint8_t nibbleL = byte & 0x0F;
                    uint8_t nibbleH = byte >> 4;
                    if ( nibbleH < 10 )
                        cdHashStr += '0' + nibbleH;
                    else
                        cdHashStr += 'a' + (nibbleH - 10);
                    if ( nibbleL < 10 )
                        cdHashStr += '0' + nibbleL;
                    else
                        cdHashStr += 'a' + (nibbleL - 10);
                }
                trieEntrys.push_back(DylibIndexTrie::Entry(cdHashStr, DylibIndex(fakeOffset)));
            };
            inputFile->mf->forEachCDHashOfCodeSignature((uint8_t*)inputFile->mf + codeSignFileOffset, codeSignFileSize,
                                                        handler);
        }
    }

    DylibIndexTrie       programTrie(trieEntrys);
    std::vector<uint8_t> trieBytes;
    programTrie.emit(trieBytes);
    this->prebuiltLoaderBuilder.executablesTrieSize = (uint32_t)alignTo((uint64_t)trieBytes.size(), 8);

    if ( this->config.log.printStats ) {
        stats.add("  dyld4 dylib Loader's estimated size: %lld\n", (uint64_t)this->prebuiltLoaderBuilder.cacheDylibsLoaderSize);
        stats.add("  dyld4 executable Loader's estimated size: %lld\n", (uint64_t)this->prebuiltLoaderBuilder.executablesLoaderSize);
        stats.add("  dyld4 executable trie estimated size: %lld\n", (uint64_t)this->prebuiltLoaderBuilder.executablesTrieSize);
    }
}

void SharedCacheBuilder::setupStubOptimizer()
{
    Timer::Scope timedScope(this->config, "setupStubOptimizer time");

    // The stub optimizer doesn't run on non-universal caches, so don't do anything there
    if ( this->options.kind != CacheKind::universal )
        return;

    this->stubOptimizer.addDefaultSymbols();

    // Walk all the dylibs, and add track any exports which are in always overridable dylibs
    for ( const CacheDylib& cacheDylib : this->cacheDylibs ) {
        if ( !dyld4::ProcessConfig::DyldCache::isAlwaysOverridablePath(cacheDylib.installName.data()) )
            continue;

        // Use the exports trie from the input dylib, as the cache dylib may not have an export trie
        // right now
        __block Diagnostics diag;
        cacheDylib.inputMF->withFileLayout(diag, ^(const mach_o::Layout& layout) {
            mach_o::ExportTrie exportTrie(layout);

            exportTrie.forEachExportedSymbol(diag,
                                             ^(const char *symbolName, uint64_t imageOffset, uint64_t flags,
                                               uint64_t other, const char *importName, bool &stop) {
                this->stubOptimizer.neverStubEliminateStrings.push_back(symbolName);
            });
        });
        diag.assertNoError();
    }

    // Add any strings we found to the set
    auto& opt = this->stubOptimizer;
    opt.neverStubEliminate.insert(opt.neverStubEliminateStrings.begin(),
                                  opt.neverStubEliminateStrings.end());
}

void SharedCacheBuilder::computeSubCaches()
{
    Timer::Scope timedScope(this->config, "computeSubCaches time");
    computeLargeSubCache();
}

// ObjC/Swift optimizations produce arrays, hash tables, string sections, etc.
// This adds all of them to the given subCache
void SharedCacheBuilder::addObjCOptimizationsToSubCache(SubCache& subCache)
{
    // Disable objc optimizations for EK
    if ( this->options.platform.isExclaveKit() )
        return;

    // Add objc header info RW
    subCache.addObjCHeaderInfoReadWriteChunk(this->config, this->objcOptimizer);

    // Add canonical objc protocols
    subCache.addObjCCanonicalProtocolsChunk(this->config, this->objcProtocolOptimizer);

    // Add objc categories
    subCache.addObjCCategoriesChunk(this->config, this->objcCategoryOptimizer);

    // Add objc opts header
    subCache.addObjCOptsHeaderChunk(this->config, this->objcOptimizer);

    // Add objc header info RO
    subCache.addObjCHeaderInfoReadOnlyChunk(this->config, this->objcOptimizer);

    // Add objc image info
    subCache.addObjCImageInfoChunk(this->config, this->objcOptimizer);

    // Add selector strings and hash table. These need to be adjacent as the table has offsets in
    // to the string section
    subCache.addObjCSelectorStringsChunk(this->config, this->objcSelectorOptimizer);
    subCache.addObjCSelectorHashTableChunk(this->config, this->objcSelectorOptimizer);

    // Add class name strings and hash table
    subCache.addObjCClassNameStringsChunk(this->config, this->objcClassOptimizer);
    subCache.addObjCClassHashTableChunk(this->config, this->objcClassOptimizer);

    // Add protocol name strings and hash table
    subCache.addObjCProtocolNameStringsChunk(this->config, this->objcProtocolOptimizer);
    subCache.addObjCProtocolHashTableChunk(this->config, this->objcProtocolOptimizer);

    // Add Swift demangled name strings found in ObjC protocol metadata
    subCache.addObjCProtocolSwiftDemangledNamesChunk(this->config, this->objcProtocolOptimizer);

    // Add ObjC IMP Caches
    subCache.addObjCIMPCachesChunk(this->config, this->objcIMPCachesOptimizer);

    // Add Swift opts header
    subCache.addSwiftOptsHeaderChunk(this->config, this->swiftOptimizer);

    // Add Swift hash tables
    subCache.addSwiftTypeHashTableChunk(this->config, this->swiftOptimizer);
    subCache.addSwiftMetadataHashTableChunk(this->config, this->swiftOptimizer);
    subCache.addSwiftForeignHashTableChunk(this->config, this->swiftOptimizer);
    subCache.addSwiftPrespecializedMetadataPointerTableChunks(this->config, this->swiftOptimizer);
}

// The shared cache contains many global optimizations such as dyld4 loaders, trie's, etc.
// This adds all of them to the given subCache.
// Note objc/swift is done in addObjCOptimizationsToSubCache(), not in this method
void SharedCacheBuilder::addGlobalOptimizationsToSubCache(SubCache& subCache)
{
    // Add dylibs trie
    subCache.addCacheTrieChunk(this->dylibTrieOptimizer);

    // Add patch table
    subCache.addPatchTableChunk(this->patchTableOptimizer);

    // Add function-variants table
    subCache.addFunctionVariantsChunk(this->functionVariantsOptimizer);

    // Add cache dylib Loader's
    subCache.addCacheDylibsLoaderChunk(this->prebuiltLoaderBuilder);

    // Add executable Loader's
    subCache.addExecutableLoaderChunk(this->prebuiltLoaderBuilder);

    // Add executable trie
    subCache.addExecutablesTrieChunk(this->prebuiltLoaderBuilder);

    // Add prewarming data
    subCache.addPrewarmingDataChunk(this->config, this->prewarmingOptimizer);
}

// Every subCache needs a code signature, and subCache's with DATA* need slide info.  This adds
// anything we need, based on whatever else is already in the SubCache.
void SharedCacheBuilder::addFinalChunksToSubCache(SubCache& subCache)
{
    subCache.addCacheHeaderChunk(this->options, this->config, this->cacheDylibs);

    // Add a code signature region
    subCache.addCodeSignatureChunk();
}

static std::optional<Header::SectionInfo> getStubsSection(const DylibSegmentChunk* dylibChunk)
{
    if ( dylibChunk == nullptr )
        return std::nullopt;
    if ( dylibChunk->kind != Chunk::Kind::dylibText )
        return std::nullopt;

    const MachOFile* mf = dylibChunk->inputFile->mf;
    __block std::optional<Header::SectionInfo> stubsSection;
    ((const Header*)mf)->forEachSection(^(const Header::SectionInfo &sectInfo, bool &stop) {
        if ( dylibChunk->segmentName != sectInfo.segmentName )
            return;

        unsigned sectionType = (sectInfo.flags & SECTION_TYPE);
        if ( sectionType != S_SYMBOL_STUBS )
            return;

        if ( sectInfo.segmentName != "__TEXT" ) {
            // stubs aren't in __TEXT.  Give up on this one for now
            return;
        }

        if ( mf->isArch("arm64e") ) {
            // For arm64e, we can only optimize __auth_stubs
            if ( sectInfo.sectionName != "__auth_stubs" )
                return;
        } else {
            // For non-arm64e, we can only optimize __stubs
            if ( sectInfo.sectionName != "__stubs" )
                return;
        }

        stubsSection = sectInfo;
    });

    return stubsSection;
}

// Add stubs Chunk's for every stubs section in the given text subCache
static void addStubsChunks(const std::unordered_map<const InputFile*, CacheDylib*>& fileToDylibMap,
                           SubCache& devStubsSubCache, SubCache& customerStubsSubCache,
                           const SubCache& textSubCache)
{

    const Region& textRegion = textSubCache.regions[(uint32_t)Region::Kind::text];
    for ( const Chunk* textRegionChunk : textRegion.chunks ) {
        const DylibSegmentChunk* textChunk = textRegionChunk->isDylibSegmentChunk();
        if ( textChunk == nullptr )
            continue;

        std::optional<Header::SectionInfo> sectInfo = getStubsSection(textChunk);
        if ( !sectInfo )
            continue;

        // Make a stubs chunk for this stubs section
        CacheDylib* cacheDylib = fileToDylibMap.at(textChunk->inputFile);
        StubsChunk* devStubsChunk = &cacheDylib->developmentStubs;
        StubsChunk* customerStubsChunk = &cacheDylib->customerStubs;

        assert(devStubsChunk->segmentName.empty());
        devStubsChunk->segmentName = sectInfo->segmentName;
        devStubsChunk->sectionName = sectInfo->sectionName;
        devStubsChunk->subCacheFileSize = CacheFileSize(sectInfo->size);
        devStubsChunk->cacheVMSize = CacheVMSize(sectInfo->size);
        devStubsSubCache.addStubsChunk(devStubsChunk);

        assert(customerStubsChunk->segmentName.empty());
        customerStubsChunk->segmentName = sectInfo->segmentName;
        customerStubsChunk->sectionName = sectInfo->sectionName;
        customerStubsChunk->subCacheFileSize = CacheFileSize(sectInfo->size);
        customerStubsChunk->cacheVMSize = CacheVMSize(sectInfo->size);
        customerStubsSubCache.addStubsChunk(customerStubsChunk);
    }
}

// Splits the list of subCaches to add stubs as needed.  The list will be updated to include the
// new stubs on return
static void splitSubCachesWithStubs(const BuilderOptions& options,
                                    CacheVMSize stubsLimit,
                                    const std::unordered_map<const InputFile*, CacheDylib*>& fileToDylibMap,
                                    std::list<SubCache>& subCaches)
{
    std::list<SubCache> newSubCaches;
    while ( !subCaches.empty() ) {
        SubCache subCache = std::move(subCaches.front());
        subCaches.pop_front();

        // If this is a main cache, then just move it to the new vector
        if ( subCache.isMainCache() ) {
            newSubCaches.push_back(std::move(subCache));
            continue;
        }

        assert(subCache.isSubCache());

        Region& textRegion = subCache.regions[(uint32_t)Region::Kind::text];

        bool madeNewSubCache = true;
        while ( madeNewSubCache ) {
            madeNewSubCache = false;

            CacheVMSize subCacheTextSize = CacheVMSize(0ULL);
            for ( uint64_t i = 0, e = textRegion.chunks.size(); i != e; ++i ) {
                const Chunk* chunk = textRegion.chunks[i];
                CacheVMSize textSize = chunk->cacheVMSize;

                // If we exceed the current limit, then the current subCache is complete and
                // we need to start a new one
                if ( (subCacheTextSize + textSize) > stubsLimit ) {
                    // Create a new subCache
                    newSubCaches.push_back(SubCache::makeSubCache(options));
                    SubCache& newTextSubCache = newSubCaches.back();

                    // Move all text from [0..i) to the new subCache
                    Region& newTextRegion = newTextSubCache.regions[(uint32_t)Region::Kind::text];

                    auto startIt = textRegion.chunks.begin();
                    auto endIt = startIt + i;
                    newTextRegion.chunks.insert(newTextRegion.chunks.end(), startIt, endIt);
                    textRegion.chunks.erase(startIt, endIt);

                    // Add dev/customer stubs subCache's
                    newSubCaches.push_back(SubCache::makeStubsCache(options, true));
                    auto &devStubsSubCache = newSubCaches.back();

                    newSubCaches.push_back(SubCache::makeStubsCache(options, false));
                    auto &customerStubsSubCache = newSubCaches.back();

                    addStubsChunks(fileToDylibMap, devStubsSubCache, customerStubsSubCache,
                                   newTextSubCache);

                    madeNewSubCache = true;
                    break;
                }

                subCacheTextSize += textSize;
            }
        }

        // The current subCache should have some amount of TEXT remaining, then DATA+LINKEDIT
        // Move the TEXT in to its own file too, so that we can add stubs after it
        {
            // Create a new subCache
            newSubCaches.push_back(SubCache::makeSubCache(options));
            SubCache& newTextSubCache = newSubCaches.back();

            // Move all text to the new subCache
            Region& newTextRegion = newTextSubCache.regions[(uint32_t)Region::Kind::text];
            newTextRegion.chunks = std::move(textRegion.chunks);

            // Add dev/customer stubs subCache's
            newSubCaches.push_back(SubCache::makeStubsCache(options, true));
            auto &devStubsSubCache = newSubCaches.back();

            newSubCaches.push_back(SubCache::makeStubsCache(options, false));
            auto &customerStubsSubCache = newSubCaches.back();

            addStubsChunks(fileToDylibMap, devStubsSubCache, customerStubsSubCache,
                           newTextSubCache);
        }

        // Also split the current file so that DATA/LINKEDIT are in their own files
        {
            // Create a new subCache
            newSubCaches.push_back(SubCache::makeSubCache(options));
            SubCache& newSubCache = newSubCaches.back();

            // Move all data to the new subCache
            for ( Region& oldRegion : subCache.regions ) {
                if ( oldRegion.chunks.empty() )
                    continue;

                // Move all the data regions, leave the rest
                switch ( oldRegion.kind ) {
                    case cache_builder::Region::Kind::text:
                        // Nothing to do here
                        break;
                    case cache_builder::Region::Kind::dataConst:
                    case cache_builder::Region::Kind::tproConst:
                    case cache_builder::Region::Kind::data:
                    case cache_builder::Region::Kind::auth:
                    case cache_builder::Region::Kind::authConst:
                    case cache_builder::Region::Kind::tproAuthConst:{
                        Region& newRegion = newSubCache.regions[(uint32_t)oldRegion.kind];
                        newRegion.chunks = std::move(oldRegion.chunks);
                        break;
                    }
                    case cache_builder::Region::Kind::readOnly:
                    case cache_builder::Region::Kind::linkedit:
                    case cache_builder::Region::Kind::unmapped:
                    case cache_builder::Region::Kind::dynamicConfig:
                    case cache_builder::Region::Kind::codeSignature:
                    case cache_builder::Region::Kind::numKinds:
                        break;
                }
            }
        }

        // Also split the current file so that read-only are in their own files
        {
            // Create a new subCache
            newSubCaches.push_back(SubCache::makeSubCache(options));
            SubCache& newSubCache = newSubCaches.back();

            // Move all data to the new subCache
            for ( Region& oldRegion : subCache.regions ) {
                if ( oldRegion.chunks.empty() )
                    continue;

                // Move all the data regions, leave the rest
                switch ( oldRegion.kind ) {
                    case cache_builder::Region::Kind::text:
                    case cache_builder::Region::Kind::dataConst:
                    case cache_builder::Region::Kind::tproConst:
                    case cache_builder::Region::Kind::data:
                    case cache_builder::Region::Kind::auth:
                    case cache_builder::Region::Kind::authConst:
                    case cache_builder::Region::Kind::tproAuthConst:
                        // Nothing to do here
                        break;
                    case cache_builder::Region::Kind::readOnly:{
                        Region& newRegion = newSubCache.regions[(uint32_t)oldRegion.kind];
                        newRegion.chunks = std::move(oldRegion.chunks);
                        break;
                    }
                    case cache_builder::Region::Kind::linkedit:
                    case cache_builder::Region::Kind::unmapped:
                    case cache_builder::Region::Kind::dynamicConfig:
                    case cache_builder::Region::Kind::codeSignature:
                    case cache_builder::Region::Kind::numKinds:
                        break;
                }
            }
        }

        // Done splitting the current subCache, so move it from the source list to the new list
        newSubCaches.push_back(std::move(subCache));
    }

    subCaches = std::move(newSubCaches);
}

void SharedCacheBuilder::makeLargeLayoutSubCaches(SubCache* firstSubCache,
                                                  std::list<SubCache>& otherCaches)
{
    SubCache* currentSubCache = firstSubCache;

    std::string_view libObjcInstallName = "/usr/lib/libobjc.A.dylib";
    if ( this->options.platform.isExclaveKit() )
        libObjcInstallName = "/System/ExclaveKit/usr/lib/libobjc.A.dylib";

    // If we have an objc dylib, then gets its optimizations now to work out their size first
    // The subCache with libobjc gets the header info sections, which for now we assume is the first subcache
    // Add all the objc tables.  This must be done before we add libobjc's __TEXT
    for ( CacheDylib& cacheDylib : this->cacheDylibs ) {
        if ( cacheDylib.installName == libObjcInstallName ) {
            this->addObjCOptimizationsToSubCache(*currentSubCache);
            break;
        }
    }

    // Walk all the dylibs, and create a new subCache every time we are about to cross
    // the subCache size limit
    if ( this->config.layout.discontiguous.has_value() ) {
        const CacheVMSize subCacheTextLimit = this->config.layout.discontiguous.value().subCacheTextLimit;
        CacheVMSize subCacheTextSize(0ULL);
        for ( CacheDylib& cacheDylib : this->cacheDylibs ) {
            // Peek ahead to find the __TEXT size
            CacheVMSize textSize(0ULL);
            for ( DylibSegmentChunk& segmentInfo : cacheDylib.segments ) {
                if ( segmentInfo.kind == DylibSegmentChunk::Kind::dylibText )
                    textSize += segmentInfo.cacheVMSize;
            }

            // If we exceed the current limit, then the current subCache is complete and we need
            // to start a new one
            if ( (subCacheTextSize + textSize) > subCacheTextLimit ) {
                // Create a new subCache
                otherCaches.push_back(SubCache::makeSubCache(this->options));
                currentSubCache = &otherCaches.back();

                // Reset the limit for the next subCache
                subCacheTextSize = CacheVMSize(0ULL);
            }

            subCacheTextSize += textSize;

            currentSubCache->addDylib(this->config, cacheDylib);
            currentSubCache->addLinkeditFromDylib(cacheDylib);
        }
    } else {
        const CacheVMSize subCacheTextDataLimit = this->config.layout.contiguous.value().subCacheTextDataLimit;
        const CacheVMSize regionPadding = this->config.layout.contiguous.value().subCachePadding;
        CacheVMSize subCacheTextDataSize(regionPadding);

        // If we added any objc optimizations, then take their size in to account now
        for ( const Region& region : currentSubCache->regions ) {
            if ( region.kind == Region::Kind::linkedit )
                continue;
            if ( region.chunks.empty() )
                continue;
            for ( const Chunk* chunk : region.chunks ) {
                // Assume the worst in terms of padding, ie, that every segment is preceded by the max
                // possible number of padding bytes
                subCacheTextDataSize += CacheVMSize(chunk->alignment()) + chunk->cacheVMSize;
            }
        }

        for ( CacheDylib& cacheDylib : this->cacheDylibs ) {
            // Peek ahead to find the __TEXT size
            CacheVMSize textDataSize(0ULL);
            for ( DylibSegmentChunk& segmentInfo : cacheDylib.segments ) {
                if ( segmentInfo.kind == DylibSegmentChunk::Kind::dylibLinkedit )
                    continue;

                // Assume the worst in terms of padding, ie, that every segment is preceded by the max
                // possible number of padding bytes
                textDataSize += CacheVMSize(segmentInfo.alignment()) + segmentInfo.cacheVMSize;

                // The One Cache stubs will also be included in this limit so account for them too
                // See addStubsChunks()
                if ( std::optional<Header::SectionInfo> sectInfo = getStubsSection(&segmentInfo) )
                    textDataSize += CacheVMSize(sectInfo->size);
            }

            // If we exceed the current limit, then the current subCache is complete and we need
            // to start a new one
            if ( (subCacheTextDataSize + textDataSize) > subCacheTextDataLimit ) {
                // Create a new subCache
                otherCaches.push_back(SubCache::makeSubCache(this->options));
                currentSubCache = &otherCaches.back();

                // Reset the limit for the next subCache
                subCacheTextDataSize = CacheVMSize(regionPadding);
            }

            subCacheTextDataSize += textDataSize;

            // We'll add LINKEDIT at the end, not here
            currentSubCache->addDylib(this->config, cacheDylib);
            currentSubCache->addLinkeditFromDylib(cacheDylib);
        }
    }

    // Add all the remaining content in to the final (current) subCache

    // Add all the global optimizations
    this->addGlobalOptimizationsToSubCache(*currentSubCache);
}

void SharedCacheBuilder::setSubCacheNames()
{
    SubCache* mainDevelopmentCache = nullptr;
    SubCache* mainCustomerCache = nullptr;
    for ( SubCache& subCache : this->subCaches ) {
        if ( subCache.isMainDevelopmentCache() ) {
            assert(mainDevelopmentCache == nullptr);
            mainDevelopmentCache = &subCache;
            continue;
        }
        if ( subCache.isMainCustomerCache() ) {
            assert(mainCustomerCache == nullptr);
            mainCustomerCache = &subCache;
            continue;
        }
    }

    // Set the names of any subCaches
    if ( mainDevelopmentCache != nullptr ) {
        size_t subCacheIndex = 1;
        for ( SubCache* subCache : mainDevelopmentCache->subCaches ) {
            subCache->setSuffix(this->options.platform, this->options.forceDevelopmentSubCacheSuffix,
                                subCacheIndex);
            ++subCacheIndex;
        }
    }

    if ( mainCustomerCache != nullptr ) {
        size_t subCacheIndex = 1;
        for ( SubCache* subCache : mainCustomerCache->subCaches ) {
            subCache->setSuffix(this->options.platform, this->options.forceDevelopmentSubCacheSuffix,
                                subCacheIndex);
            ++subCacheIndex;
        }
    }
}

void SharedCacheBuilder::computeLargeSubCache()
{
    // Keeps track of any subCaches we add after the main cache
    std::list<SubCache> allSubCaches;

    // Split in to multple files.  Where each file gets its own TEXT/DATA*/LINKEDIT
    switch ( this->options.kind ) {
        case CacheKind::development: {
            // The first file in a development configuration is the main cache, and also some
            // amount of text and maybe data
            allSubCaches.push_back(SubCache::makeMainCache(this->options, true));
            makeLargeLayoutSubCaches(&allSubCaches.back(), allSubCaches);
            break;
        }
        case CacheKind::universal: {
            // Add main caches
            allSubCaches.push_back(SubCache::makeMainCache(this->options, true));
            allSubCaches.push_back(SubCache::makeMainCache(this->options, false));

            allSubCaches.push_back(SubCache::makeSubCache(this->options));
            makeLargeLayoutSubCaches(&allSubCaches.back(), allSubCaches);

            // Loop over all the subcaches, and split them every 110MB
            CacheVMSize stubsLimit = this->config.layout.contiguous->subCacheStubsLimit;

            // Make a map of input file -> cache dylib, as the text chunks we walk
            // only know about the input file
            std::unordered_map<const InputFile*, CacheDylib*> fileToDylibMap;
            for ( CacheDylib& cacheDylib : cacheDylibs )
                fileToDylibMap[cacheDylib.inputFile] = &cacheDylib;

            splitSubCachesWithStubs(this->options, stubsLimit, fileToDylibMap, allSubCaches);
            break;
        }
    }

    // Move all the subCaches in to the final buffer
    // We're going to assume things about the layout of the caches in the buffer, so we need
    // to start with an empty buffer to avoid breaking those assumptions
    assert(this->subCaches.empty());

    // Work out how many caches we need.  The main caches are going to take pointers to other
    // caches, so we have to get this right, and never reallocate the vector later
    uint64_t totalSubCaches = allSubCaches.size();
    if ( this->options.localSymbolsMode == LocalSymbolsMode::unmap )
        totalSubCaches += 1; // Add 1 for .symbols
    this->subCaches.reserve(totalSubCaches);

    // Move all the caches in to the vector, pointing main caches at subCaches
    {
        for ( SubCache& subCache : allSubCaches ) {
            this->subCaches.push_back(std::move(subCache));
        }
        allSubCaches.clear();

        SubCache* mainDevelopmentCache = nullptr;
        SubCache* mainCustomerCache = nullptr;
        for ( SubCache& subCache : this->subCaches ) {
            if ( subCache.isMainDevelopmentCache() ) {
                assert(mainDevelopmentCache == nullptr);
                mainDevelopmentCache = &subCache;
                continue;
            }
            if ( subCache.isMainCustomerCache() ) {
                assert(mainCustomerCache == nullptr);
                mainCustomerCache = &subCache;
                continue;
            }

            if ( subCache.isSubCache() ) {
                // Sub caches should be added to any "main" caches
                if ( mainDevelopmentCache != nullptr ) {
                    mainDevelopmentCache->subCaches.push_back(&subCache);
                }
                if ( mainCustomerCache != nullptr ) {
                    mainCustomerCache->subCaches.push_back(&subCache);
                }
                continue;
            }

            // Development stubs only get added to the main dev cache
            if ( subCache.isStubsDevelopmentCache() ) {
                assert(mainDevelopmentCache != nullptr);
                mainDevelopmentCache->subCaches.push_back(&subCache);
                continue;
            }

            // Customer stubs only get added to the main dev cache
            if ( subCache.isStubsCustomerCache() ) {
                assert(mainCustomerCache != nullptr);
                mainCustomerCache->subCaches.push_back(&subCache);
                continue;
            }

            // Unknown cache kind
            assert(0);
        }
    }

    // Reserve address space in the last sub cache for dynamic config data
    subCaches.back().addDynamicConfigChunk();

    this->setSubCacheNames();

    // Finalize all the subCaches, including any new ones we added
    for ( SubCache& subCache : this->subCaches )
        this->addFinalChunksToSubCache(subCache);
}

Error SharedCacheBuilder::copyLocalSymbols(SubCache& subCache,
                                           const std::span<LinkeditDataChunk*> symbolStringChunks,
                                           const FileToDylibMap& fileToDylibMap,
                                           const FileToSymbolInfoMap& fileToSymbolInfoMap,
                                           const uint32_t redactedStringOffset,
                                           uint32_t& stringBufferSize,
                                           uint32_t& sourceStringSize,
                                           uint32_t& sourceStringCount)
{
    // Locals last, as they are special and possibly stripped/unmapped
    if ( options.localSymbolsMode == cache_builder::LocalSymbolsMode::strip )
        return Error();

    // Map from strings to their offsets in to the new string buffer
    auto& stringMap = subCache.symbolStringsOptimizer.stringMap;

    for ( LinkeditDataChunk* chunk : symbolStringChunks ) {
        const MachOFile* mf = chunk->inputFile->mf;
        CacheDylib* dylib = fileToDylibMap.at(chunk->inputFile);

        UnmappedSymbolsOptimizer::LocalSymbolInfo* symbolInfo = nullptr;
        if ( options.localSymbolsMode == cache_builder::LocalSymbolsMode::unmap ) {
            symbolInfo = fileToSymbolInfoMap.at(chunk->inputFile);

            if ( config.layout.is64 )
                symbolInfo->nlistStartIndex = (uint32_t)this->unmappedSymbolsOptimizer.symbolNlistChunk.nlist64.size();
            else
                symbolInfo->nlistStartIndex = (uint32_t)this->unmappedSymbolsOptimizer.symbolNlistChunk.nlist32.size();
        }

        __block Diagnostics diag;
        mf->withFileLayout(diag, ^(const mach_o::Layout &layout) {
            mach_o::SymbolTable symbolTable(layout);

            dylib->optimizedSymbols.localsStartIndex = 0;
            symbolTable.forEachLocalSymbol(diag, ^(const char *symbolName, uint64_t n_value, uint8_t n_type, uint8_t n_sect, uint16_t n_desc, bool& stop) {
                // Note we don't need to check for stabs, exports, etc.  forEachLocalSymbol() did that for us
                std::string_view symbolString(symbolName);
                sourceStringSize += symbolString.size() + 1;
                ++sourceStringCount;

                uint32_t symbolStringOffset = ~0U;
                if ( options.localSymbolsMode == cache_builder::LocalSymbolsMode::unmap ) {
                    // copy all local symbol to unmmapped locals area
                    auto itAndInserted = this->unmappedSymbolsOptimizer.stringMap.insert({ symbolString, this->unmappedSymbolsOptimizer.stringBufferSize });
                    // If we inserted the string, then account for the space
                    if ( itAndInserted.second )
                        this->unmappedSymbolsOptimizer.stringBufferSize += symbolString.size() + 1;

                    // Add this to the list for the unmapped locals nlist
                    if ( config.layout.is64 ) {
                        struct nlist_64 newSymbol;
                        newSymbol.n_un.n_strx   = itAndInserted.first->second;
                        newSymbol.n_type        = n_type;
                        newSymbol.n_sect        = n_sect;
                        newSymbol.n_desc        = n_desc;
                        newSymbol.n_value       = n_value;
                        this->unmappedSymbolsOptimizer.symbolNlistChunk.nlist64.push_back(newSymbol);
                    } else {
                        struct nlist newSymbol;
                        newSymbol.n_un.n_strx   = itAndInserted.first->second;
                        newSymbol.n_type        = n_type;
                        newSymbol.n_sect        = n_sect;
                        newSymbol.n_desc        = n_desc;
                        newSymbol.n_value       = (uint32_t)n_value;
                        this->unmappedSymbolsOptimizer.symbolNlistChunk.nlist32.push_back(newSymbol);
                    }
                    ++symbolInfo->nlistCount;

                    // if removing local symbols, change __text symbols to "<redacted>" so backtraces don't have bogus names
                    if ( n_sect == 1 ) {
                        symbolStringOffset = redactedStringOffset;
                    } else {
                        // Symbols other than __text are dropped
                        return;
                    }
                } else {
                    // Keep this string so make space for it.
                    auto itAndInserted = stringMap.insert({ symbolString, stringBufferSize });
                    // If we inserted the string, then account for the space
                    if ( itAndInserted.second )
                        stringBufferSize += symbolString.size() + 1;

                    symbolStringOffset = itAndInserted.first->second;
                }

                // Add this to the list for the new nlist
                if ( config.layout.is64 ) {
                    struct nlist_64 newSymbol;
                    newSymbol.n_un.n_strx   = symbolStringOffset;
                    newSymbol.n_type        = n_type;
                    newSymbol.n_sect        = n_sect;
                    newSymbol.n_desc        = n_desc;
                    newSymbol.n_value       = n_value;
                    dylib->optimizedSymbols.nlist64.push_back(newSymbol);
                } else {
                    struct nlist newSymbol;
                    newSymbol.n_un.n_strx   = symbolStringOffset;
                    newSymbol.n_type        = n_type;
                    newSymbol.n_sect        = n_sect;
                    newSymbol.n_desc        = n_desc;
                    newSymbol.n_value       = (uint32_t)n_value;
                    dylib->optimizedSymbols.nlist32.push_back(newSymbol);
                }
                dylib->optimizedSymbols.localsCount++;
            });
        });

        if ( diag.hasError() )
            return Error("Couldn't get dylib layout because: %s", diag.errorMessageCStr());
    }

    return Error();
}

Error SharedCacheBuilder::copyExportedSymbols(SubCache& subCache,
                                              const std::span<LinkeditDataChunk*> symbolStringChunks,
                                              const FileToDylibMap& fileToDylibMap,
                                              const FileToSymbolInfoMap& fileToSymbolInfoMap,
                                              std::vector<OldToNewIndicesMap>& oldToNewIndicesMaps,
                                              const uint32_t redactedStringOffset,
                                              uint32_t& stringBufferSize,
                                              uint32_t& sourceStringSize,
                                              uint32_t& sourceStringCount)
{
    // Map from strings to their offsets in to the new string buffer
    auto& stringMap = subCache.symbolStringsOptimizer.stringMap;

    for ( LinkeditDataChunk* chunk : symbolStringChunks ) {
        const MachOFile* mf = chunk->inputFile->mf;
        CacheDylib* dylib = fileToDylibMap.at(chunk->inputFile);

        OldToNewIndicesMap& oldToNewIndices = oldToNewIndicesMaps[dylib->cacheIndex];

        __block Diagnostics diag;
        mf->withFileLayout(diag, ^(const mach_o::Layout &layout) {
            mach_o::SymbolTable symbolTable(layout);

            __block uint32_t oldSymbolIndex = layout.linkedit.globalSymbolTable.entryIndex;

            dylib->optimizedSymbols.globalsStartIndex = dylib->optimizedSymbols.localsCount;
            symbolTable.forEachGlobalSymbol(diag, ^(const char *symbolName, uint64_t n_value, uint8_t n_type, uint8_t n_sect, uint16_t n_desc, bool &stop) {
                // Note we don't need to check for stabs, exports, etc.  forEachGlobalSymbol() did that for us
                std::string_view symbolString(symbolName);
                sourceStringSize += symbolString.size() + 1;
                ++sourceStringCount;

                // Skip symbols we don't need at runtime
                if ( strncmp(symbolName, ".objc_", 6) == 0 ) {
                    ++oldSymbolIndex;
                    return;
                }
                if ( strncmp(symbolName, "$ld$", 4) == 0 ) {
                    ++oldSymbolIndex;
                    return;
                }

                auto itAndInserted = stringMap.insert({ symbolString, stringBufferSize });
                // If we inserted the string, then account for the space
                if ( itAndInserted.second )
                    stringBufferSize += symbolString.size() + 1;

                // Add this to the list for the new nlist
                if ( config.layout.is64 ) {
                    struct nlist_64 newSymbol;
                    newSymbol.n_un.n_strx   = itAndInserted.first->second;
                    newSymbol.n_type        = n_type;
                    newSymbol.n_sect        = n_sect;
                    newSymbol.n_desc        = n_desc;
                    newSymbol.n_value       = n_value;
                    dylib->optimizedSymbols.nlist64.push_back(newSymbol);
                } else {
                    struct nlist newSymbol;
                    newSymbol.n_un.n_strx   = itAndInserted.first->second;
                    newSymbol.n_type        = n_type;
                    newSymbol.n_sect        = n_sect;
                    newSymbol.n_desc        = n_desc;
                    newSymbol.n_value       = (uint32_t)n_value;
                    dylib->optimizedSymbols.nlist32.push_back(newSymbol);
                }

                uint32_t newSymbolIndex = dylib->optimizedSymbols.globalsStartIndex + dylib->optimizedSymbols.globalsCount;
                oldToNewIndices[oldSymbolIndex] = newSymbolIndex;
                ++oldSymbolIndex;

                dylib->optimizedSymbols.globalsCount++;
            });
        });

        if ( diag.hasError() )
            return Error("Couldn't get dylib layout because: %s", diag.errorMessageCStr());
    }

    return Error();
}

Error SharedCacheBuilder::copyImportedSymbols(SubCache& subCache,
                                              const std::span<LinkeditDataChunk*> symbolStringChunks,
                                              const FileToDylibMap& fileToDylibMap,
                                              const FileToSymbolInfoMap& fileToSymbolInfoMap,
                                              std::vector<OldToNewIndicesMap>& oldToNewIndicesMaps,
                                              const uint32_t redactedStringOffset,
                                              uint32_t& stringBufferSize,
                                              uint32_t& sourceStringSize,
                                              uint32_t& sourceStringCount)
{
    // Map from strings to their offsets in to the new string buffer
    auto& stringMap = subCache.symbolStringsOptimizer.stringMap;

    for ( LinkeditDataChunk* chunk : symbolStringChunks ) {
        const MachOFile* mf = chunk->inputFile->mf;
        CacheDylib* dylib = fileToDylibMap.at(chunk->inputFile);

        OldToNewIndicesMap& oldToNewIndices = oldToNewIndicesMaps[dylib->cacheIndex];

        __block Diagnostics diag;
        mf->withFileLayout(diag, ^(const mach_o::Layout &layout) {
            mach_o::SymbolTable symbolTable(layout);

            __block uint32_t oldSymbolIndex = layout.linkedit.undefSymbolTable.entryIndex;

            dylib->optimizedSymbols.undefsStartIndex = dylib->optimizedSymbols.localsCount + dylib->optimizedSymbols.globalsCount;
            symbolTable.forEachImportedSymbol(diag, ^(const char* symbolName, uint64_t n_value, uint8_t n_type, uint8_t n_sect, uint16_t n_desc, bool& stop) {
                std::string_view symbolString(symbolName);
                sourceStringSize += symbolString.size() + 1;
                ++sourceStringCount;

                // rdar://129398821 (dyld cache builder add support for binds relative to dylib segments)
                // skip synthetic dyld symbols
                if ( symbolString.find("$dyld$") != std::string_view::npos ) {
                    ++oldSymbolIndex;
                    return;
                }

                auto itAndInserted = stringMap.insert({ symbolString, stringBufferSize });
                // If we inserted the string, then account for the space
                if ( itAndInserted.second )
                    stringBufferSize += symbolString.size() + 1;

                // Add this to the list for the new nlist
                if ( config.layout.is64 ) {
                    struct nlist_64 newSymbol;
                    newSymbol.n_un.n_strx   = itAndInserted.first->second;
                    newSymbol.n_type        = n_type;
                    newSymbol.n_sect        = n_sect;
                    newSymbol.n_desc        = n_desc;
                    newSymbol.n_value       = n_value;
                    dylib->optimizedSymbols.nlist64.push_back(newSymbol);
                } else {
                    struct nlist newSymbol;
                    newSymbol.n_un.n_strx   = itAndInserted.first->second;
                    newSymbol.n_type        = n_type;
                    newSymbol.n_sect        = n_sect;
                    newSymbol.n_desc        = n_desc;
                    newSymbol.n_value       = (uint32_t)n_value;
                    dylib->optimizedSymbols.nlist32.push_back(newSymbol);
                }

                uint32_t newSymbolIndex = dylib->optimizedSymbols.undefsStartIndex + dylib->optimizedSymbols.undefsCount;
                oldToNewIndices[oldSymbolIndex] = newSymbolIndex;
                ++oldSymbolIndex;

                dylib->optimizedSymbols.undefsCount++;
            });
        });

        if ( diag.hasError() )
            return Error("Couldn't get dylib layout because: %s", diag.errorMessageCStr());
    }

    return Error();
}

// This runs after we've assigned Chunk's to SubCache's, but before we've actually
// allocated the space for the SubCache's.
// This pass takes all the LINKEDIT symbol strings and deduplicates them for the given
// SubCache LINKEDIT region
Error SharedCacheBuilder::calculateSubCacheSymbolStrings()
{
    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "calculateSubCacheSymbolStrings time");

    // LinkeditChunk's don't have a pointer to their cache dylib.  Make a map for them
    std::unordered_map<const InputFile*, CacheDylib*> fileToDylibMap;
    fileToDylibMap.reserve(this->cacheDylibs.size());
    for ( CacheDylib& dylib : this->cacheDylibs )
        fileToDylibMap[dylib.inputFile] = &dylib;

    // Create an optimizer for the .symbols file, if we need it
    std::unordered_map<const InputFile*, UnmappedSymbolsOptimizer::LocalSymbolInfo*> fileToSymbolInfoMap;
    if ( this->options.localSymbolsMode == cache_builder::LocalSymbolsMode::unmap ) {
        this->unmappedSymbolsOptimizer.symbolInfos.resize(this->cacheDylibs.size());

        fileToSymbolInfoMap.reserve(this->cacheDylibs.size());
        for ( uint32_t i = 0; i != this->cacheDylibs.size(); ++i )
            fileToSymbolInfoMap[this->cacheDylibs[i].inputFile] = &this->unmappedSymbolsOptimizer.symbolInfos[i];

        // tradition for start of pool to be empty string
        this->unmappedSymbolsOptimizer.stringMap["\0"] = 0;
        ++this->unmappedSymbolsOptimizer.stringBufferSize;
    }

    for ( SubCache& subCache : this->subCaches ) {

        // Find the LINKEDIT in each SubCache, if it has any
        Region* linkeditRegion = nullptr;
        for ( Region& region : subCache.regions ) {
            if ( region.kind == Region::Kind::linkedit ) {
                linkeditRegion = &region;
                break;
            }
        }

        if ( linkeditRegion == nullptr )
            continue;

        // Find the symbol strings Chunk's in the LINKEDIT Region
        std::vector<LinkeditDataChunk*> symbolStringChunks;
        for ( Chunk* chunk : linkeditRegion->chunks ) {
            const LinkeditDataChunk* linkeditChunk = chunk->isLinkeditDataChunk();
            if ( linkeditChunk == nullptr )
                continue;
            if ( linkeditChunk->kind == cache_builder::Chunk::Kind::linkeditSymbolStrings )
                symbolStringChunks.push_back((LinkeditDataChunk*)linkeditChunk);
        }

        if ( symbolStringChunks.empty() )
            continue;

        // Got some symbol strings to deduplicate.  Walk the nlist for this dylib to work
        // out which symbols we have
        uint32_t stringBufferSize = 0;
        uint32_t sourceStringSize = 0;
        uint32_t sourceStringCount = 0;

        // Map from strings to their offsets in to the new string buffer
        auto& stringMap = subCache.symbolStringsOptimizer.stringMap;

        // Map from old -> new indices in the string table. This is used to update the indirect symbol table
        // We make 1 map per cache dylib
        std::vector<OldToNewIndicesMap> oldToNewIndicesMaps;
        oldToNewIndicesMaps.resize(this->cacheDylibs.size());

        // tradition for start of pool to be empty string
        stringMap["\0"] = 0;
        ++stringBufferSize;

        // If we are unmapping linkedit, then we need the redacted symbol
        uint32_t redactedStringOffset = ~0U;
        if ( this->options.localSymbolsMode == cache_builder::LocalSymbolsMode::unmap ) {
            redactedStringOffset = stringBufferSize;
            stringMap["<redacted>"] = stringBufferSize;
            stringBufferSize += strlen("<redacted>") + 1;
        }

        // The dsc_extractor cares about the order here.  So always do locals, then exports, then imports
        Error localsError = copyLocalSymbols(subCache, symbolStringChunks, fileToDylibMap,
                                             fileToSymbolInfoMap, redactedStringOffset,
                                             stringBufferSize, sourceStringSize, sourceStringCount);
        if ( localsError.hasError() )
            return localsError;

        Error exportsError = copyExportedSymbols(subCache, symbolStringChunks, fileToDylibMap,
                                                 fileToSymbolInfoMap, oldToNewIndicesMaps, redactedStringOffset,
                                                 stringBufferSize, sourceStringSize, sourceStringCount);
        if ( exportsError.hasError() )
            return localsError;

        Error importsError = copyImportedSymbols(subCache, symbolStringChunks, fileToDylibMap,
                                                 fileToSymbolInfoMap, oldToNewIndicesMaps, redactedStringOffset,
                                                 stringBufferSize, sourceStringSize, sourceStringCount);
        if ( importsError.hasError() )
            return localsError;

        // Delete the old unoptimized nlists
        auto isNList = [](const Chunk* chunk) {
            const LinkeditDataChunk* linkeditChunk = chunk->isLinkeditDataChunk();
            return (linkeditChunk != nullptr) && linkeditChunk->isNList();
        };
        linkeditRegion->chunks.erase(std::remove_if(linkeditRegion->chunks.begin(), linkeditRegion->chunks.end(), isNList),
                                     linkeditRegion->chunks.end());

        // Delete the old unoptimized symbol strings
        auto isSymbolStrings = [](const Chunk* chunk) {
            const LinkeditDataChunk* linkeditChunk = chunk->isLinkeditDataChunk();
            return (linkeditChunk != nullptr) && linkeditChunk->isNSymbolStrings();
        };
        linkeditRegion->chunks.erase(std::remove_if(linkeditRegion->chunks.begin(),
                                                    linkeditRegion->chunks.end(),
                                                    isSymbolStrings),
                                     linkeditRegion->chunks.end());

        // Add the new chunks to the subCache
        subCache.optimizedSymbolStrings = std::make_unique<SymbolStringsChunk>();
        subCache.optimizedSymbolStrings->kind               = cache_builder::Chunk::Kind::optimizedSymbolStrings;
        subCache.optimizedSymbolStrings->cacheVMSize        = CacheVMSize((uint64_t)stringBufferSize);
        subCache.optimizedSymbolStrings->subCacheFileSize   = CacheFileSize((uint64_t)stringBufferSize);
        linkeditRegion->chunks.push_back(subCache.optimizedSymbolStrings.get());

        // FIXME: Do we need this. No-one seems to read it from here, or could get it from the subCache instead
        subCache.symbolStringsOptimizer.symbolStringsChunk = subCache.optimizedSymbolStrings.get();

        // The dylibs need to know what symbol strings to reference in their LINKEDIT
        for ( const LinkeditDataChunk* chunk : symbolStringChunks ) {
            CacheDylib* dylib = fileToDylibMap.at(chunk->inputFile);
            dylib->subCacheSymbolStrings = subCache.optimizedSymbolStrings.get();
        }

        // Add the nlists from the dylibs to the subCache
        for ( const LinkeditDataChunk* chunk : symbolStringChunks ) {
            CacheDylib* dylib = fileToDylibMap.at(chunk->inputFile);
            NListChunk* nlistChunk = &dylib->optimizedSymbols;

            uint64_t nlistSize = 0;
            if ( config.layout.is64 )
                nlistSize = sizeof(struct nlist_64) * nlistChunk->nlist64.size();
            else
                nlistSize = sizeof(struct nlist) * nlistChunk->nlist32.size();

            nlistChunk->kind                = cache_builder::Chunk::Kind::optimizedSymbolNList;
            nlistChunk->cacheVMSize         = CacheVMSize(nlistSize);
            nlistChunk->subCacheFileSize    = CacheFileSize(nlistSize);

            linkeditRegion->chunks.push_back(nlistChunk);
        }

        if ( this->config.log.printStats ) {
            stats.add("  linkedit: deduplicated %d symbols strings to %d.  %dMB -> %dMB\n",
                      sourceStringCount, (uint32_t)stringMap.size(), sourceStringSize >> 20, stringBufferSize >> 20);
        }

        // Update the indirect symbol table for any dylib which had moved symbols
        for ( uint32_t i = 0; i != this->cacheDylibs.size(); ++i ) {
            CacheDylib& cacheDylib = this->cacheDylibs[i];
            const OldToNewIndicesMap& oldToNewIndicesMap = oldToNewIndicesMaps[i];
            if ( oldToNewIndicesMap.empty() )
                continue;

            // Walk the table on the dylib, and update any entries
            __block Diagnostics diag;
            cacheDylib.inputMF->withFileLayout(diag, ^(const mach_o::Layout& layout) {
                mach_o::SymbolTable symbolTable(layout);

                cacheDylib.indirectSymbolTable.reserve(layout.linkedit.indirectSymbolTable.entryCount);

                symbolTable.forEachIndirectSymbol(diag, ^(const char* symbolName, uint32_t symNum) {
                    if ( (symNum == INDIRECT_SYMBOL_ABS)
                        || (symNum == INDIRECT_SYMBOL_LOCAL)
                        || (symNum == (INDIRECT_SYMBOL_LOCAL | INDIRECT_SYMBOL_ABS) ) ) {
                        cacheDylib.indirectSymbolTable.push_back(symNum);
                    } else {
                        uint32_t oldSymbolIndex = symNum;

                        // FIXME: oldToNewIndicesMap might not actually contain some symbols
                        // For example, forEachGlobalSymbol skips N_INDR but we need those here
                        // uint32_t newSymbolIndex = oldToNewIndicesMap.at(oldSymbolIndex);
                        auto it = oldToNewIndicesMap.find(oldSymbolIndex);
                        uint32_t newSymbolIndex = 0;
                        if ( it != oldToNewIndicesMap.end() )
                            newSymbolIndex = it->second;
                        cacheDylib.indirectSymbolTable.push_back(newSymbolIndex);
                    }
                });
            });
            diag.assertNoError();
        }
    }

    // Remove the linkedit chunks from the dylibs too.  They now use their own optimizedSymbols field
    for ( CacheDylib& dylib : this->cacheDylibs ) {
        auto isNList = [](const LinkeditDataChunk& chunk) {
            return chunk.kind == cache_builder::Chunk::Kind::linkeditSymbolNList;
        };
        dylib.linkeditChunks.remove_if(isNList);

        auto isSymbolStrings = [](const LinkeditDataChunk& chunk) {
            return chunk.kind == cache_builder::Chunk::Kind::linkeditSymbolStrings;
        };
        dylib.linkeditChunks.remove_if(isSymbolStrings);
    }

    // Create the .symbols file, if we have one
    if ( this->options.localSymbolsMode == cache_builder::LocalSymbolsMode::unmap ) {
        // Make sure we won't cause an allocation
        assert(this->subCaches.size() < this->subCaches.capacity());
        this->subCaches.push_back(SubCache::makeSymbolsCache());
        SubCache& localSymbolsSubCache = this->subCaches.back();
        localSymbolsSubCache.addUnmappedSymbols(this->config, this->unmappedSymbolsOptimizer);

        // Finalize the symbols cache
        addFinalChunksToSubCache(localSymbolsSubCache);
    }

    return Error();
}

// returns empty string if symbol is in specified boundDylibName,
// otherwise it return where symbol actually is defined
static CString getActualSymbolImplDylib(CString symbolName, CString boundDylibName,
                                        const std::unordered_map<std::string_view, CacheDylib*>& installNameToDylibMap,
                                        bool& symbolImplIsFunctionVariant, uint16_t& functionVariantIndex)
{
    // find if bind target is really in another dylib or is a function variant
    __block CString betterDylib;
    const auto& posi = installNameToDylibMap.find(boundDylibName);
    if ( posi != installNameToDylibMap.end() ) {
        CacheDylib* targetDylib = posi->second;
        Symbol      symbol;
        if ( targetDylib->inputImage->hasExportsTrie() && targetDylib->inputImage->exportsTrie().hasExportedSymbol(symbolName.c_str(), symbol) ) {
            betterDylib = (const char*)(targetDylib->installName.data()); // FIXME
            uint32_t fvi;
            if (symbol.isFunctionVariant(fvi) ) {
                symbolImplIsFunctionVariant = true;
                functionVariantIndex        = fvi;
            }
        }
        else {
            // check if symbol is from re-exported dylib
            const Header* targetHdr = (Header*)targetDylib->inputMF;
            targetHdr->forEachLinkedDylib(^(const char* loadPath, LinkedDylibAttributes kind, Version32 compatVersion, Version32 curVersion, bool synthesizedLink, bool &stop) {
                if ( kind.reExport ) {
                    betterDylib = getActualSymbolImplDylib(symbolName, loadPath, installNameToDylibMap, symbolImplIsFunctionVariant, functionVariantIndex);
                    if ( !betterDylib.empty() ) {
                        stop = true;
                    }
                }
            });
        }
    }
    return betterDylib;
}


static void parseGOTs(const CacheDylib* dylib, const DylibSegmentChunk* chunk,
                      std::string_view segmentName, std::string_view sectionName,
                      const std::unordered_map<std::string_view, CacheDylib*>& installNameToDylibMap,
                      OptimizedGOTSection& dylibOptimizedSection)
{
    __block Diagnostics diag;

    const bool log = false;

    // Skip ineligible dylibs
    if ( !dylib->inputMF->hasChainedFixups() )
        return;

    // Some dylibs have auth gots in segments other than __AUTH_CONST. Skip them for now
    if ( chunk->segmentName != segmentName )
        return;

    __block bool supportsGOTUniquing = false;
    dylib->inputMF->withFileLayout(diag, ^(const mach_o::Layout& layout) {
        mach_o::SplitSeg splitSeg(layout);

        if ( splitSeg.isV2() )
            supportsGOTUniquing = true;
    });

    if ( !supportsGOTUniquing )
        return;

    if ( dylib->inputHdr->isArch("x86_64") || dylib->inputHdr->isArch("x86_64h") ) {
        __block bool oldLinker = false;
        dylib->inputHdr->forEachBuildTool(^(Platform platform, uint32_t tool, uint32_t version) {
            uint32_t majorVersion = version >> 16;
            
            if ( tool == TOOL_LD ) {
                if ( majorVersion < 803 )
                    oldLinker = true;
            }
        });

        if ( oldLinker )
            return;
    }

    // rdar://89319146
    if ( dylib->inputHdr->isArch("x86_64") || dylib->inputHdr->isArch("x86_64h") ) {
        if ( !strcmp(dylib->inputHdr->installName(), "/System/Library/Frameworks/Foundation.framework/Versions/C/Foundation") )
            return;
        if ( !strcmp(dylib->inputHdr->installName(), "/usr/lib/system/libdispatch.dylib") )
            return;
    }

    // rdar://86911139
    if ( dylib->inputHdr->builtForPlatform(Platform::iOS)
        && !strcmp(dylib->inputHdr->installName(), "/System/Library/PrivateFrameworks/CoreUI.framework/CoreUI") )
        return;

    // Dylib segment is eligible.  Walk the GOTs
    __block std::optional<std::pair<Header::SegmentInfo, Header::SectionInfo>> gotSectionInfo;
    __block uint16_t chainedFixupFormat = 0;
    dylib->inputHdr->forEachSection(^(const Header::SegmentInfo& segInfo, const Header::SectionInfo& sectInfo, bool& stop) {
        if ( sectInfo.segmentName != segmentName )
            return;
        if ( sectInfo.sectionName != sectionName)
            return;
        gotSectionInfo = { segInfo, sectInfo };

        // As we found the section we want, also get its chained fixup format
        dylib->inputMF->withFileLayout(diag, ^(const mach_o::Layout& layout) {
            mach_o::Fixups fixups(layout);

            fixups.withChainStarts(diag, ^(const dyld_chained_starts_in_image* starts) {
                MachOFile::forEachFixupChainSegment(diag, starts,
                                                    ^(const dyld_chained_starts_in_segment* segmentInfo,
                                                      uint32_t segIndex, bool& stopSegment) {
                    if ( segIndex == sectInfo.segIndex ) {
                        chainedFixupFormat = segmentInfo->pointer_format;
                        stopSegment = true;
                    }
                });
            });
        });
        assert(chainedFixupFormat != 0);

        stop = true;
    });

    if ( diag.hasError() )
        return;

    if ( !gotSectionInfo )
        return;

    __block std::vector<mach_o::Fixups::BindTargetInfo> bindTargets;
    dylib->inputMF->withFileLayout(diag, ^(const mach_o::Layout& layout) {
        mach_o::Fixups fixups(layout);

        fixups.forEachBindTarget(diag, false, 0, ^(const mach_o::Fixups::BindTargetInfo& info, bool& stop) {
            bindTargets.push_back(info);
            if ( diag.hasError() )
                stop = true;
        }, ^(const mach_o::Fixups::BindTargetInfo& info, bool& stop) {
            // This shouldn't happen with chained fixups
            assert(0);
        });
    });

    if ( diag.hasError() )
        return;

    __block std::vector<const char*> dependents;
    dylib->inputMF->forEachDependentDylib(^(const char *loadPath, bool isWeak, bool isReExport, bool isUpward, uint32_t compatVersion, uint32_t curVersion, bool &stop) {
        dependents.push_back(loadPath);
    });

    bool hasFunctionVariantFixups = dylib->inputHdr->hasFunctionVariantFixups();

    // Walk the entries in this section
    // File layout so just add the file offset
    const uint8_t* content      = (const uint8_t*)dylib->inputHdr + gotSectionInfo->second.fileOffset;
    const uint8_t* pos          = content;
    const uint8_t* end          = content + gotSectionInfo->second.size;
    uint32_t       pointerSize  = dylib->inputHdr->pointerSize();
    assert((gotSectionInfo->second.size % pointerSize == 0));
    while ( pos != end ) {
        const dyld3::MachOLoaded::ChainedFixupPointerOnDisk* fixup = (const dyld3::MachOLoaded::ChainedFixupPointerOnDisk*)pos;
        pos += pointerSize;
        uint32_t bindOrdinal = ~0U;
        int64_t  addend = -1;
        bool isBind = fixup->isBind(chainedFixupFormat, bindOrdinal, addend);

        uint32_t sourceSectionOffset = (uint32_t)((uint64_t)fixup - (uint64_t)content);

        // Note down rebases, but otherwise skip them
        __block bool     targetIsFunctionVariant  = false;
        __block uint16_t functionVariantIndex     = 0;
        if ( !isBind ) {
            if ( hasFunctionVariantFixups ) {
                // see if this rebase is the local of an internal function variant
                uint32_t segIndex = gotSectionInfo->first.segmentIndex;
                dylib->inputImage->functionVariantFixups().forEachFixup(^(mach_o::FunctionVariantFixups::InternalFixup fixupInfo) {
                    if ( fixupInfo.segIndex != segIndex )
                        return;
                    uint64_t segOffset = sourceSectionOffset + gotSectionInfo->second.address - gotSectionInfo->first.vmaddr;
                    if ( fixupInfo.segOffset == segOffset ) {
                        targetIsFunctionVariant = true;
                        functionVariantIndex = fixupInfo.variantIndex;
                    }
                });
            }
            if ( !targetIsFunctionVariant ) {
                dylibOptimizedSection.addUnoptimizedOffset(sourceSectionOffset);
                continue;
            }
        }

        const CacheDylib*           targetDylib          = nullptr;
        CoalescedGOTSection::GOTKey key;
        if ( targetIsFunctionVariant ) {
            MachOFile::PointerMetaData pmd(fixup, chainedFixupFormat);
            char* synthName;
            asprintf(&synthName, "internal-function-variant#%d", functionVariantIndex);
            key         = { synthName, dylib->installName, pmd, false, true };
            targetDylib = dylib;
        }
        else {
            // We don't support addends right now.  But hopefully GOTs don't need them anyway
            if ( addend != 0 )
                continue;

            const mach_o::Fixups::BindTargetInfo& bindTarget = bindTargets[bindOrdinal];

            // TODO: Weak GOTs.  See rdar://86510941
            const char* targetInstallName = nullptr;
            if ( (bindTarget.libOrdinal > 0) && ((unsigned)bindTarget.libOrdinal <= dependents.size()) ) {
                targetInstallName = dependents[bindTarget.libOrdinal - 1];
            } else {
                dylibOptimizedSection.addUnoptimizedOffset(sourceSectionOffset);
                continue;
            }

            // find if bind target is really in another dylib or is a function variant
            CString betterDylib = getActualSymbolImplDylib(bindTarget.symbolName, targetInstallName, installNameToDylibMap, targetIsFunctionVariant, functionVariantIndex);
            if ( !betterDylib.empty() && (betterDylib != targetInstallName) ) {
                targetInstallName = betterDylib.c_str();
                //    fprintf(stderr, "%s found in %s instead of %s\n", bindTarget.symbolName, betterDylib.c_str(), targetInstallName);
            }

            if ( targetIsFunctionVariant )
                targetDylib = installNameToDylibMap.at(targetInstallName);

            MachOFile::PointerMetaData pmd(fixup, chainedFixupFormat);
            key = { bindTarget.symbolName, targetInstallName, pmd, bindTarget.weakImport, targetIsFunctionVariant };
        }

        if ( dylibOptimizedSection.addOptimizedOffset(sourceSectionOffset, pointerSize, key) ) {
            if (log) {
                uint64_t gotOffset = ((uint64_t)pos - (uint64_t)content) - pointerSize;
                printf("%s[%lld]: %s -> (%s, %s)\n",
                       sectionName.data(), gotOffset, dylib->inputHdr->installName(),
                       key.targetDylibName.data(), key.targetSymbolName.data());
            }
        }

        // store function-variant index in other map
        if ( targetIsFunctionVariant )
            dylibOptimizedSection.addFunctionVariantInfo(key, { targetDylib->cacheIndex, functionVariantIndex });
    }

    // Record which section we just visited
    dylibOptimizedSection.setSourceSectionInfo(gotSectionInfo->second);
}

// This runs after we've assigned Chunk's to SubCache's, but before we've actually
// allocated the space for the SubCache's.
// This pass takes all the GOTs and deduplicates them for the given SubCache DATA/AUTH region
Error SharedCacheBuilder::calculateUniqueGOTs()
{
    // Skip this optimiation on simulator until we've qualified it there
    if ( this->options.isSimulator() )
        return Error();

    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "calculateUniqueGOTs time");

    uint32_t pointerSize = config.layout.is64 ? 8 : 4;

    // DylibSegmentChunk's don't have a pointer to their cache dylib.  Make a map for them
    std::unordered_map<const InputFile*, CacheDylib*> fileToDylibMap;
    std::unordered_map<std::string_view, CacheDylib*> installNameToDylibMap;
    fileToDylibMap.reserve(this->cacheDylibs.size());
    for ( CacheDylib& dylib : this->cacheDylibs ) {
        fileToDylibMap[dylib.inputFile] = &dylib;
        installNameToDylibMap[dylib.installName] = &dylib;
    }

    for ( SubCache& subCache : this->subCaches ) {
        // Find the DATA_CONST/AUTH_CONST in each SubCache, if it has any
        Region* dataConstRegion = nullptr;
        Region* authConstRegion = nullptr;
        for ( Region& region : subCache.regions ) {
            if ( region.kind == Region::Kind::dataConst ) {
                dataConstRegion = &region;
                continue;
            }
            if ( region.kind == Region::Kind::authConst ) {
                authConstRegion = &region;
                continue;
            }
        }

        if ( (dataConstRegion == nullptr) && (authConstRegion == nullptr) )
            continue;

        for ( UniquedGOTKind sectionKind : { UniquedGOTKind::regular, UniquedGOTKind::authGot, UniquedGOTKind::authPtr } ) {

            Region* region = nullptr;
            std::string_view segmentName;
            std::string_view sectionName;
            const char* kindName = nullptr;
            CoalescedGOTSection* subCacheUniquedGOTs = nullptr;

            // Skip sections if their segment doesn't exist
            switch ( sectionKind ) {
                case UniquedGOTKind::regular:
                    region = dataConstRegion;
                    segmentName = "__DATA_CONST";
                    sectionName = "__got";
                    kindName = "regular";
                    subCacheUniquedGOTs = &subCache.uniquedGOTsOptimizer.regularGOTs;
                    break;
                case UniquedGOTKind::authGot:
                    region = authConstRegion;
                    segmentName = "__AUTH_CONST";
                    sectionName = "__auth_got";
                    kindName = "auth-gots";
                    subCacheUniquedGOTs = &subCache.uniquedGOTsOptimizer.authGOTs;
                    break;
                case UniquedGOTKind::authPtr:
                    region = authConstRegion;
                    segmentName = "__AUTH_CONST";
                    sectionName = "__auth_ptr";
                    kindName = "auth-ptrs";
                    subCacheUniquedGOTs = &subCache.uniquedGOTsOptimizer.authPtrs;
                    break;
            }
            if ( region == nullptr )
                continue;

            std::vector<OptimizedSection*> dylibOptimizedSections;
            dylibOptimizedSections.reserve(region->chunks.size());
            for ( const Chunk* chunk : region->chunks ) {
                const DylibSegmentChunk* segmentChunk = chunk->isDylibSegmentChunk();
                if ( !segmentChunk )
                    continue;

                if ( chunk->name() != segmentName )
                    continue;

                CacheDylib* dylib = fileToDylibMap.at(segmentChunk->inputFile);
                OptimizedGOTSection* dylibUniquedGOTs = nullptr;
                switch ( sectionKind ) {
                    case UniquedGOTKind::regular:
                        dylibUniquedGOTs = &dylib->optimizedSections.gots;
                        break;
                    case UniquedGOTKind::authGot:
                        dylibUniquedGOTs = &dylib->optimizedSections.auth_gots;
                        break;
                    case UniquedGOTKind::authPtr:
                        dylibUniquedGOTs = &dylib->optimizedSections.auth_ptrs;
                        break;
                }

                // Set the dylib GOTs to point to the subCache they'll be uniqued to
                dylibUniquedGOTs->setSubCacheSection(subCacheUniquedGOTs);

                parseGOTs(dylib, segmentChunk, segmentName, sectionName, installNameToDylibMap, *dylibUniquedGOTs);
            }

            if ( subCacheUniquedGOTs->empty() )
                continue;

            subCacheUniquedGOTs->finalize(pointerSize, sectionName, config, subCache, *region);

            if ( this->config.log.printStats ) {
                stats.add("  got uniquing: uniqued %lld %s GOTs to %lld GOTs\n",
                          subCacheUniquedGOTs->numSourceGOTs(), kindName, subCacheUniquedGOTs->numCacheGOTs());
            }
        }
    }

    return Error();
}

// Sort the segments in each subCache region.  The final subCache may have a single DATA region, but inside
// that we have __DATA and __DATA_DIRTY.  We want the __DATA_DIRTY in particular to be sorted and contiguous
void SharedCacheBuilder::sortSubCacheSegments()
{
    Timer::Scope timedScope(this->config, "sortSubCacheSegments time");

    auto textSortOrder = [](const Chunk* a, const Chunk* b) -> bool {
        // Sort the cache header before other TEXT atoms
        if ( a->sortOrder() != b->sortOrder() )
            return a->sortOrder() < b->sortOrder();

        // Note we are using a stable sort, so if the kind's aren't different, return false
        // and we'll keep Section's in the order they were added to the vector
        return false;
    };

    const auto& dirtyDataSegmentOrdering = options.dirtyDataSegmentOrdering;
    auto        dataSortOrder            = [dirtyDataSegmentOrdering](const Chunk* a, const Chunk* b) -> bool {
        // Sort DATA_DIRTY before DATA
        if ( a->sortOrder() != b->sortOrder() )
            return a->sortOrder() < b->sortOrder();

        const DylibSegmentChunk* segmentA = a->isDylibSegmentChunk();
        const DylibSegmentChunk* segmentB = b->isDylibSegmentChunk();

        // There can be data chunks that aren't dylib segments, e.g. ObjCHeaderInfoReadWriteChunk.
        if ( segmentA && segmentB && segmentA->kind == DylibSegmentChunk::Kind::dylibDataDirty ) {
            const auto& orderA = dirtyDataSegmentOrdering.find(segmentA->inputFile->path);
            const auto& orderB = dirtyDataSegmentOrdering.find(segmentB->inputFile->path);
            bool        foundA = (orderA != dirtyDataSegmentOrdering.end());
            bool        foundB = (orderB != dirtyDataSegmentOrdering.end());

            // Order all __DATA_DIRTY segments specified in the order file first, in the order specified in the file,
            // followed by any other __DATA_DIRTY segments in lexicographic order.
            if ( foundA && foundB )
                return orderA->second < orderB->second;
            else if ( foundA )
                return true;
            else if ( foundB )
                return false;
        }

        const DylibSegmentChunk* dylibA = a->isTPROChunk();
        const DylibSegmentChunk* dylibB = b->isTPROChunk();
        // Note this shouldn't be possible, but best to be safe and avoid asserting
        if ( dylibA && dylibB ) {
            // Sort dyld last so that its allocator gets packed with TPRO from other dylibs
            bool isDyldA = dylibA->inputFile->path == "/usr/lib/dyld";
            bool isDyldB = dylibB->inputFile->path == "/usr/lib/dyld";
            if ( isDyldA != isDyldB )
                return !isDyldA;
        }

        // Note we are using a stable sort, so if the kind's aren't different, return false
        // and we'll keep Section's in the order they were added to the vector
        return false;
    };

    auto dataConstSortOrder = [](const Chunk* a, const Chunk* b) -> bool {
        // Sort TPRO_CONST before DATA_CONST. This only happens on x86_64
        // where we put TPRO_CONST and DATA_CONST in the same Region
        if ( a->sortOrder() != b->sortOrder() )
            return a->sortOrder() < b->sortOrder();

        // Note we are using a stable sort, so if the kind's aren't different, return false
        // and we'll keep Section's in the order they were added to the vector
        return false;
    };

    auto tproConstSortOrder = [](const Chunk* a, const Chunk* b) -> bool {
        // Sort uniqued GOTs before dylib TPRO_CONST.  This puts the uniqued
        // GOTs before the libdyld TPRO_CONST, but should still be on the same page
        if ( a->sortOrder() != b->sortOrder() )
            return a->sortOrder() < b->sortOrder();

        const DylibSegmentChunk* dylibA = a->isTPROChunk();
        const DylibSegmentChunk* dylibB = b->isTPROChunk();
        // Note this shouldn't be possible, but best to be safe and avoid asserting
        if ( !dylibA || !dylibB )
            return false;

        // Sort dyld last so that its allocator gets packed with TPRO from other dylibs
        bool isDyldA = dylibA->inputFile->path == "/usr/lib/dyld";
        bool isDyldB = dylibB->inputFile->path == "/usr/lib/dyld";
        if ( isDyldA != isDyldB )
            return !isDyldA;

        // Note we are using a stable sort, so if the kind's aren't different, return false
        // and we'll keep Section's in the order they were added to the vector
        return false;
    };

    auto readOnlySortOrder = [](const Chunk* a, const Chunk* b) -> bool {
        // Sort read-only segments before LINKEDIT
        if ( a->sortOrder() != b->sortOrder() )
            return a->sortOrder() < b->sortOrder();

        // Note we are using a stable sort, so if the kind's aren't different, return false
        // and we'll keep Section's in the order they were added to the vector
        return false;
    };

    for ( SubCache& subCache : this->subCaches ) {
        for ( Region& region : subCache.regions ) {
            switch ( region.kind ) {
                case Region::Kind::text:
                    std::stable_sort(region.chunks.begin(), region.chunks.end(), textSortOrder);
                    break;
                case Region::Kind::dataConst:
                case Region::Kind::authConst:
                    std::stable_sort(region.chunks.begin(), region.chunks.end(), dataConstSortOrder);
                    break;
                case Region::Kind::tproConst:
                case Region::Kind::tproAuthConst:
                    std::stable_sort(region.chunks.begin(), region.chunks.end(), tproConstSortOrder);
                    break;
                case Region::Kind::data:
                case Region::Kind::auth:
                    std::stable_sort(region.chunks.begin(), region.chunks.end(), dataSortOrder);
                    break;
                case Region::Kind::readOnly:
                case Region::Kind::linkedit:
                    std::stable_sort(region.chunks.begin(), region.chunks.end(), readOnlySortOrder);
                    break;
                case Region::Kind::unmapped:
                case Region::Kind::dynamicConfig:
                case Region::Kind::codeSignature:
                case Region::Kind::numKinds:
                    break;
            }
        }
    }

    // After sorting, we have to add alignment chunks before/after x86_64 TPRO
    if ( this->config.layout.tproIsInData )
        addAlignmentChunks();
}

void SharedCacheBuilder::addAlignmentChunks()
{
    for ( SubCache& subCache : this->subCaches ) {
        SubCache::forEachTPRORegionInData(&subCache, {}, ^(Region& region, const Chunk *firstChunk, const Chunk *lastChunk) {
            // Add alignment before the first chunk
            {
                auto firstPos = std::find(region.chunks.begin(), region.chunks.end(), firstChunk);
                assert(firstPos != region.chunks.end());
                region.chunks.insert(firstPos, &region.alignmentChunks.emplace_back());
            }

            // Add alignment after the last chunk
            {
                auto lastPos = std::find(region.chunks.begin(), region.chunks.end(), lastChunk);
                assert(lastPos != region.chunks.end());
                region.chunks.insert(lastPos + 1, &region.alignmentChunks.emplace_back());
            }
        });
    }
}

void SharedCacheBuilder::calculateSlideInfoSize()
{
    Timer::Scope timedScope(this->config, "calculateSlideInfoSize time");

    auto calculateRegionSlideInfoSize = [](BuilderConfig& builderConfig,
                                           Region::Kind regionKind, const std::vector<Region>& regions,
                                           const std::unique_ptr<cache_builder::SlideInfoChunk>& slideInfo) {
        if ( !slideInfo )
            return;

        const Region* foundRegion = nullptr;
        for ( const Region& region : regions ) {
            if ( region.kind == regionKind ) {
                foundRegion = &region;
                break;
            }
        }

        assert(foundRegion != nullptr);

        CacheVMSize totalRegionVMSize(0ULL);
        for ( const Chunk* chunk : foundRegion->chunks ) {
            totalRegionVMSize = alignTo(totalRegionVMSize, chunk->alignment());
            totalRegionVMSize += chunk->cacheVMSize;
        }
        totalRegionVMSize = alignPage(totalRegionVMSize);

        uint64_t pagesToSlide = (totalRegionVMSize.rawValue() / builderConfig.slideInfo.slideInfoPageSize);

        // Slide info needs a certain number of bytes per page
        uint64_t slideInfoSize = 0;
        switch ( builderConfig.slideInfo.slideInfoFormat.value() ) {
            case cache_builder::SlideInfo::SlideInfoFormat::v1:
                slideInfoSize += sizeof(dyld_cache_slide_info);

                // HACK: v1 info wants to round up the toc_count to 128 so that all entries start on a 128 boundary
                // We can do this by just adding one more page
                ++pagesToSlide;
                break;
            case cache_builder::SlideInfo::SlideInfoFormat::v2:
                slideInfoSize += sizeof(dyld_cache_slide_info2);
                break;
            case cache_builder::SlideInfo::SlideInfoFormat::v3:
                slideInfoSize += sizeof(dyld_cache_slide_info3);
                break;
            case cache_builder::SlideInfo::SlideInfoFormat::v5:
                slideInfoSize += sizeof(dyld_cache_slide_info5);
                break;
        }
        slideInfoSize += pagesToSlide * builderConfig.slideInfo.slideInfoBytesPerDataPage;

        slideInfo->cacheVMSize      = CacheVMSize(slideInfoSize);
        slideInfo->subCacheFileSize = CacheFileSize(slideInfoSize);
    };

    for ( const SubCache& subCache : this->subCaches ) {
        calculateRegionSlideInfoSize(this->config, Region::Kind::tproConst, subCache.regions, subCache.tproConstSlideInfo);
        calculateRegionSlideInfoSize(this->config, Region::Kind::data, subCache.regions, subCache.dataSlideInfo);
        calculateRegionSlideInfoSize(this->config, Region::Kind::dataConst, subCache.regions, subCache.dataConstSlideInfo);
        calculateRegionSlideInfoSize(this->config, Region::Kind::tproAuthConst, subCache.regions, subCache.tproAuthConstSlideInfo);
        calculateRegionSlideInfoSize(this->config, Region::Kind::auth, subCache.regions, subCache.authSlideInfo);
        calculateRegionSlideInfoSize(this->config, Region::Kind::authConst, subCache.regions, subCache.authConstSlideInfo);
    }
}

void SharedCacheBuilder::calculateCodeSignatureSize()
{
    Timer::Scope timedScope(this->config, "calculateCodeSignatureSize time");

    for ( SubCache& subCache : this->subCaches ) {
        // Note we use file size, as regions such as the unmapped symbols have a file size but not a VM size
        CacheFileSize totalSize(0ULL);
        for ( const Region& region : subCache.regions ) {
            // Region's should start page aligned
            totalSize = alignPage(totalSize);
            for ( const Chunk* chunk : region.chunks ) {
                // Skip the code signature chunk we are computing
                if ( chunk == subCache.codeSignature.get() )
                    continue;
                totalSize = alignTo(totalSize, chunk->alignment());
                totalSize += chunk->subCacheFileSize;
            }
            totalSize = alignPage(totalSize);
        }

        subCache.setCodeSignatureSize(this->options, this->config, totalSize);
    }
}

void SharedCacheBuilder::printSubCaches() const
{
    const bool printSegments = this->config.log.printDebugCacheLayout;

    if ( !this->config.log.printStats )
        return;

    for ( const SubCache& subCache : this->subCaches ) {
        this->config.log.log("SubCache[%d]\n", (uint32_t)(&subCache - this->subCaches.data()));
        for ( const Region& region : subCache.regions ) {
            const char* regionName = nullptr;
            switch ( region.kind ) {
                case Region::Kind::text:
                    regionName = "text";
                    break;
                case Region::Kind::data:
                    regionName = "data";
                    break;
                case Region::Kind::dataConst:
                    regionName = "dataConst";
                    break;
                case Region::Kind::tproConst:
                    regionName = "tproConst";
                    break;
                case Region::Kind::auth:
                    regionName = "auth";
                    break;
                case Region::Kind::authConst:
                    regionName = "authConst";
                    break;
                case Region::Kind::tproAuthConst:
                    regionName = "tproAuthConst";
                    break;
                case Region::Kind::readOnly:
                    regionName = "readOnly";
                    break;
                case Region::Kind::linkedit:
                    regionName = "linkedit";
                    break;
                case Region::Kind::unmapped:
                    regionName = "unmapped";
                    break;
                case Region::Kind::dynamicConfig:
                    regionName = "dynamicConfig";
                    break;
                case Region::Kind::codeSignature:
                    regionName = "codeSignature";
                    break;
                case Region::Kind::numKinds:
                    assert(0);
            }

            this->config.log.log("  %s (%d chunks)\n", regionName, (uint32_t)region.chunks.size());

            if ( printSegments ) {
                for ( const Chunk* chunk : region.chunks ) {
                    std::string_view name = chunk->name();
                    this->config.log.log("    %s\n", name.data());
                }
            }
        }
    }
}

// This is the arm64 layout, where we start each of TEXT/DATA/LINKEDIT 32MB after the last region,
// so that different permissions are on their own 32MNB ranges.
Error SharedCacheBuilder::computeSubCacheContiguousVMLayout()
{
    // Add padding between each region, and set the Region VMAddr's

    // We may be building for universal, in which case we have both customer and development
    // main caches, and customer/development stubs.  Other sub-caches are shared though.
    // We need to walk the subcaches starting from the main caches, and make sure to never
    // cross the streams between customer/development
    SubCache* mainDevelopmentCache = nullptr;
    SubCache* mainCustomerCache = nullptr;
    SubCache* symbolsCache = nullptr;
    for ( SubCache& subCache : this->subCaches ) {
        if ( subCache.isMainDevelopmentCache() ) {
            assert(mainDevelopmentCache == nullptr);
            mainDevelopmentCache = &subCache;
            continue;
        }
        if ( subCache.isMainCustomerCache() ) {
            assert(mainCustomerCache == nullptr);
            mainCustomerCache = &subCache;
            continue;
        }
        if ( subCache.isSymbolsCache() ) {
            assert(symbolsCache == nullptr);
            symbolsCache = &subCache;
            continue;
        }
    }

    // We must have a development cache.  Customer is optional
    assert(mainDevelopmentCache != nullptr);

    // First walk the development cache and lay out its dylibs
    {
        std::vector<SubCache*> devSubCaches;
        devSubCaches.push_back(mainDevelopmentCache);
        devSubCaches.insert(devSubCaches.end(), mainDevelopmentCache->subCaches.begin(),
                            mainDevelopmentCache->subCaches.end());

        // Add the symbols cache.  It's cache header needs to be correctly assigned an
        // address
        if ( symbolsCache != nullptr )
            devSubCaches.push_back(symbolsCache);

        CacheVMAddress vmAddress = this->config.layout.cacheBaseAddress;
        const Region* prevRegion = nullptr;
        for ( SubCache* subCache : devSubCaches ) {
            subCache->subCacheVMAddress = vmAddress;
            for ( Region& region : subCache->regions ) {
                // Skip Region's like the code signature which does not take up VM space
                if ( !region.needsSharedCacheReserveAddressSpace() )
                    continue;

                // Add padding before this region (normally) if we change permissions
                if ( (prevRegion != nullptr) && prevRegion->needsRegionPadding(region) )
                    vmAddress += this->config.layout.contiguous->regionPadding;

                region.subCacheVMAddress = vmAddress;
                vmAddress += region.subCacheVMSize;

                prevRegion = &region;
            }
        }

        // If we have a symbols file, then we don't want to take its VMSize in to account when
        // computing the max mapped size of the cache files
        if ( symbolsCache != nullptr )
            vmAddress = symbolsCache->subCacheVMAddress;
        this->totalVMSize = CacheVMSize((vmAddress - this->config.layout.cacheBaseAddress).rawValue());
    }

    // If we have a customer cache, then walk it, and set any subCaches we don't share with
    // the dev cache
    if ( mainCustomerCache != nullptr ) {
        std::vector<SubCache*> customerSubCaches;
        customerSubCaches.push_back(mainCustomerCache);
        customerSubCaches.insert(customerSubCaches.end(), mainCustomerCache->subCaches.begin(),
                                 mainCustomerCache->subCaches.end());

        // Add the symbols cache.  It's cache header needs to be correctly assigned an
        // address
        if ( symbolsCache != nullptr )
            customerSubCaches.push_back(symbolsCache);

        CacheVMAddress vmAddress = this->config.layout.cacheBaseAddress;
        const Region* prevRegion = nullptr;
        for ( SubCache* subCache : customerSubCaches ) {
            // The dev cache already visited sub caches.  We should only set addresses in
            // main/stubs here
            if ( subCache->isSubCache() || subCache->isSymbolsCache() ) {
                assert(subCache->subCacheVMAddress == vmAddress);
            } else {
                subCache->subCacheVMAddress = vmAddress;
            }
            for ( Region& region : subCache->regions ) {
                // Skip Region's like the code signature which does not take up VM space
                if ( !region.needsSharedCacheReserveAddressSpace() )
                    continue;

                // Add padding before this region (normally) if we change permissions
                if ( (prevRegion != nullptr) && prevRegion->needsRegionPadding(region) )
                    vmAddress += this->config.layout.contiguous->regionPadding;

                if ( subCache->isSubCache() || subCache->isSymbolsCache()  ) {
                    assert(region.subCacheVMAddress == vmAddress);
                } else {
                    region.subCacheVMAddress = vmAddress;
                }
                vmAddress += region.subCacheVMSize;

                prevRegion = &region;
            }
        }

        // If we have a symbols file, then we don't want to take its VMSize in to account when
        // computing the max mapped size of the cache files
        if ( symbolsCache != nullptr )
            vmAddress = symbolsCache->subCacheVMAddress;

        CacheVMSize totalCustomerCacheSize((vmAddress - this->config.layout.cacheBaseAddress).rawValue());
        assert(this->totalVMSize == totalCustomerCacheSize);
    }

    return Error();
}

// This is the x86_64 layout, where we start each of TEXT/DATA/LINKEDIT on their own 1GB boundaries
// This handles both large and regular layouts
Error SharedCacheBuilder::computeSubCacheDiscontiguousVMLayout()
{
    // Each region will start on 1GB boundaries to get optimal page-tables.  We require regions are always less than 1GB in size
    uint64_t regionAlignment = this->config.layout.discontiguous->regionAlignment.value();

    // Add padding between each region, and set the Region VMAddr's
    CacheVMAddress vmAddress         = this->config.layout.cacheBaseAddress;
    uint32_t       prevRegionMaxProt = 0;
    for ( SubCache& subCache : this->subCaches ) {

        // Align the start of every subCache to a 1GB boundary
        vmAddress = alignTo(vmAddress, regionAlignment);

        subCache.subCacheVMAddress = vmAddress;
        for ( Region& region : subCache.regions ) {
            // Skip Region's like the code signature which does not take up VM space
            if ( !region.needsSharedCacheReserveAddressSpace() )
                continue;

            // Align to the next 1GB boundary, but only if the permissions change.
            // We don't have enough VM space to pad between DATA and DATA_CONST
            uint32_t maxProt = region.maxProt();
            if ( (prevRegionMaxProt & VM_PROT_WRITE) != (maxProt & VM_PROT_WRITE) )
                vmAddress = alignTo(vmAddress, regionAlignment);

            region.subCacheVMAddress = vmAddress;
            vmAddress += region.subCacheVMSize;

            prevRegionMaxProt = maxProt;
        }

        // Add space for Rosetta
        if ( !subCache.isSymbolsCache() ) {
            const Region* lastReadWriteRegion = nullptr;
            const Region* lastReadOnlyRegion = nullptr;
            for ( Region& region : subCache.regions ) {
                switch ( region.kind ) {
                    case Region::Kind::text:
                    case Region::Kind::unmapped:
                    case Region::Kind::codeSignature:
                    case Region::Kind::numKinds:
                        break;
                    case Region::Kind::tproConst:
                    case Region::Kind::data:
                    case Region::Kind::dataConst:
                    case Region::Kind::tproAuthConst:
                    case Region::Kind::auth:
                    case Region::Kind::authConst:
                        lastReadWriteRegion = &region;
                        break;
                    case Region::Kind::readOnly:
                    case Region::Kind::dynamicConfig:
                    case Region::Kind::linkedit:
                        lastReadOnlyRegion = &region;
                        break;
                }
            }

            // Rosetta RO
            {
                // Take 1GB + any remaining space from the end of LINKEDIT
                CacheVMAddress endOfLinkedit = lastReadOnlyRegion->subCacheVMAddress + lastReadOnlyRegion->subCacheVMSize;

                vmAddress += CacheVMSize(1ULL << 30);
                vmAddress = alignTo(vmAddress, regionAlignment);

                uint64_t rosettaSpace = (vmAddress - endOfLinkedit).rawValue();
                subCache.rosettaReadOnlyAddr = endOfLinkedit.rawValue();
                subCache.rosettaReadOnlySize = rosettaSpace;
            }

            // Rosetta RW
            {
                CacheVMAddress endOfData = lastReadWriteRegion->subCacheVMAddress + lastReadWriteRegion->subCacheVMSize;
                CacheVMAddress startOfNextRegion = alignTo(endOfData, regionAlignment);
                uint64_t remainingSpace = (startOfNextRegion - endOfData).rawValue();

                // There should be plenty of space up to half the region, so that we have enough slide
                remainingSpace = remainingSpace / 2;

                subCache.rosettaReadWriteAddr = endOfData.rawValue();
                subCache.rosettaReadWriteSize = remainingSpace;
            }
        }
    }

    this->totalVMSize = CacheVMSize((vmAddress - this->config.layout.cacheBaseAddress).rawValue());

    return Error();
}

void SharedCacheBuilder::evictLeafDylibs(CacheVMSize reductionTarget)
{
    // build a reverse map of all dylib dependencies
    std::unordered_map<std::string_view, std::unordered_set<std::string_view>> references;
    // Ensure we have an entry (even if it is empty)
    for ( const CacheDylib& cacheDylib : cacheDylibs )
        references[cacheDylib.installName] = { };
    
    for ( const CacheDylib& cacheDylib : cacheDylibs ) {
        for ( const CacheDylib::DependentDylib& depDylib : cacheDylib.dependents ) {
            // Skip missing weak links
            if ( depDylib.dylib == nullptr )
                continue;
            references[depDylib.dylib->installName].insert(cacheDylib.installName);
        }
    }

    struct DylibAndSize
    {
        CacheDylib* dylib;
        CacheVMSize size;
    };

    // Find the sizes of all the dylibs
    std::vector<DylibAndSize> dylibsToSort;
    for ( CacheDylib& cacheDylib : cacheDylibs ) {
        CacheVMSize segsSize = CacheVMSize(0ULL);
        for ( const DylibSegmentChunk& segment : cacheDylib.segments ) {
            if ( segment.segmentName == "__LINKEDIT" )
                continue;

            segsSize += segment.cacheVMSize;
        }
        dylibsToSort.push_back({ &cacheDylib, segsSize });
    }

    // Build an ordered list of what to remove. At each step we do following
    // 1) Find all dylibs that nothing else depends on
    // 2a) If any of those dylibs are not in the order select the largest one of them
    // 2b) If all the leaf dylibs are in the order file select the last dylib that appears last in the order file
    // 3) Remove all entries to the removed file from the reverse dependency map
    // 4) Go back to one and repeat until there are no more evictable dylibs
    // This results in us always choosing the locally optimal selection, and then taking into account how that impacts
    // the dependency graph for subsequent selections

    std::vector<DylibAndSize> sortedDylibs;
    bool candidateFound = true;
    while ( candidateFound ) {
        candidateFound = false;
        DylibAndSize candidate;
        uint64_t candidateOrder = 0;
        for( const auto& dylib : dylibsToSort ) {
            const auto& dylibRefs = references.at(dylib.dylib->installName);
            if ( !dylibRefs.empty())
                continue;

            const auto& j = options.dylibOrdering.find(std::string(dylib.dylib->installName));
            uint64_t order = 0;
            if ( j != options.dylibOrdering.end() ) {
                order = j->second;
            } else {
                // Not in the order file, set order sot it goes to the front of the list
                order = UINT64_MAX;
            }
            if ( order > candidateOrder || (order == UINT64_MAX && candidate.size < dylib.size) ) {
                // The new file is either a lower priority in the order file
                // or the same priority as the candidate but larger
                candidate = dylib;
                candidateOrder = order;
                candidateFound = true;
            }
        }
        if (candidateFound) {
            sortedDylibs.push_back(candidate);
            references.erase(candidate.dylib->installName);
            for (auto& dependent : references) {
                (void)dependent.second.erase(candidate.dylib->installName);
            }
            auto j = std::find_if(dylibsToSort.begin(), dylibsToSort.end(),
                                  [&candidate](const DylibAndSize& dylib) {
                return candidate.dylib->installName == dylib.dylib->installName;
            });
            if ( j != dylibsToSort.end() ) {
                dylibsToSort.erase(j);
            }
        }
    }

     // build set of dylibs that if removed will allow cache to build
    for ( DylibAndSize& dylib : sortedDylibs ) {
        this->evictedDylibs.push_back(dylib.dylib->inputFile->path);
        if ( dylib.size > reductionTarget )
            break;
        reductionTarget -= dylib.size;
    }
}

// In file layout, we need each Region to start page-aligned.  Within a Region, we can pack pages
// to sub-page offsets
Error SharedCacheBuilder::computeSubCacheLayout()
{
    Timer::Scope timedScope(this->config, "computeSubCacheLayout time");

    // Layout the Section's inside each Region.  The cache adds zero fill, so we always use the VM size
    // for the size of each piece, even though we are computing file layout.
    for ( SubCache& subCache : this->subCaches ) {
        CacheFileOffset subCacheFileOffset(0ULL);
        for ( Region& region : subCache.regions ) {
            // Make sure every region starts on a page aligned address.  Then subsequent aligned Section's will work
            assert((subCacheFileOffset.rawValue() % this->config.layout.pageSize) == 0);
            region.subCacheFileOffset = subCacheFileOffset;

            // We don't use a type-safe wrapper here as we are mixing and matching VM and file layout and it gets messy
            uint64_t regionFileSize = 0;
            uint64_t regionVMSize   = 0;
            bool seenUnmappedRegion = false;
            bool seenZeroFillChunk = false;
            for ( Chunk* section : region.chunks ) {
                // Align the start of the section, if needed
                assert(section->alignment() != 0);
                regionFileSize = alignTo(regionFileSize, section->alignment());
                regionVMSize   = alignTo(regionVMSize, section->alignment());

                // Update the section to know where it'll be in the subCache
                section->subCacheFileOffset = region.subCacheFileOffset + CacheFileSize(regionFileSize);

                if ( region.needsSharedCacheReserveAddressSpace() ) {
                    // We can't have a region with VM space after one without
                    assert(!seenUnmappedRegion);

                    // We support zero-fill chunks, which really don't take up file space
                    // but only if they are at the end of their Region
                    if ( section->isZeroFill() ) {
                        if ( section->subCacheFileSize.rawValue() != 0 )
                            return Error("zerofill chunk (%s) should not have a file size", section->name());
                        if ( section->cacheVMSize.rawValue() == 0 )
                            return Error("zerofill chunk (%s) should have a VM size", section->name());

                        regionVMSize += section->cacheVMSize.rawValue();

                        seenZeroFillChunk = true;
                    } else {
                        // We can't have a chunk which needs file space after a zero-fill one
                        if ( seenZeroFillChunk )
                            return Error("regular chunk (%s) after zero-fill chunk", section->name());

                        // Note we use VMSize due to zero-fill
                        assert(section->subCacheFileSize.rawValue() <= section->cacheVMSize.rawValue());
                        regionFileSize += section->cacheVMSize.rawValue();
                        regionVMSize += section->cacheVMSize.rawValue();
                    }
                }
                else {
                    // The code signature doesn't get a mapping, so we have to use its file size instead
                    regionFileSize += section->subCacheFileSize.rawValue();
                    assert(section->cacheVMSize.rawValue() == 0);
                }
            }

            // Align the size of each region
            regionFileSize          = alignPage(regionFileSize);
            regionVMSize            = alignPage(regionVMSize);
            region.subCacheFileSize = CacheFileSize(regionFileSize);
            region.subCacheVMSize   = CacheVMSize(regionVMSize);
            subCacheFileOffset += region.subCacheFileSize;
        }
    }

    // VM layout is different depending on regular/large/split
    if ( config.layout.contiguous.has_value() ) {
        if ( Error error = computeSubCacheContiguousVMLayout(); error.hasError() )
            return error;
    } else {
        if ( Error error = computeSubCacheDiscontiguousVMLayout(); error.hasError() )
            return error;
    }
    
    if ( this->totalVMSize > this->config.layout.cacheSize ) {
        evictLeafDylibs(this->totalVMSize - this->config.layout.cacheSize);
        return Error("Cache overflow (0x%llx > 0x%llx)",
                     this->totalVMSize.rawValue(),
                     this->config.layout.cacheSize.rawValue());
    }

    // Update Section VMAddr's now that we know where all the Region's are in memory
    for ( SubCache& subCache : this->subCaches ) {
        for ( Region& region : subCache.regions ) {
            for ( Chunk* section : region.chunks ) {
                // Update the section to know where it'll be in the subCache
                if ( region.needsSharedCacheReserveAddressSpace() ) {
                    // FIXME: Use something type-safe.  Is a "fileOffset - fileOffset" a "fileSize" for example?
                    uint64_t offsetInRegion = section->subCacheFileOffset.rawValue() - region.subCacheFileOffset.rawValue();
                    section->cacheVMAddress = region.subCacheVMAddress + VMOffset(offsetInRegion);
                }
            }
        }
    }

    return Error();
}

Error SharedCacheBuilder::allocateSubCacheBuffers()
{
    const bool log = this->options.debug;

    Timer::Scope timedScope(this->config, "allocateSubCacheBuffers time");

    for ( uint32_t subCacheIndex = 0; subCacheIndex != this->subCaches.size(); ++subCacheIndex ) {
        SubCache& subCache = this->subCaches[subCacheIndex];

        // The last region has the size we need to allocate
        const Region& lastRegion = subCache.regions.back();
        uint64_t      bufferSize = (lastRegion.subCacheFileOffset + lastRegion.subCacheFileSize).rawValue();

        // The MRM builder has no file system, so use an in-memory buffer
        vm_address_t fullAllocatedBuffer;
        if ( kern_return_t kr = vm_allocate(mach_task_self(), &fullAllocatedBuffer, bufferSize, VM_FLAGS_ANYWHERE); kr != 0 ) {
            return Error("could not allocate buffer because: %d", kr);
        }

        uint8_t *buffer = (uint8_t*)fullAllocatedBuffer;
        subCache.buffer     = buffer;
        subCache.bufferSize = bufferSize;

        if ( log ) {
            this->config.log.log("SubCache[%d] allocated (%p..%p)\n",
                                 subCacheIndex,
                                 buffer, (uint8_t*)buffer + bufferSize);
        }

        for ( Region& region : subCache.regions ) {
            region.subCacheBuffer = (uint8_t*)subCache.buffer + region.subCacheFileOffset.rawValue();
            for ( Chunk* section : region.chunks ) {
                // Skip empty sections, eg, LINKEDIT.
                if ( section->subCacheFileSize == CacheFileSize(0ULL) )
                    continue;
                section->subCacheBuffer = (uint8_t*)subCache.buffer + section->subCacheFileOffset.rawValue();
                assert(section->subCacheBuffer >= subCache.buffer);
                assert((section->subCacheBuffer + section->cacheVMSize.rawValue()) <= (subCache.buffer + subCache.bufferSize));
            }
        }
    }

    // Cache dylibs now have a location in the buffer.  Set them
    for ( CacheDylib& cacheDylib : this->cacheDylibs ) {
        assert(!cacheDylib.segments.empty());
        assert(cacheDylib.segments[0].kind == cache_builder::DylibSegmentChunk::Kind::dylibText);
        cacheDylib.cacheMF          = (MachOFile*)cacheDylib.segments[0].subCacheBuffer;
        cacheDylib.cacheHdr         = (const Header*)cacheDylib.segments[0].subCacheBuffer;
        cacheDylib.cacheLoadAddress = cacheDylib.segments[0].cacheVMAddress;
    }

    // Chunks now have a location, so setup ASLRTrackers on anything which needs them
    for ( SubCache& subCache : this->subCaches ) {
        for ( Region& region : subCache.regions ) {
            for ( Chunk* chunk : region.chunks ) {
                if ( SlidChunk* slidChunk = chunk->isSlidChunk() ) {
                    slidChunk->tracker.setDataRegion(chunk->subCacheBuffer, chunk->cacheVMSize.rawValue());
                }
            }
        }
    }

    // Add a watchpoint for anything we need to debug
#if 0
    {
        CacheVMAddress vmAddrToWatch(0x00007FFB40FB4D58ULL);
        for ( const SubCache& subCache : this->subCaches ) {
            for ( const Region& region : subCache.regions ) {
                if ( !region.needsSharedCacheReserveAddressSpace() )
                    continue;
                for ( const Chunk* chunk : region.chunks ) {
                    if ( vmAddrToWatch < chunk->cacheVMAddress )
                        continue;
                    if ( vmAddrToWatch >= (chunk->cacheVMAddress + chunk->cacheVMSize) )
                        continue;
                    VMOffset offsetInChunk = vmAddrToWatch - chunk->cacheVMAddress;
                    uint8_t* addrToWatch = chunk->subCacheBuffer + offsetInChunk.rawValue();
                    printf("watchpoint set expression -w w -s 8 -- %p\n", addrToWatch);
                    printf("");
                }
            }
        }
    }
#endif


    // Add a watchpoint for anything we need to debug
#if 0
    {
        CacheFileOffset fileOffsetToWatch(0x0012bc0ULL);
        std::string_view suffixToWatch = ".01";
        for ( const SubCache& subCache : this->subCaches ) {
            if ( subCache.fileSuffix != suffixToWatch )
                continue;
            for ( const Region& region : subCache.regions ) {
                for ( const Chunk* chunk : region.chunks ) {
                    if ( fileOffsetToWatch < chunk->subCacheFileOffset )
                        continue;
                    if ( fileOffsetToWatch >= (chunk->subCacheFileOffset + chunk->subCacheFileSize) )
                        continue;
                    uint64_t offsetInChunk = fileOffsetToWatch.rawValue() - chunk->subCacheFileOffset.rawValue();
                    uint8_t* addrToWatch = chunk->subCacheBuffer + offsetInChunk;
                    printf("watchpoint set expression -w w -s 8 -- %p\n", addrToWatch);
                    printf("");
                }
            }
        }
    }
#endif

    return Error();
}

// We threw away the LINKEDIT segment and created LinkeditChunk's instead.  This pass works out
// how large the combined LINKEDIT is for each dylib, and sets up the dylib segment appropriately
void SharedCacheBuilder::setupDylibLinkedit()
{
    Timer::Scope timedScope(this->config, "setupDylibLinkedit time");

    // Find all the LINKEDIT
    std::unordered_map<const InputFile*, const Region*> linkeditRegionsOwner;
    auto& linkeditRegions = linkeditRegionsOwner;
    for ( const SubCache& subCache : this->subCaches ) {
        for ( const Region& region : subCache.regions ) {
            if ( region.kind != Region::Kind::linkedit )
                continue;

            // Found a linkedit region.  Now track it
            for ( const Chunk* chunk : region.chunks ) {
                if ( const LinkeditDataChunk* linkeditChunk = chunk->isLinkeditDataChunk() ) {
                    linkeditRegions[linkeditChunk->inputFile] = &region;
                }
            }
        }
    }

    Error err = parallel::forEach(this->cacheDylibs, ^(size_t index, CacheDylib& cacheDylib) {
        // Find the linkedit segment in the dylib and set its range to the linkedit Region
        for ( DylibSegmentChunk& segment : cacheDylib.segments ) {
            if ( segment.segmentName == "__LINKEDIT" ) {

                const Region* region = linkeditRegions.at(cacheDylib.inputFile);
                // The segment should be somewhere in the segment VM range.  Then we'll reset it
                // to the start of the range
                assert(segment.cacheVMAddress >= region->subCacheVMAddress);
                assert(segment.cacheVMAddress < (region->subCacheVMAddress + region->subCacheVMSize));
                segment.cacheVMAddress = region->subCacheVMAddress;

                // The segment should have a 0 vmSize, and we'll reset to the region VMSize
                assert(segment.cacheVMSize.rawValue() == 0);
                segment.cacheVMSize = region->subCacheVMSize;

                // The segment should be somewhere in the segment file range.  Then we'll reset it
                // to the start of the range
                assert(segment.subCacheFileOffset >= region->subCacheFileOffset);
                assert(segment.subCacheFileOffset < (region->subCacheFileOffset + region->subCacheFileSize));
                segment.subCacheFileOffset = region->subCacheFileOffset;

                assert(segment.subCacheFileSize.rawValue() == 0);
                segment.subCacheFileSize = region->subCacheFileSize;
            }
        }

        return Error();
    });

    assert(!err.hasError());
}

void SharedCacheBuilder::setupSplitSegAdjustors()
{
    Timer::Scope timedScope(this->config, "setupSplitSegAdjustors time");

    Error err = parallel::forEach(this->cacheDylibs, ^(size_t index, CacheDylib& cacheDylib) {
        std::vector<MovedSegment> movedSegments;
        movedSegments.reserve(cacheDylib.segments.size());
        for ( DylibSegmentChunk& segment : cacheDylib.segments ) {
            MovedSegment movedSegment;
            // Input dylib data
            movedSegment.inputVMAddress = segment.inputVMAddress;
            movedSegment.inputVMSize    = segment.inputVMSize;

            // Cache dylib data
            movedSegment.cacheLocation   = segment.subCacheBuffer;
            movedSegment.cacheVMAddress  = segment.cacheVMAddress;
            movedSegment.cacheVMSize     = segment.cacheVMSize;
            movedSegment.cacheFileOffset = segment.subCacheFileOffset;
            movedSegment.cacheFileSize   = segment.subCacheFileSize;
            movedSegment.aslrTracker     = &segment.tracker;

            movedSegments.push_back(std::move(movedSegment));
        }

        std::unordered_map<MovedLinkedit::Kind, MovedLinkedit> movedLinkeditChunks;
        movedLinkeditChunks.reserve(cacheDylib.linkeditChunks.size());
        for ( const LinkeditDataChunk& chunk : cacheDylib.linkeditChunks ) {
            MovedLinkedit movedLinkedit;
            switch ( chunk.kind ) {
                case Chunk::Kind::linkeditSymbolNList:
                    movedLinkedit.kind = MovedLinkedit::Kind::symbolNList;
                    break;
                case Chunk::Kind::linkeditSymbolStrings:
                    movedLinkedit.kind = MovedLinkedit::Kind::symbolStrings;
                    break;
                case Chunk::Kind::linkeditIndirectSymbols:
                    movedLinkedit.kind = MovedLinkedit::Kind::indirectSymbols;
                    break;
                case Chunk::Kind::linkeditFunctionStarts:
                    movedLinkedit.kind = MovedLinkedit::Kind::functionStarts;
                    break;
                case Chunk::Kind::linkeditDataInCode:
                    movedLinkedit.kind = MovedLinkedit::Kind::dataInCode;
                    break;
                case Chunk::Kind::linkeditExportTrie:
                    movedLinkedit.kind = MovedLinkedit::Kind::exportTrie;
                    break;
                case Chunk::Kind::linkeditFunctionVariants:
                    movedLinkedit.kind = MovedLinkedit::Kind::functionVariants;
                    break;
               default:
                    assert(0);
                    break;
            }

            movedLinkedit.dataOffset                = chunk.subCacheFileOffset;
            movedLinkedit.dataSize                  = chunk.subCacheFileSize;
            movedLinkedit.cacheLocation             = chunk.subCacheBuffer;
            movedLinkeditChunks[movedLinkedit.kind] = std::move(movedLinkedit);
        }

        // Add the optimized nlist/symbol strings from the subCache
        assert(!movedLinkeditChunks.count(MovedLinkedit::Kind::symbolNList));
        assert(!movedLinkeditChunks.count(MovedLinkedit::Kind::symbolStrings));

        {
            MovedLinkedit movedLinkedit;
            movedLinkedit.kind                      = MovedLinkedit::Kind::symbolNList;
            movedLinkedit.dataOffset                = cacheDylib.optimizedSymbols.subCacheFileOffset;
            movedLinkedit.dataSize                  = cacheDylib.optimizedSymbols.subCacheFileSize;
            movedLinkedit.cacheLocation             = cacheDylib.optimizedSymbols.subCacheBuffer;
            movedLinkeditChunks[movedLinkedit.kind] = std::move(movedLinkedit);
        }

        {
            MovedLinkedit movedLinkedit;
            movedLinkedit.kind                      = MovedLinkedit::Kind::symbolStrings;
            movedLinkedit.dataOffset                = cacheDylib.subCacheSymbolStrings->subCacheFileOffset;
            movedLinkedit.dataSize                  = cacheDylib.subCacheSymbolStrings->subCacheFileSize;
            movedLinkedit.cacheLocation             = cacheDylib.subCacheSymbolStrings->subCacheBuffer;
            movedLinkeditChunks[movedLinkedit.kind] = std::move(movedLinkedit);
        }

        NListInfo nlistInfo;
        nlistInfo.globalsStartIndex = cacheDylib.optimizedSymbols.globalsStartIndex;
        nlistInfo.globalsCount      = cacheDylib.optimizedSymbols.globalsCount;
        nlistInfo.localsStartIndex  = cacheDylib.optimizedSymbols.localsStartIndex;
        nlistInfo.localsCount       = cacheDylib.optimizedSymbols.localsCount;
        nlistInfo.undefsStartIndex  = cacheDylib.optimizedSymbols.undefsStartIndex;
        nlistInfo.undefsCount       = cacheDylib.optimizedSymbols.undefsCount;

        cacheDylib.adjustor = std::make_unique<DylibSegmentsAdjustor>(std::move(movedSegments), std::move(movedLinkeditChunks), nlistInfo);

        return Error();
    });

    assert(!err.hasError());

    // Now that we have an adjustor, use it to adjust the bindTargets
    err = parallel::forEach(this->cacheDylibs, ^(size_t index, CacheDylib& cacheDylib) {
        for ( CacheDylib::BindTarget& bindTarget : cacheDylib.bindTargets ) {
            // Adjust the bind target.  We have a runtime offset for the target input dylib, but we need to know where that runtime Offset will
            // map to in the target cache dylib
            switch ( bindTarget.kind ) {
                case CacheDylib::BindTarget::Kind::absolute:
                    // Skip these.  They won't change due to shifting the input dylib in to the cache
                    break;
                case CacheDylib::BindTarget::Kind::inputImage: {
                    // Convert from an input dylib offset to the cache dylib offset
                    CacheDylib::BindTarget::InputImage inputImage = bindTarget.inputImage;
                    InputDylibVMAddress    targetInputVMAddr = inputImage.targetDylib->inputLoadAddress + inputImage.targetRuntimeOffset;
                    CacheVMAddress         targetCacheVMAddr = inputImage.targetDylib->adjustor->adjustVMAddr(targetInputVMAddr);

                    // Actually change the bindTarget to reflect the new type
                    bindTarget.kind = CacheDylib::BindTarget::Kind::cacheImage;
                    bindTarget.inputImage.~InputImage();
                    bindTarget.cacheImage = (CacheDylib::BindTarget::CacheImage) {
                        VMOffset(targetCacheVMAddr - inputImage.targetDylib->cacheLoadAddress),
                        inputImage.targetDylib, inputImage.isWeakDef,
                        inputImage.isFunctionVariant, inputImage.functionVariantTableIndex
                    };
                    break;
                }
                case CacheDylib::BindTarget::Kind::cacheImage:
                    return Error("Shouldn't see cacheImage fixups at this point");
            }
        }
        return Error();
    });

    assert(!err.hasError());
}

void SharedCacheBuilder::adjustObjCClasses()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return;

    Timer::Scope timedScope(this->config, "adjustObjCClasses time");

    // Classes were stored as input dylib VMAddr's.  Convert to cache dylib VMAddr's
    for ( auto& nameAndClassInfo : this->objcClassOptimizer.classes ) {
        CacheDylib* cacheDylib = this->objcOptimizer.objcDylibs[nameAndClassInfo.second.second];

        InputDylibVMAddress inputVMAddr(nameAndClassInfo.second.first);
        CacheVMAddress      cacheVMAddr = cacheDylib->adjustor->adjustVMAddr(inputVMAddr);

        nameAndClassInfo.second.first = cacheVMAddr.rawValue();
    }
}

void SharedCacheBuilder::adjustObjCProtocols()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return;

    Timer::Scope timedScope(this->config, "adjustObjCProtocols time");

    // Protocols were stored as input dylib VMAddr's.  Convert to cache dylib VMAddr's
    for ( auto& nameAndProtocolInfo : this->objcProtocolOptimizer.protocols ) {
        CacheDylib* cacheDylib = this->objcOptimizer.objcDylibs[nameAndProtocolInfo.second.second];

        InputDylibVMAddress inputVMAddr(nameAndProtocolInfo.second.first);
        CacheVMAddress      cacheVMAddr = cacheDylib->adjustor->adjustVMAddr(inputVMAddr);

        nameAndProtocolInfo.second.first = cacheVMAddr.rawValue();
    }
}

void SharedCacheBuilder::adjustObjCCategories()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return;

    Timer::Scope timedScope(this->config, "adjustObjCCategories time");

    // Categories were stored as input dylib VMAddr's.  Convert to cache dylib VMAddr's
    for ( auto& categoryInfo : this->objcCategoryOptimizer.categories ) {
        CacheDylib* cacheDylib =  this->objcOptimizer.objcDylibs[categoryInfo.dylibObjcIndex.value()];

        // category address
        if ( categoryInfo.vmAddress.has_value() ) {
            uint64_t inputAddr = categoryInfo.vmAddress.value().rawValue();
            InputDylibVMAddress inputVMAddr(inputAddr);
            CacheVMAddress cacheVMAddr = cacheDylib->adjustor->adjustVMAddr(inputVMAddr);
            categoryInfo.vmAddress = VMAddress(cacheVMAddr.rawValue());
        }

        // class address
        if ( categoryInfo.classVMAddress.has_value() ) {
            CacheDylib& classDylib = this->cacheDylibs[categoryInfo.classDylibIndex.value()];
            uint64_t inputAddr = categoryInfo.classVMAddress.value().rawValue();
            InputDylibVMAddress inputVMAddr(inputAddr);
            CacheVMAddress cacheVMAddr = classDylib.adjustor->adjustVMAddr(inputVMAddr);
            categoryInfo.classVMAddress = VMAddress(cacheVMAddr.rawValue());
        }

        // instance methods
        if ( categoryInfo.iMethodListVMAddress.has_value() ) {
            uint64_t inputAddr = categoryInfo.iMethodListVMAddress.value().rawValue();
            InputDylibVMAddress inputVMAddr(inputAddr);
            CacheVMAddress cacheVMAddr = cacheDylib->adjustor->adjustVMAddr(inputVMAddr);
            categoryInfo.iMethodListVMAddress = VMAddress(cacheVMAddr.rawValue());
        }

        // class methods
        if ( categoryInfo.cMethodListVMAddress.has_value() ) {
            uint64_t inputAddr = categoryInfo.cMethodListVMAddress.value().rawValue();
            InputDylibVMAddress inputVMAddr(inputAddr);
            CacheVMAddress cacheVMAddr = cacheDylib->adjustor->adjustVMAddr(inputVMAddr);
            categoryInfo.cMethodListVMAddress = VMAddress(cacheVMAddr.rawValue());
        }

        // protocols
        if ( categoryInfo.protocolListVMAddress.has_value() ) {
            uint64_t inputAddr = categoryInfo.protocolListVMAddress.value().rawValue();
            InputDylibVMAddress inputVMAddr(inputAddr);
            CacheVMAddress cacheVMAddr = cacheDylib->adjustor->adjustVMAddr(inputVMAddr);
            categoryInfo.protocolListVMAddress = VMAddress(cacheVMAddr.rawValue());
        }

        // instance properties
        if ( categoryInfo.iPropertyListVMAddress.has_value() ) {
            uint64_t inputAddr = categoryInfo.iPropertyListVMAddress.value().rawValue();
            InputDylibVMAddress inputVMAddr(inputAddr);
            CacheVMAddress cacheVMAddr = cacheDylib->adjustor->adjustVMAddr(inputVMAddr);
            categoryInfo.iPropertyListVMAddress = VMAddress(cacheVMAddr.rawValue());
        }

        // class properties
        if ( categoryInfo.cPropertyListVMAddress.has_value() ) {
            uint64_t inputAddr = categoryInfo.cPropertyListVMAddress.value().rawValue();
            InputDylibVMAddress inputVMAddr(inputAddr);
            CacheVMAddress cacheVMAddr = cacheDylib->adjustor->adjustVMAddr(inputVMAddr);
            categoryInfo.cPropertyListVMAddress = VMAddress(cacheVMAddr.rawValue());
        }
    }
}

Error SharedCacheBuilder::calculatePatchTableSize()
{
    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "calculatePatchTableSize time");
    
    PatchTableBuilder& builder = this->patchTableOptimizer.builder;
    Error err = builder.prepare(this->cacheDylibs, this->patchTableOptimizer.patchInfos);
    if ( err.hasError() )
        return err;

    uint64_t patchTableSize = builder.getPatchTableSize();

    auto* patchTableChunk = this->patchTableOptimizer.patchTableChunk;
    patchTableChunk->cacheVMSize = CacheVMSize(patchTableSize);
    patchTableChunk->subCacheFileSize = CacheFileSize(patchTableSize);

    if ( this->config.log.printStats ) {
        stats.add("  patch table: used %lld bytes\n", patchTableSize);
    }
    
    return Error();
}

Error SharedCacheBuilder::emitPatchTable()
{
    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "emitPatchTable time");

    // Skip this optimization on simulator until we've qualified it there
    __block PatchTableBuilder::PatchableClassesSet      patchableObjCClasses;
    __block PatchTableBuilder::PatchableSingletonsSet   patchableCFObj2;
    if ( !this->options.isSimulator() ) {
        for ( const CacheDylib& cacheDylib : this->cacheDylibs ) {
            __block objc_visitor::Visitor objcVisitor = makeInputDylibObjCVisitor(cacheDylib);
            objcVisitor.forEachClassAndMetaClass(^(const objc_visitor::Class& objcClass, bool& stopClass) {
                InputDylibVMAddress inputVMAddr(objcClass.getVMAddress().rawValue());
                patchableObjCClasses.insert(cacheDylib.adjustor->adjustVMAddr(inputVMAddr));
            });

            cacheDylib.cacheHdr->forEachSingletonPatch(^(uint64_t runtimeOffset) {
                patchableCFObj2.insert(cacheDylib.cacheLoadAddress + VMOffset(runtimeOffset));
            });
        }
    }

    const auto* patchTableChunk = this->patchTableOptimizer.patchTableChunk;
    uint8_t* buffer = patchTableChunk->subCacheBuffer;
    uint64_t bufferSize = patchTableChunk->subCacheFileSize.rawValue();
    uint64_t patchInfoAddr = patchTableChunk->cacheVMAddress.rawValue();

    PatchTableBuilder& builder = this->patchTableOptimizer.builder;
    if ( Error error = builder.build(this->cacheDylibs, this->patchTableOptimizer.patchInfos, patchableObjCClasses, patchableCFObj2, this->config.layout.cacheBaseAddress) )
        return error;
    if ( Error error = builder.write(buffer, bufferSize, patchInfoAddr); error.hasError() )
        return error;

    // We don't need the patchInfos, so clear it to save memory
    this->patchTableOptimizer.patchInfos.clear();

    return Error();
}

Error SharedCacheBuilder::emitPrewarmingData()
{
    // Skip everything if the JSON file is empty
    if ( this->options.prewarmingOptimizations.empty() )
        return Error::none();

    using json::Node;
    using json::NodeValueType;

    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "emitPrewarmingData time");

    __block Diagnostics diag;
    Node rootNode = json::readJSON(diag, this->options.prewarmingOptimizations.data(),
                                   this->options.prewarmingOptimizations.size(),
                                   false /* useJSON5 */);
    if ( diag.hasError() )
        return Error("%s", diag.errorMessageCStr());

    std::unordered_map<std::string_view, const CacheDylib*> dylibMap;
    for ( const CacheDylib& cacheDylib : cacheDylibs )
        dylibMap[cacheDylib.installName] = &cacheDylib;

    // Add install names too, just in case dylibs are moving
    dylibMap.insert(this->dylibAliases.begin(), this->dylibAliases.end());

    // Format is something like:
    // [
    //     {
    //         "install_name": "..."
    //         "locations": [
    //             {
    //                 "name": "symbol name",
    //                 "offset": 0
    //             }
    //         ]
    //     },
    // ...
    // ]
    if ( rootNode.type != NodeValueType::Array )
        return Error::none();

    std::vector<dyld_prewarming_entry> prewarmingEntries;

    const uint64_t PrewarmingPageSize = DYLD_CACHE_PREWARMING_DATA_PAGE_SIZE;
    const uint64_t PrewarmingPageMask = ~(PrewarmingPageSize - 1);

    // FIXME: Do this in parallel if needed, or even in CacheDylib when it goes parallel
    for ( const Node& fileNode : rootNode.array ) {
        // Find the install name and locations array
        auto installNameIt = fileNode.map.find("install_name");
        auto locationsIt = fileNode.map.find("locations");
        if ( (installNameIt == fileNode.map.end()) || (locationsIt == fileNode.map.end()) )
            continue;

        const Node& installNameNode = installNameIt->second;
        const Node& locationsNode = locationsIt->second;

        // Find the cache dylib for this install name
        const CacheDylib* cacheDylib = nullptr;
        if ( auto it = dylibMap.find(installNameNode.value); it != dylibMap.end() )
            cacheDylib = it->second;
        else
            continue;

        // Get the exports trie
        __block const uint8_t* trieStart = nullptr;
        __block size_t trieSize = 0;
        cacheDylib->inputMF->withFileLayout(diag, ^(const mach_o::Layout &layout) {
            if ( layout.linkedit.exportsTrie.hasValue() ) {
                trieStart = layout.linkedit.exportsTrie.buffer;
                trieSize  = layout.linkedit.exportsTrie.bufferSize;
            }
        });
        if ( diag.hasError() )
            return Error("%s", diag.errorMessageCStr());

        if ( trieStart == nullptr )
            continue;

        ExportsTrie exportsTrie(trieStart, trieSize);

        // Lazily make a map of local symbols if we need it
        __block std::unordered_map<std::string_view, uint64_t> localsMap;
        auto populateLocals = ^() {
            cacheDylib->inputMF->withFileLayout(diag, ^(const mach_o::Layout& layout) {
                mach_o::SymbolTable symbolTable(layout);

                symbolTable.forEachLocalSymbol(diag, ^(const char *symbolName, uint64_t n_value, uint8_t n_type,
                                                       uint8_t n_sect, uint16_t n_desc, bool& stop) {
                    if ( ((n_type & N_TYPE) == N_SECT) && ((n_type & N_STAB) == 0) ) {
                        localsMap[symbolName] = (n_value - cacheDylib->inputLoadAddress.rawValue());
                    }
                });
            });
        };

        // Walk all locations, looking them up in exports/locals
        for ( const Node& locationNode : locationsNode.array ) {
            auto nameIt = locationNode.map.find("name");
            auto offsetIt = locationNode.map.find("offset");
            if ( (nameIt == locationNode.map.end()) || (offsetIt == locationNode.map.end()) )
                continue;

            uint64_t offset = parseRequiredInt(diag, offsetIt->second);
            if ( diag.hasError() )
                return Error("%s", diag.errorMessageCStr());

            // Check for an export first, then a local
            uint64_t implOffset = 0;
            mach_o::Symbol symbol;
            if ( exportsTrie.hasExportedSymbol(nameIt->second.value.c_str(), symbol) ) {
                if ( !symbol.isRegular(implOffset) )
                    continue;
            } else {
                if ( localsMap.empty() ) {
                    populateLocals();
                    if ( diag.hasError() )
                        return Error("%s", diag.errorMessageCStr());
                }

                if ( auto localsIt = localsMap.find(nameIt->second.value); localsIt != localsMap.end() )
                    implOffset = localsIt->second;
            }

            InputDylibVMAddress inputVMAddr(cacheDylib->inputLoadAddress + VMOffset(implOffset));
            CacheVMAddress cacheVMAddr = cacheDylib->adjustor->adjustVMAddr(inputVMAddr);
            cacheVMAddr += VMOffset(offset);

            VMOffset cacheVMOffset = cacheVMAddr - this->config.layout.cacheBaseAddress;

            prewarmingEntries.push_back({ cacheVMOffset.rawValue() & PrewarmingPageMask, 1 });
        }
    }

    PrewarmingOptimizer& opt = this->prewarmingOptimizer;
    dyld_prewarming_header* header = (dyld_prewarming_header*)opt.prewarmingChunk->subCacheBuffer;
    const void* bufferEnd = opt.prewarmingChunk->subCacheBuffer + opt.prewarmingChunk->subCacheFileSize.rawValue();

    if ( prewarmingEntries.empty() ) {
        header->version = 1;
        header->count = 0;
        return Error::none();
    }

    // Sort by ascending VM addresses
    std::sort(prewarmingEntries.begin(), prewarmingEntries.end(),
              [](const dyld_prewarming_entry& a, const dyld_prewarming_entry& b) {
        return a.cacheVMOffset < b.cacheVMOffset;
    });

    // Combine adjacent entries
    std::vector<dyld_prewarming_entry> combinedEntries;
    combinedEntries.push_back(prewarmingEntries.front());
    for ( const dyld_prewarming_entry& entry : std::span(prewarmingEntries).subspan(1) ) {
        dyld_prewarming_entry& last = combinedEntries.back();
        if ( entry.cacheVMOffset == last.cacheVMOffset )
            continue;
        if ( entry.cacheVMOffset == (last.cacheVMOffset + PrewarmingPageSize) ) {
            ++last.numPages;
        } else {
            combinedEntries.push_back(entry);
        }
    }

    // write the results
    dyld_prewarming_entry* firstOutputEntry = &header->entries[0];
    dyld_prewarming_entry* lastOutputEntry = &header->entries[combinedEntries.size()];
    if ( lastOutputEntry > bufferEnd )
        return Error("overflow in prewarming optimizer (%p vs %p)", lastOutputEntry, bufferEnd);

    header->version = 1;
    header->count = (uint32_t)combinedEntries.size();
    memcpy(firstOutputEntry, combinedEntries.data(), sizeof(dyld_prewarming_entry) * header->count);

    return Error();
}

// dyld4 needs a fake "main.exe" to set up the state.
// On macOS this *has* to come from an actual executable, as choosing a zippered
// dylib may incorrectly lead to setting up the ProcessConfig as iOSMac.
// Simulators and ExclaveKit don't have executables yet so choose a dylib there
static const MachOFile* getFakeMainExecutable(const BuilderOptions& options,
                                              std::span<CacheDylib> cacheDylibs,
                                              std::span<InputFile*> executableFiles)
{
#if __PUREDARWIN__
    // PureDarwin caches hold no executables, libSystem stands in for the main image as on the simulator
    const bool useLibSystem = true;
#else
    const bool useLibSystem = options.isSimulator();
#endif
    if ( useLibSystem ) {
        std::string_view installName = "/usr/lib/libSystem.B.dylib";
        for ( const CacheDylib& cacheDylib : cacheDylibs ) {
            if ( cacheDylib.installName == installName ) {
                assert(cacheDylib.cacheMF != nullptr);
                return cacheDylib.cacheMF;
            }
        }
    } else if (options.isExclaveKit() ) {
        std::string_view installName = "/System/ExclaveKit/usr/lib/libSystem.dylib";
        for ( const CacheDylib& cacheDylib : cacheDylibs ) {
            if ( cacheDylib.installName == installName ) {
                assert(cacheDylib.cacheMF != nullptr);
                return cacheDylib.cacheMF;
            }
        }
    } else {
        const char* binPath = "/usr/bin/";
        if ( options.platform == Platform::driverKit )
            binPath = "/System/Library/DriverExtensions/";
        for ( const InputFile* exeFile : executableFiles ) {
            if ( startsWith(exeFile->path, binPath) )
                return exeFile->mf;
        }
    }
    return nullptr;
}

struct LayoutBuilder
{
    LayoutBuilder(std::span<CacheDylib> cacheDylibs, std::span<InputFile*> executableFiles);
    ~LayoutBuilder()                    = default;
    LayoutBuilder(const LayoutBuilder&) = delete;
    LayoutBuilder(LayoutBuilder&&)      = delete;
    LayoutBuilder& operator=(const LayoutBuilder&) = delete;
    LayoutBuilder& operator=(LayoutBuilder&&) = delete;

    const mach_o::Layout& getCacheDylibLayout(uint32_t index) const;
    const mach_o::Layout& getExecutableLayout(uint32_t index) const;

private:
    std::vector<std::vector<mach_o::SegmentLayout>> dylibSegmentLayout;
    std::vector<mach_o::LinkeditLayout>             dylibLinkeditLayout;
    std::vector<mach_o::Layout>                     dylibLayouts;
    std::vector<std::vector<mach_o::SegmentLayout>> executableSegmentLayout;
    std::vector<mach_o::LinkeditLayout>             executableLinkeditLayout;
    std::vector<mach_o::Layout>                     executableLayouts;
};

LayoutBuilder::LayoutBuilder(std::span<CacheDylib> cacheDylibs, std::span<InputFile*> executableFiles)
{
    if ( !cacheDylibs.empty() ) {
        // Get the segment layout
        this->dylibSegmentLayout.reserve(cacheDylibs.size());
        for ( const CacheDylib& cacheDylib : cacheDylibs ) {
            __block std::vector<mach_o::SegmentLayout> segments;
            segments.reserve(cacheDylib.segments.size());
            for ( const DylibSegmentChunk& dylibSegment : cacheDylib.segments ) {
                mach_o::SegmentLayout segment;
                segment.vmAddr      = dylibSegment.cacheVMAddress.rawValue();
                segment.vmSize      = dylibSegment.cacheVMSize.rawValue();
                segment.fileOffset  = dylibSegment.subCacheFileOffset.rawValue();
                segment.fileSize    = dylibSegment.subCacheFileSize.rawValue();
                segment.buffer      = dylibSegment.subCacheBuffer;

                segment.kind        = mach_o::SegmentLayout::Kind::unknown;
                if ( dylibSegment.segmentName == "__TEXT" ) {
                    segment.kind    = mach_o::SegmentLayout::Kind::text;
                } else if ( dylibSegment.segmentName == "__LINKEDIT" ) {
                    segment.kind    = mach_o::SegmentLayout::Kind::linkedit;
                }

                segments.push_back(segment);
            }

            // The cache segments don't have the permissions.  Get that from the load commands
            cacheDylib.cacheHdr->forEachSegment(^(const Header::SegmentInfo& info, bool& stop) {
                segments[info.segmentIndex].protections = info.initProt;
            });
            this->dylibSegmentLayout.push_back(std::move(segments));
        }

        // Get the linkedit layout
        this->dylibLinkeditLayout.reserve(cacheDylibs.size());
        for ( const CacheDylib& cacheDylib : cacheDylibs ) {
            mach_o::LinkeditLayout linkeditLayout;
            for ( const auto& kindAndLinkdit : cacheDylib.adjustor->movedLinkedit ) {
                switch ( kindAndLinkdit.first ) {
                    case MovedLinkedit::Kind::symbolNList:
                    case MovedLinkedit::Kind::symbolStrings:
                    case MovedLinkedit::Kind::indirectSymbols:
                        // We probably don't need these in the Loader, as the export trie should
                        // have everything we need.  Skip for now
                        break;
                    case MovedLinkedit::Kind::functionStarts:
                    case MovedLinkedit::Kind::dataInCode:
                        // We don't need these in the Loader's.  Skip it
                        break;
                    case MovedLinkedit::Kind::exportTrie:
                        linkeditLayout.exportsTrie.buffer      = kindAndLinkdit.second.cacheLocation;
                        linkeditLayout.exportsTrie.bufferSize  = (uint32_t)kindAndLinkdit.second.dataSize.rawValue();
                        linkeditLayout.exportsTrie.entryCount  = 0; // Not needed here
                        linkeditLayout.exportsTrie.hasLinkedit = true;
                        break;
                    case MovedLinkedit::Kind::functionVariants:
                        linkeditLayout.functionVariants.buffer      = kindAndLinkdit.second.cacheLocation;
                        linkeditLayout.functionVariants.bufferSize  = (uint32_t)kindAndLinkdit.second.dataSize.rawValue();
                        linkeditLayout.functionVariants.hasLinkedit = true;
                        break;
                    case MovedLinkedit::Kind::numKinds:
                        // This should never happen
                        assert(false);
                        break;
                }
            }
            this->dylibLinkeditLayout.push_back(std::move(linkeditLayout));
        }

        // Get the rest of the layout
        this->dylibLayouts.reserve(cacheDylibs.size());
        for ( uint32_t dylibIndex = 0; dylibIndex != cacheDylibs.size(); ++dylibIndex ) {
            const CacheDylib&                   cacheDylib = cacheDylibs[dylibIndex];
            std::vector<mach_o::SegmentLayout>& segments   = dylibSegmentLayout[dylibIndex];

            mach_o::Layout layout(cacheDylib.cacheMF, segments, dylibLinkeditLayout[dylibIndex]);
            this->dylibLayouts.push_back(layout);
        }
    }

    if ( !executableFiles.empty() ) {
        // Get the segment layout
        this->executableSegmentLayout.reserve(executableFiles.size());
        for ( const InputFile* executableFile : executableFiles ) {
            __block std::vector<mach_o::SegmentLayout> segments;
            ((const Header*)executableFile->mf)->forEachSegment(^(const Header::SegmentInfo& info, bool& stop) {
                // Note file layout here, not VM layout
                uint8_t*              segmentBuffer = (uint8_t*)executableFile->mf + info.fileOffset;
                mach_o::SegmentLayout segment;
                segment.vmAddr      = info.vmaddr;
                segment.vmSize      = info.vmsize;
                segment.fileOffset  = info.fileOffset;
                segment.fileSize    = info.fileSize;
                segment.buffer      = segmentBuffer;
                segment.protections = info.initProt;

                segment.kind        = mach_o::SegmentLayout::Kind::unknown;
                if ( info.segmentName == "__TEXT" ) {
                    segment.kind    = mach_o::SegmentLayout::Kind::text;
                } else if ( info.segmentName == "__LINKEDIT" ) {
                    segment.kind    = mach_o::SegmentLayout::Kind::linkedit;
                }

                segments.push_back(segment);
            });
            this->executableSegmentLayout.push_back(std::move(segments));
        }

        // Get the linkedit layout
        this->executableLinkeditLayout.reserve(executableFiles.size());
        for ( const InputFile* executableFile : executableFiles ) {
            __block mach_o::LinkeditLayout linkeditLayout;

            Diagnostics diag;
            executableFile->mf->withFileLayout(diag, ^(const mach_o::Layout &layout) {
                linkeditLayout = layout.linkedit;
            });
            diag.assertNoError();

            this->executableLinkeditLayout.push_back(std::move(linkeditLayout));
        }

        // Get the rest of the layout
        this->executableLayouts.reserve(executableFiles.size());
        for ( uint32_t executableIndex = 0; executableIndex != executableFiles.size(); ++executableIndex ) {
            const InputFile*                          executableFile = executableFiles[executableIndex];
            std::vector<mach_o::SegmentLayout>&       segments       = executableSegmentLayout[executableIndex];

            mach_o::Layout layout(executableFile->mf, segments, executableLinkeditLayout[executableIndex]);
            this->executableLayouts.push_back(layout);
        }
    }
}

const mach_o::Layout& LayoutBuilder::getCacheDylibLayout(uint32_t index) const
{
    return this->dylibLayouts[index];
}

const mach_o::Layout& LayoutBuilder::getExecutableLayout(uint32_t index) const
{
    return this->executableLayouts[index];
}

static Error buildDylibJITLoaders(const BuilderOptions&                 builderOptions,
                                  const dyld3::closure::FileSystem&     fileSystem,
                                  dyld4::RuntimeState&                  state,
                                  std::span<CacheDylib>                 cacheDylibs,
                                  std::span<cache_builder::FileAlias>   aliases,
                                  std::vector<JustInTimeLoader*>&       jitLoaders)
{
    __block std::unordered_map<std::string_view, JustInTimeLoader*> loadersMap;
    __block std::unordered_map<std::string_view, uint32_t> loadersIndexMap;

    // make one pass to build the map so we can detect unzippered twins
    for ( const CacheDylib& cacheDylib : cacheDylibs )
        loadersIndexMap[cacheDylib.installName] = cacheDylib.cacheIndex;

    LayoutBuilder layoutBuilder(cacheDylibs, {});

    for ( uint32_t dylibIndex = 0; dylibIndex != cacheDylibs.size(); ++dylibIndex ) {
        const CacheDylib&     cacheDylib = cacheDylibs[dylibIndex];
        const mach_o::Layout& layout     = layoutBuilder.getCacheDylibLayout(dylibIndex);

        //printf("mh=%p, %s\n", mh, installName);
        bool     catalystTwin = false;
        uint32_t macTwinIndex = 0;
        if ( startsWith(cacheDylib.installName, "/System/iOSSupport/") ) {
            auto it = loadersIndexMap.find(cacheDylib.installName.substr(18));
            if ( it != loadersIndexMap.end() ) {
                catalystTwin = true;
                macTwinIndex = it->second;
            }
        }
        // inode and mtime are only valid if dylibs will remain on disk, ie, the simulator cache builder case
        bool              fileIDValid = !builderOptions.dylibsRemovedFromDisk;
        dyld4::FileID     fileID(cacheDylib.inputFile->inode, 0, cacheDylib.inputFile->mtime, fileIDValid);
        JustInTimeLoader* jitLoader        = JustInTimeLoader::makeJustInTimeLoaderDyldCache(state, cacheDylib.cacheMF, cacheDylib.installName.data(), cacheDylib.cacheIndex, fileID, catalystTwin, macTwinIndex, &layout);
        loadersMap[cacheDylib.installName] = jitLoader;
        jitLoaders.push_back(jitLoader);
    }
    for ( const cache_builder::FileAlias& alias : aliases ) {
        JustInTimeLoader* a = loadersMap[alias.aliasPath];
        JustInTimeLoader* r = loadersMap[alias.realPath];
        if ( a != nullptr )
            loadersMap[alias.realPath] = a;
        else if ( r != nullptr ) {
            loadersMap[alias.aliasPath] = r;
        }
    }

    Loader::LoadOptions::Finder loaderFinder = ^(Diagnostics& loadDiag, Platform, const char* loadPath, const dyld4::Loader::LoadOptions& options) {
        auto pos = loadersMap.find(loadPath);
        if ( pos != loadersMap.end() ) {
            return (const Loader*)pos->second;
        }

        // Handle symlinks containing relative paths.  Unfortunately the only way to do this right now is with the fake file system
        char buffer[PATH_MAX];
        if ( fileSystem.getRealPath(loadPath, buffer) ) {
            pos = loadersMap.find(buffer);
            if ( pos != loadersMap.end() ) {
                return (const Loader*)pos->second;
            }
        }

        if ( !options.canBeMissing )
            loadDiag.error("dependent dylib '%s' not found", loadPath);
        return (const Loader*)nullptr;
    };

    Loader::LoadOptions options;
    options.staticLinkage = true;
    options.launching     = true;
    options.canBeDylib    = true;
    options.finder        = loaderFinder;
    for ( const Loader* ldr : state.loaded ) {
        Diagnostics loadDiag;
        ((Loader*)ldr)->loadDependents(loadDiag, state, options);
        if ( loadDiag.hasError() ) {
            return Error("%s, loading dependents of %s", loadDiag.errorMessageCStr(), ldr->path(state));
        }
    }

    return Error();
}

// Returns true if the cache should be considered like a development one for building loaders
// Currently all caches are "development", as we don't know if we'll boot a universal cache as
// customer or development, so have to build for the lowest common denominator
static bool isDevelopmentSharedCache(const BuilderOptions& options)
{
    // This is pointless, but just in case we ever added a customer kind again, lets use
    // switch coverage
    switch ( options.kind ) {
        case cache_builder::CacheKind::development:
        case cache_builder::CacheKind::universal:
            return true;
    }
}

Error SharedCacheBuilder::emitCacheDylibsPrebuiltLoaders()
{
    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "emitCacheDylibsPrebuiltLoaders time");

    const MachOFile* mainExecutable = getFakeMainExecutable(this->options, this->cacheDylibs,
                                                            this->exeInputFiles);
    if ( !mainExecutable )
        return Error("Could not find a main executable for building cache loaders");

    const LayoutBuilder  layoutBuilder(cacheDylibs, { });
    STACK_ALLOCATOR(processConfigAlloc, 0);
    __block dyld4::Vector<ProcessConfig::DyldCache::CacheDylib> processConfigDylibs(processConfigAlloc);

    for ( uint32_t dylibIndex = 0; dylibIndex != this->cacheDylibs.size(); ++dylibIndex ) {
        const CacheDylib&     cacheDylib = this->cacheDylibs[dylibIndex];
        const mach_o::Layout& layout     = layoutBuilder.getCacheDylibLayout(dylibIndex);

        uint64_t inode = 0;
        uint64_t mtime = 0;
        if ( !this->options.dylibsRemovedFromDisk ) {
            inode = cacheDylib.inputFile->inode;
            mtime = cacheDylib.inputFile->mtime;
        }

        ProcessConfig::DyldCache::CacheDylib dylib;
        dylib.mf     = cacheDylib.cacheMF;
        dylib.inode  = inode;
        dylib.mTime  = mtime;
        dylib.layout = &layout;
        processConfigDylibs.push_back(dylib);
    }

    // build PrebuiltLoaderSet of all dylibs in cache
    STACK_ALLOCATOR(alloc, 0);
    KernelArgs         kernArgs(mainExecutable, { "test.exe" }, {}, {});
    SyscallDelegate    osDelegate;
    ProcessConfig      processConfig(&kernArgs, osDelegate, alloc);
    RuntimeLocks       locks;
    RuntimeState       state(processConfig, locks, alloc);

    // FIXME: This is terrible and needs to be a real reset method
    processConfig.dyldCache.cacheBuilderDylibs = &processConfigDylibs;
    processConfig.dyldCache.dylibsExpectedOnDisk = !this->options.dylibsRemovedFromDisk;
    processConfig.dyldCache.development = isDevelopmentSharedCache(this->options);
    processConfig.dyldCache.patchTable = PatchTable(this->patchTableOptimizer.patchTableChunk->subCacheBuffer,
                                                    this->patchTableOptimizer.patchTableChunk->cacheVMAddress.rawValue());

    // build JITLoaders for all dylibs in cache
    std::vector<JustInTimeLoader*> jitLoaders;
    Error error = buildDylibJITLoaders(this->options, this->fileSystem, state,
                                       this->cacheDylibs, this->inputAliases, jitLoaders);
    if ( error.hasError() )
        return error;

    // now make a PrebuiltLoaderSet from all the JustInTimeLoaders for all the dylibs in the shared cache
    STACK_ALLOC_ARRAY(const Loader*, allDylibs, state.loaded.size());
    for ( const Loader* ldr : state.loaded )
        allDylibs.push_back(ldr);
    Diagnostics diag;
    auto*    cachedDylibsLoaderSet = dyld4::PrebuiltLoaderSet::makeDyldCachePrebuiltLoaders(diag, state, allDylibs);
    if ( diag.hasError() )
        return Error("Could not build dylib loaders because: %s", diag.errorMessageCStr());
    uint64_t prebuiltLoaderSetSize = cachedDylibsLoaderSet->size();

    const PrebuiltLoaderChunk* loaderChunk = this->prebuiltLoaderBuilder.cacheDylibsLoaderChunk;

    // check for fit
    uint64_t bufferSize = loaderChunk->subCacheFileSize.rawValue();

    if ( this->config.log.printStats ) {
        stats.add("  dyld4 dylib Loader's : used %lld out of %lld bytes of buffer\n", prebuiltLoaderSetSize, bufferSize);
    }

    if ( prebuiltLoaderSetSize > bufferSize ) {
        return Error("cache buffer too small to hold dylibs PrebuiltLoaderSet (prebuiltLoaderSet size=%lluKB, buffer size=%lldMB)",
                                           prebuiltLoaderSetSize / 1024, bufferSize / 1024 / 1024);
    }

    // copy the PrebuiltLoaderSet for dylibs into the cache
    ::memcpy(loaderChunk->subCacheBuffer, cachedDylibsLoaderSet, prebuiltLoaderSetSize);
    cachedDylibsLoaderSet->deallocate();

    this->prebuiltLoaderBuilder.cachedDylibsLoaderSet = (const dyld4::PrebuiltLoaderSet*)loaderChunk->subCacheBuffer;

    return Error();
}

// Finds the protocol class in libobjc, or returns an error if its not found.
// If found, sets the VMAddr and (if needed) PMD outputs.
static Error findProtocolClass(const BuilderConfig& config,
                               const std::vector<CacheDylib*>& objcDylibs,
                               VMAddress& protocolClassVMAddr, MachOFile::PointerMetaData& protocolClassPMD)
{
    for ( CacheDylib* cacheDylib : objcDylibs ) {
        if ( cacheDylib->installName.ends_with("/usr/lib/libobjc.A.dylib" )) {
            __block InputDylibVMAddress inputOptPtrsVMAddress;
            __block uint64_t            sectionSize = 0;
            __block bool                found       = false;
            cacheDylib->inputHdr->forEachSection(^(const Header::SectionInfo& sectInfo, bool& stop) {
                if ( !sectInfo.segmentName.starts_with("__DATA") && !sectInfo.segmentName.starts_with("__AUTH") )
                    return;
                if ( sectInfo.sectionName != "__objc_opt_ptrs" )
                    return;

                inputOptPtrsVMAddress = InputDylibVMAddress(sectInfo.address);
                sectionSize           = sectInfo.size;

                found = true;
                stop  = true;
            });

            if ( !found ) {
                return Error("libobjc's pointer list section missing (metadata not optimized)");
            }

            // Note the section looks like this.  We don't really need a struct for now as its so simple:
            // List of offsets in libobjc that the shared cache optimization needs to use.
            // template <typename T>
            // struct objc_opt_pointerlist_tt {
            //     T protocolClass;
            // };
            // typedef struct objc_opt_pointerlist_tt<uintptr_t> objc_opt_pointerlist_t;
            if ( sectionSize < cacheDylib->inputHdr->pointerSize() ) {
                return Error("libobjc's pointer list section is too small (metadata not optimized)");
            }

            CacheVMAddress cacheOptPtrsVMAddr = cacheDylib->adjustor->adjustVMAddr(inputOptPtrsVMAddress);

            objc_visitor::Visitor objcVisitor = cacheDylib->makeCacheObjCVisitor(config, nullptr, nullptr, nullptr);

            metadata_visitor::ResolvedValue protocolClassValue = objcVisitor.getValueFor(VMAddress(cacheOptPtrsVMAddr.rawValue()));
            protocolClassVMAddr                           = objcVisitor.resolveRebase(protocolClassValue).vmAddress();

            if ( config.layout.hasAuthRegion ) {
                // The protocol fixup isn't a chained fixup as its in a cache dylib.  Instead its the caches
                // own format
                uint16_t    authDiversity  = 0;
                bool        authIsAddr     = false;
                uint8_t     authKey        = 0;
                bool isAuth = Fixup::Cache64::hasAuthData(protocolClassValue.value(), authDiversity, authIsAddr, authKey);
                if ( !isAuth )
                    return Error("libobjc's protocol wasn't authenticated");

                protocolClassPMD.diversity          = authDiversity;
                protocolClassPMD.high8              = 0;
                protocolClassPMD.authenticated      = 1;
                protocolClassPMD.key                = authKey;
                protocolClassPMD.usesAddrDiversity  = authIsAddr;
            }
            return Error();
        }
    }

    return Error("Could not find libobjc");
}

Error SharedCacheBuilder::emitExecutablePrebuiltLoaders()
{
    if ( this->exeInputFiles.empty() )
        return Error();

    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "emitExecutablePrebuiltLoaders time");

    const bool log         = false;

    auto* cachedDylibsLoaderSet = this->prebuiltLoaderBuilder.cachedDylibsLoaderSet;
    assert(cachedDylibsLoaderSet != nullptr);

    // We need to find the Protocol class from libojc
    VMOffset objcProtocolClassCacheOffset;
    if ( !this->objcOptimizer.objcDylibs.empty() ) {
        VMAddress                  protocolClassVMAddr;
        MachOFile::PointerMetaData protocolClassPMD;
        Error error = findProtocolClass(this->config, this->objcOptimizer.objcDylibs, protocolClassVMAddr, protocolClassPMD);
        if ( error.hasError() )
            return error;

        VMAddress cacheBaseAddress(this->config.layout.cacheBaseAddress.rawValue());
        objcProtocolClassCacheOffset = protocolClassVMAddr - cacheBaseAddress;
    }

    const LayoutBuilder  layoutBuilder(cacheDylibs, this->exeInputFiles);
    const LayoutBuilder* layoutBuilderPtr = &layoutBuilder;
    STACK_ALLOCATOR(processConfigAlloc, 0);
    dyld4::Vector<ProcessConfig::DyldCache::CacheDylib> processConfigDylibsOwner(processConfigAlloc);
    auto& processConfigDylibs = processConfigDylibsOwner;

    for ( uint32_t dylibIndex = 0; dylibIndex != this->cacheDylibs.size(); ++dylibIndex ) {
        const CacheDylib&     cacheDylib = this->cacheDylibs[dylibIndex];
        const mach_o::Layout& layout     = layoutBuilder.getCacheDylibLayout(dylibIndex);

        uint64_t inode = 0;
        uint64_t mtime = 0;
        if ( !this->options.dylibsRemovedFromDisk ) {
            inode = cacheDylib.inputFile->inode;
            mtime = cacheDylib.inputFile->mtime;
        }

        ProcessConfig::DyldCache::CacheDylib dylib;
        dylib.mf     = cacheDylib.cacheMF;
        dylib.inode  = inode;
        dylib.mTime  = mtime;
        dylib.layout = &layout;
        processConfigDylibs.push_back(dylib);
    }

    // Add on-disk dylibs which might be linked by apps we are building executable closures for
    SyscallDelegate::PathToMapping otherMappingOwner;
    auto& otherMapping = otherMappingOwner;
    for ( const InputFile* inputFile : this->nonCacheDylibInputFiles ) {
        if ( log ) {
            fprintf(stderr, "more other: %s\n", inputFile->path.c_str());
        }

        // Assume last segment file size is the overall file size
        __block uint32_t fileSize = 0;
        ((const Header*)inputFile->mf)->forEachSegment(^(const Header::SegmentInfo& info, bool& stop) {
            fileSize = std::max(fileSize, info.fileOffset + info.fileSize);
        });
        otherMapping[inputFile->path] = { inputFile->mf, fileSize };
    }

    std::vector<const dyld4::PrebuiltLoaderSet*> executableLoadersOwner;
    auto& executableLoaders = executableLoadersOwner;
    executableLoaders.resize(this->exeInputFiles.size());

    // Clean up the sets once they go out of scope.  We use a complicated struct here just in case we hit an error path
    struct ScopedDeleter
    {
        ScopedDeleter(std::vector<const dyld4::PrebuiltLoaderSet*>& loaderSets) : loaderSets(loaderSets) { }
        ~ScopedDeleter() {
            for ( const auto* loaderSet : loaderSets ) {
                if ( loaderSet != nullptr )
                    loaderSet->deallocate();
            }
        }
        std::vector<const dyld4::PrebuiltLoaderSet*>& loaderSets;
    };

    ScopedDeleter deleter(executableLoaders);
    Error err = parallel::forEach(this->exeInputFiles, ^(size_t index, InputFile*& exeFile) {
        const mach_o::Layout& exeLayout = layoutBuilderPtr->getExecutableLayout((uint32_t)index);

        if ( log ) {
            printf("osExecutable: %s\n", exeFile->path.c_str());
        }

        const MachOFile* mainMF = exeFile->mf;
        KernelArgs       kernArgs(mainMF, { "test.exe" }, {}, {});
        SyscallDelegate  osDelegate;
        osDelegate._mappedOtherDylibs = otherMapping;
        osDelegate._gradedArchs       = &this->options.gradedArchs;
        //osDelegate._dyldCache           = dyldCache;
        STACK_ALLOCATOR(alloc, 0);
        ProcessConfig      processConfig(&kernArgs, osDelegate, alloc);
        RuntimeLocks       locks;
        RuntimeState       state(processConfig, locks, alloc);
        RuntimeState*      statePtr = &state;
        Diagnostics        launchDiag;

        processConfig.reset(mainMF, exeFile->path.c_str(), exeFile->size, nullptr);
        state.resetCachedDylibsArrays(cachedDylibsLoaderSet);

        // FIXME: This is terrible and needs to be a real reset method
        processConfig.dyldCache.cacheBuilderDylibs = &processConfigDylibs;
        processConfig.dyldCache.dylibsExpectedOnDisk = !this->options.dylibsRemovedFromDisk;
        processConfig.dyldCache.development = isDevelopmentSharedCache(this->options);

        // Disable objc optimizations from EK shared cache
#if __PUREDARWIN__
        bool emitObjcOpts = false; // as for ExclaveKit, PureDarwin's libobjc reads no cache tables
#else
        bool emitObjcOpts = !this->options.platform.isExclaveKit();
#endif
        if ( !this->objcOptimizer.objcDylibs.empty() && emitObjcOpts ) {
            processConfig.dyldCache.objcClassHashTable = (const objc::ClassHashTable*)this->objcClassOptimizer.classHashTableChunk->subCacheBuffer;
            processConfig.dyldCache.objcSelectorHashTable = (const objc::SelectorHashTable*)this->objcSelectorOptimizer.selectorHashTableChunk->subCacheBuffer;
            processConfig.dyldCache.objcProtocolHashTable = (const objc::ProtocolHashTable*)this->objcProtocolOptimizer.protocolHashTableChunk->subCacheBuffer;
            processConfig.dyldCache.objcHeaderInfoRO = (const objc::HeaderInfoRO*)this->objcOptimizer.headerInfoReadOnlyChunk->subCacheBuffer;
            processConfig.dyldCache.objcHeaderInfoRW = (const objc::HeaderInfoRW*)this->objcOptimizer.headerInfoReadWriteChunk->subCacheBuffer;
            processConfig.dyldCache.objcHeaderInfoROUnslidVMAddr = this->objcOptimizer.headerInfoReadOnlyChunk->cacheVMAddress.rawValue();
            processConfig.dyldCache.objcProtocolClassCacheOffset = objcProtocolClassCacheOffset.rawValue();
            processConfig.dyldCache.unslidLoadAddress = config.layout.cacheBaseAddress.rawValue();
        }

        // check if main executable is valid mach-o
        if ( mach_o::Error lerr = state.config.process.mainExecutableHdr->valid(state.config.process.mainExecutableSliceSize) ) {
            fprintf(stderr, "warning: can't build PrebuiltLoaderSet for '%s': %s\n", exeFile->path.c_str(), lerr.message());
            return Error();
        }

        Loader::LoadOptions::Finder loaderFinder = ^(Diagnostics& diag, Platform plat, const char* loadPath, const dyld4::Loader::LoadOptions& loadOptions) {
            // when building macOS cache, there may be some incorrect catalyst paths
            if ( (plat == Platform::macCatalyst) && (strncmp(loadPath, "/System/iOSSupport/", 19) != 0) ) {
                char altPath[PATH_MAX];
                strlcpy(altPath, "/System/iOSSupport", PATH_MAX);
                strlcat(altPath, loadPath, PATH_MAX);
                if ( const dyld4::PrebuiltLoader* ldr = cachedDylibsLoaderSet->findLoader(*statePtr, altPath) )
                    return (const Loader*)ldr;
            }

            // check if path is a dylib in the dyld cache, then use its PrebuiltLoader
            if ( const dyld4::PrebuiltLoader* ldr = cachedDylibsLoaderSet->findLoader(*statePtr, loadPath) )
                return (const Loader*)ldr;

            // call through to getLoader() which will expand @paths
            const Loader* ldr = Loader::getLoader(diag, *statePtr, loadPath, loadOptions);
            return (const Loader*)ldr;
        };

        if ( Loader* mainLoader = JustInTimeLoader::makeLaunchLoader(launchDiag, state, mainMF, exeFile->path.c_str(), &exeLayout) ) {
            __block dyld4::MissingPaths missingPaths;
            auto                        missingLogger = ^(const char* mustBeMissingPath) {
                missingPaths.addPath(mustBeMissingPath);
            };
            Loader::LoadChain   loadChainMain { nullptr, mainLoader };
            Loader::LoadOptions loadOptions;
            loadOptions.staticLinkage       = true;
            loadOptions.launching           = true;
            loadOptions.canBeDylib          = true;
            loadOptions.rpathStack          = &loadChainMain;
            loadOptions.finder              = loaderFinder;
            loadOptions.pathNotFoundHandler = missingLogger;
            mainLoader->loadDependents(launchDiag, state, loadOptions);
            if ( launchDiag.hasError() ) {
                //fprintf(stderr, "warning: can't build PrebuiltLoader for '%s': %s\n", exeFile->path.c_str(), launchDiag.errorMessageCStr());
                if ( log )
                    printf("skip  %s\n", exeFile->path.c_str());
                // FIXME: Propagate errors
                return Error();
            }

            // Set dylibs to be fixedUp before we partition delay init, as it uses this state
            for ( const Loader* ldr : state.loaded ) {
                if ( const PrebuiltLoader* prebuiltLdr = ldr->isPrebuiltLoader() )
                    prebuiltLdr->setFixedUp(state);
            }

            // split off delay loaded dylibs into delayLoaded vector
            // We have to do this before making the PrebuiltLoaderSet as objc in the closure needs
            // to know which shared cache dylibs are delay or not.
            STACK_ALLOC_ARRAY(const Loader*, loadersTemp, state.loaded.size());
            for (const Loader* ldr : state.loaded)
                loadersTemp.push_back(ldr);
            std::span<const Loader*> allLoaders(&loadersTemp[0], (size_t)loadersTemp.count());
            std::span<const Loader*> topLoaders = allLoaders.subspan(0, 1);
            state.partitionDelayLoads(allLoaders, topLoaders);

            state.setMainLoader(mainLoader);
            const dyld4::PrebuiltLoaderSet* prebuiltAppSet = dyld4::PrebuiltLoaderSet::makeLaunchSet(launchDiag, state, missingPaths);
            if ( launchDiag.hasError() ) {
                //fprintf(stderr, "warning: can't build PrebuiltLoaderSet for '%s': %s\n", exeFile->path.c_str(), launchDiag.errorMessageCStr());
                if ( log )
                    printf("skip  %s\n", exeFile->path.c_str());

                // FIXME: Propagate errors
                return Error();
            }
            if ( prebuiltAppSet != nullptr ) {
                executableLoaders[index] = prebuiltAppSet;
                if ( log )
                    printf("%5lu %s\n", prebuiltAppSet->size(), exeFile->path.c_str());
                //state.setProcessPrebuiltLoaderSet(prebuiltAppSet);
                //prebuiltAppSet->print(state, stderr);
            }
        }
        else {
            fprintf(stderr, "warning: can't build PrebuiltLoaderSet for '%s': %s\n", exeFile->path.c_str(), launchDiag.errorMessageCStr());
        }

        return Error();
    });

    const PrebuiltLoaderChunk* loaderChunk = this->prebuiltLoaderBuilder.executablesLoaderChunk;
    const uint64_t loaderBufferSize = loaderChunk->subCacheFileSize.rawValue();

    assert(!err.hasError());
    std::map<std::string_view, const dyld4::PrebuiltLoaderSet*> prebuiltsMap;
    uint64_t prebuiltsSpace = 0;
    uint64_t requiredPrebuiltsSpace = 0;
    for ( uint64_t i = 0; i != this->exeInputFiles.size(); ++i ) {
        const InputFile*                exeFile   = this->exeInputFiles[i];
        const dyld4::PrebuiltLoaderSet* loaderSet = executableLoaders[i];
        if ( loaderSet == nullptr )
            continue;

        uint64_t requiredSpace = alignTo(loaderSet->size(), alignof(dyld4::PrebuiltLoaderSet));
        requiredPrebuiltsSpace += requiredSpace;
        if ( (prebuiltsSpace + requiredSpace) > loaderBufferSize ) {
            // skip this loader if it doesn't fit
            this->warning("cache buffer too small to hold executable PrebuiltLoaderSet '%s' (size=%lldKB)",
                          exeFile->path.c_str(), requiredSpace / 1024);
            continue;
        }

        prebuiltsMap[exeFile->path.c_str()] = loaderSet;
        prebuiltsSpace += requiredSpace;
    }

    if ( requiredPrebuiltsSpace != prebuiltsSpace ) {
        this->warning("cache buffer too small to hold executable PrebuiltLoaderSet (prebuiltLoaderSet size=%lluKB, buffer size=%lldKB)",
                      requiredPrebuiltsSpace / 1024, loaderBufferSize / 1024);
    }

    if ( this->config.log.printStats ) {
        stats.add("  dyld4 executable Loader's : used %lld out of %lld bytes of buffer\n", prebuiltsSpace, loaderBufferSize);
    }

    // copy all PrebuiltLoaderSets into cache

    uint8_t* poolBase = loaderChunk->subCacheBuffer;
    __block std::vector<DylibIndexTrie::Entry> trieEntrys;
    uint32_t                                   currentPoolOffset = 0;
    for ( const auto& entry : prebuiltsMap ) {
        const dyld4::PrebuiltLoaderSet* pbls = entry.second;
        // FIXME: Use a string_view if we change Trie to accept it
        std::string path = entry.first.data();
        trieEntrys.push_back(DylibIndexTrie::Entry(path, DylibIndex(currentPoolOffset)));

        // Add cdHashes to the trie so that we can look up by cdHash at runtime
        // Assumes that cdHash strings at runtime use lowercase a-f digits
        const dyld4::PrebuiltLoader* mainPbl = pbls->atIndex(0);
        mainPbl->withCDHash(^(const uint8_t* cdHash) {
            std::string cdHashStr = "/cdhash/";
            cdHashStr.reserve(24);
            for ( int i = 0; i < 20; ++i ) {
                uint8_t byte    = cdHash[i];
                uint8_t nibbleL = byte & 0x0F;
                uint8_t nibbleH = byte >> 4;
                if ( nibbleH < 10 )
                    cdHashStr += '0' + nibbleH;
                else
                    cdHashStr += 'a' + (nibbleH - 10);
                if ( nibbleL < 10 )
                    cdHashStr += '0' + nibbleL;
                else
                    cdHashStr += 'a' + (nibbleL - 10);
            }
            trieEntrys.push_back(DylibIndexTrie::Entry(cdHashStr, DylibIndex(currentPoolOffset)));
        });

        size_t size = pbls->size();
        ::memcpy(poolBase + currentPoolOffset, pbls, size);
        currentPoolOffset += alignTo(size, alignof(dyld4::PrebuiltLoaderSet));
    }

    const CacheTrieChunk* trieChunk = this->prebuiltLoaderBuilder.executableTrieChunk;

    // build trie of indexes into closures list
    DylibIndexTrie       programTrie(trieEntrys);
    std::vector<uint8_t> trieBytes;
    programTrie.emit(trieBytes);
    while ( (trieBytes.size() % 8) != 0 )
        trieBytes.push_back(0);

    uint64_t trieBufferSize = trieChunk->subCacheFileSize.rawValue();
    if ( trieBytes.size() > trieBufferSize ) {
        return Error("cache buffer too small to hold executable trie (trie size=%lldKB, buffer size=%lldKB)",
                     (uint64_t)trieBytes.size() / 1024, trieBufferSize / 1024);
    }

    ::memcpy(trieChunk->subCacheBuffer, &trieBytes[0], trieBytes.size());

    return Error();
}

void SharedCacheBuilder::emitSymbolTable()
{
    Timer::Scope timedScope(this->config, "emitSymbolTable time");

    for ( SubCache& subCache : this->subCaches ) {
        if ( subCache.symbolStringsOptimizer.symbolStringsChunk == nullptr )
            continue;

        uint8_t* buffer = subCache.symbolStringsOptimizer.symbolStringsChunk->subCacheBuffer;

        for ( const auto& stringAndPos : subCache.symbolStringsOptimizer.stringMap ) {
            const std::string_view& str = stringAndPos.first;
            const uint32_t bufferOffset = stringAndPos.second;

            memcpy(buffer + bufferOffset, str.data(), str.size());
        }
    }
}

void SharedCacheBuilder::emitUnmappedLocalSymbols()
{
    if ( this->options.localSymbolsMode != LocalSymbolsMode::unmap )
        return;

    Timer::Scope timedScope(this->config, "emitUnmappedLocalSymbols time");

    auto& optimizer = this->unmappedSymbolsOptimizer;

    const uint32_t entriesOffset = sizeof(dyld_cache_local_symbols_info);
    const uint32_t entriesCount  = (uint32_t)optimizer.symbolInfos.size();
    const uint32_t nlistOffset   = (uint32_t)(optimizer.symbolNlistChunk.subCacheFileOffset.rawValue() - optimizer.unmappedSymbolsChunk.subCacheFileOffset.rawValue());
    const uint32_t nlistCount    = (uint32_t)std::max(optimizer.symbolNlistChunk.nlist32.size(), optimizer.symbolNlistChunk.nlist64.size());
    const uint32_t stringsSize   = (uint32_t)optimizer.symbolStringsChunk.subCacheFileSize.rawValue();
    const uint32_t stringsOffset = (uint32_t)(optimizer.symbolStringsChunk.subCacheFileOffset.rawValue() - optimizer.unmappedSymbolsChunk.subCacheFileOffset.rawValue());

    // Emit the header and symbol info
    {
        dyld_cache_local_symbols_info* infoHeader = (dyld_cache_local_symbols_info*)optimizer.unmappedSymbolsChunk.subCacheBuffer;
        // fill in header info
        infoHeader->nlistOffset       = nlistOffset;
        infoHeader->nlistCount        = nlistCount;
        infoHeader->stringsOffset     = stringsOffset;
        infoHeader->stringsSize       = stringsSize;
        infoHeader->entriesOffset     = entriesOffset;
        infoHeader->entriesCount      = entriesCount;

        // copy info for each dylib
        dyld_cache_local_symbols_entry_64* entries = (dyld_cache_local_symbols_entry_64*)(((uint8_t*)infoHeader)+entriesOffset);
        for (uint32_t i = 0; i < entriesCount; ++i) {
            entries[i].dylibOffset        = (this->cacheDylibs[i].cacheLoadAddress - this->config.layout.cacheBaseAddress).rawValue();
            entries[i].nlistStartIndex    = optimizer.symbolInfos[i].nlistStartIndex;
            entries[i].nlistCount         = optimizer.symbolInfos[i].nlistCount;
        }
    }

    // Emit nlists
    if ( this->config.layout.is64 ) {
        memcpy(optimizer.symbolNlistChunk.subCacheBuffer, optimizer.symbolNlistChunk.nlist64.data(), optimizer.symbolNlistChunk.subCacheFileSize.rawValue());
    } else {
        memcpy(optimizer.symbolNlistChunk.subCacheBuffer, optimizer.symbolNlistChunk.nlist32.data(), optimizer.symbolNlistChunk.subCacheFileSize.rawValue());
    }

    // Emit strings
    {
        uint8_t* buffer = optimizer.symbolStringsChunk.subCacheBuffer;

        for ( const auto& stringAndPos : optimizer.stringMap ) {
            const std::string_view& str = stringAndPos.first;
            const uint32_t bufferOffset = stringAndPos.second;

            memcpy(buffer + bufferOffset, str.data(), str.size());
        }
    }
}

void SharedCacheBuilder::emitObjCSelectorStrings()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return;

    Timer::Scope timedScope(this->config, "emitObjCSelectorStrings time");

    // Find the subCache with the strings
    for ( SubCache& subCache : this->subCaches ) {
        if ( !subCache.objcSelectorStrings )
            continue;

        uint8_t* const pos = subCache.objcSelectorStrings->subCacheBuffer;
        for ( const objc::ObjCString& stringAndOffset : this->objcSelectorOptimizer.selectorsArray ) {
            const std::string_view& str = stringAndOffset.first;
            memcpy(pos + stringAndOffset.second, str.data(), str.size());
        }
    }
}

void SharedCacheBuilder::emitObjCClassNameStrings()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return;

    Timer::Scope timedScope(this->config, "emitObjCClassNameStrings time");

    // Find the subCache with the strings
    for ( SubCache& subCache : this->subCaches ) {
        if ( !subCache.objcClassNameStrings )
            continue;

        uint8_t* const pos = subCache.objcClassNameStrings->subCacheBuffer;
        for ( const objc::ObjCString& stringAndOffset : this->objcClassOptimizer.namesArray ) {
            const std::string_view& str = stringAndOffset.first;
            memcpy(pos + stringAndOffset.second, str.data(), str.size());
        }
    }
}

void SharedCacheBuilder::emitObjCProtocolNameStrings()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return;

    Timer::Scope timedScope(this->config, "emitObjCProtocolNameStrings time");

    // Find the subCache with the strings
    for ( SubCache& subCache : this->subCaches ) {
        if ( !subCache.objcProtocolNameStrings )
            continue;

        uint8_t* const pos = subCache.objcProtocolNameStrings->subCacheBuffer;
        for ( const objc::ObjCString& stringAndOffset : this->objcProtocolOptimizer.namesArray ) {
            const std::string_view& str = stringAndOffset.first;
            memcpy(pos + stringAndOffset.second, str.data(), str.size());
        }
    }
}

void SharedCacheBuilder::emitObjCSwiftDemangledNameStrings()
{
    Timer::Scope timedScope(this->config, "emitObjCSwiftDemangledNameStrings time");

    // Find the subCache with the strings
    for ( SubCache& subCache : this->subCaches ) {
        if ( !subCache.objcSwiftDemangledNameStrings )
            continue;

        uint8_t* pos = subCache.objcSwiftDemangledNameStrings->subCacheBuffer;
        for ( const std::string& str : this->objcProtocolOptimizer.swiftDemangledNames ) {
            memcpy(pos, str.data(), str.size());
            pos += str.size() + 1;
        }
    }
}

void SharedCacheBuilder::emitObjCHashTables()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return;

    Timer::Scope timedScope(this->config, "emitObjCHashTables time");

    Diagnostics diag;

    // Find the subCache with the hash tables
    cache_builder::ObjCSelectorHashTableChunk* selectorsHashTable  = nullptr;
    cache_builder::ObjCClassHashTableChunk*    classesHashTable    = nullptr;
    cache_builder::ObjCProtocolHashTableChunk* protocolsHashTable  = nullptr;
    for ( SubCache& subCache : this->subCaches ) {
        if ( subCache.objcSelectorsHashTable ) {
            assert(selectorsHashTable == nullptr);
            selectorsHashTable = subCache.objcSelectorsHashTable.get();
        }
        if ( subCache.objcClassesHashTable ) {
            assert(classesHashTable == nullptr);
            classesHashTable = subCache.objcClassesHashTable.get();
        }
        if ( subCache.objcProtocolsHashTable ) {
            assert(protocolsHashTable == nullptr);
            protocolsHashTable = subCache.objcProtocolsHashTable.get();
        }
    }

    assert(selectorsHashTable != nullptr);
    assert(classesHashTable != nullptr);
    assert(protocolsHashTable != nullptr);

    // Emit the selectors hash table
    {
        Timer::Scope innerTimedScope(this->config, "emitObjCHashTables (selectors) time");

        objc::SelectorHashTable* selopt = new (selectorsHashTable->subCacheBuffer) objc::SelectorHashTable;
        selopt->write(diag, this->objcSelectorOptimizer.selectorStringsChunk->cacheVMAddress.rawValue(),
                      this->objcSelectorOptimizer.selectorHashTableChunk->cacheVMAddress.rawValue(),
                      selectorsHashTable->subCacheFileSize.rawValue(), this->objcSelectorOptimizer.selectorsArray);

        assert(!diag.hasError());
    }

    // Emit the classes hash table
    {
        Timer::Scope innerTimedScope(this->config, "emitObjCHashTables (classes) time");

        objc::ClassHashTable* classopt = new (classesHashTable->subCacheBuffer) objc::ClassHashTable;
        classopt->write(diag, this->objcClassOptimizer.classNameStringsChunk->cacheVMAddress.rawValue(),
                        this->objcClassOptimizer.classHashTableChunk->cacheVMAddress.rawValue(),
                        this->config.layout.cacheBaseAddress.rawValue(), classesHashTable->subCacheFileSize.rawValue(),
                        this->objcClassOptimizer.namesArray, this->objcClassOptimizer.classes);

        assert(!diag.hasError());
    }

    // Emit the protocols hash table
    {
        Timer::Scope innerTimedScope(this->config, "emitObjCHashTables (protocols) time");

        objc::protocol_map       protocolMap;
        objc::ProtocolHashTable* protocolopt = new (protocolsHashTable->subCacheBuffer) objc::ProtocolHashTable;
        protocolopt->write(diag, this->objcProtocolOptimizer.protocolNameStringsChunk->cacheVMAddress.rawValue(),
                           this->objcProtocolOptimizer.protocolHashTableChunk->cacheVMAddress.rawValue(),
                           this->config.layout.cacheBaseAddress.rawValue(), protocolsHashTable->subCacheFileSize.rawValue(),
                           this->objcProtocolOptimizer.namesArray, this->objcProtocolOptimizer.protocols);

        assert(!diag.hasError());
    }
}

// The given value is in the section.  Returns the VM address of that location
static CacheVMAddress getVMAddressInSection(const Chunk& section, const void* value)
{
    assert(value >= section.subCacheBuffer);
    assert(value < (section.subCacheBuffer + section.subCacheFileSize.rawValue()));

    uint64_t offsetInSection = (uint64_t)value - (uint64_t)section.subCacheBuffer;
    return section.cacheVMAddress + VMOffset(offsetInSection);
}

void SharedCacheBuilder::emitObjCHeaderInfo()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return;

    Timer::Scope timedScope(this->config, "emitObjCHeaderInfo time");

    // We need the prebuilt loaders from the cache dylibs as they contain SectionLocations.
    auto* cachedDylibsLoaderSet = this->prebuiltLoaderBuilder.cachedDylibsLoaderSet;
    assert(cachedDylibsLoaderSet != nullptr);

    // Emit header info RO
    auto* readOnlyList    = (ObjCOptimizer::header_info_ro_list_t*)this->objcOptimizer.headerInfoReadOnlyChunk->subCacheBuffer;
    readOnlyList->count   = (uint32_t)this->objcOptimizer.objcDylibs.size();
    readOnlyList->entsize = this->config.layout.is64 ? sizeof(ObjCOptimizer::header_info_ro_64_t) : sizeof(ObjCOptimizer::header_info_ro_32_t);

    // We're also going to populate the objc image info array with the image infos we have here
    auto* imageInfoArray   = (objc::objc_image_info*)this->objcOptimizer.imageInfoChunk->subCacheBuffer;
    CacheVMAddress cacheImageInfoBaseAddress = this->objcOptimizer.imageInfoChunk->cacheVMAddress;
    assert(this->objcOptimizer.imageInfoChunk->subCacheFileSize.rawValue() == (readOnlyList->count * sizeof(objc::objc_image_info)));

    for ( uint32_t i = 0; i != readOnlyList->count; ++i ) {
        CacheDylib& cacheDylib = *this->objcOptimizer.objcDylibs[i];

        const uint64_t dyldCategoriesOptimizedFlag = (1 << 0);
        const uint64_t optimizedByDyldFlag         = (1 << 3);

        // We want the headerinfo_ro_t to point to the imageInfo in the contiguous buffer
        // not the imageinfo in the original dylib
        // Note: We only have standard (8-byte) image infos in the array right now.  We'll ignore
        // the array for any elements which use a different sized image info.
        __block CacheVMAddress cacheImageInfoAddress = cacheImageInfoBaseAddress + VMOffset((uint64_t)i * sizeof(objc::objc_image_info));

        __block uint8_t*        cacheImageInfoBuffer = nullptr;
        cacheDylib.forEachCacheSection(^(std::string_view segmentName, std::string_view sectionName,
                                         uint8_t* sectionBuffer, CacheVMAddress sectionVMAddr,
                                         CacheVMSize sectionVMSize, bool& stop) {
            if ( !segmentName.starts_with("__DATA") )
                return;
            if ( sectionName != "__objc_imageinfo" )
                return;

            if ( sectionVMSize.rawValue() != sizeof(objc::objc_image_info) ) {
                // Skip the optimized array and use this element directly
                cacheImageInfoAddress = sectionVMAddr;
            }

            cacheImageInfoBuffer = sectionBuffer;
            stop = true;
        });

        assert(cacheImageInfoBuffer != nullptr);

        void*          arrayElement     = &readOnlyList->arrayBase[0] + (i * readOnlyList->entsize);
        CacheVMAddress machHeaderVMAddr = cacheDylib.cacheLoadAddress;

        // Get the PrebuiltLoader* for this cache dylib
        const PrebuiltLoader* ldr = cachedDylibsLoaderSet->atIndex(cacheDylib.cacheIndex);
        //assert(ldr->path(state) == cacheDylib.installName); // can't do assert because state is not passed to this method

        CacheVMAddress ldrVMAddr = getVMAddressInSection(*this->prebuiltLoaderBuilder.cacheDylibsLoaderChunk, ldr);

        if ( this->config.layout.is64 ) {
            ObjCOptimizer::header_info_ro_64_t* element = (ObjCOptimizer::header_info_ro_64_t*)arrayElement;

            // mhdr_offset
            CacheVMAddress headerOffsetVMAddr = getVMAddressInSection(*this->objcOptimizer.headerInfoReadOnlyChunk, &element->mhdr_offset);
            int64_t       headerOffset       = machHeaderVMAddr.rawValue() - headerOffsetVMAddr.rawValue();
            element->mhdr_offset             = headerOffset;
            // Check for truncation
            assert(element->mhdr_offset == headerOffset);

            // info_offset
            CacheVMAddress infoOffsetVMAddr = getVMAddressInSection(*this->objcOptimizer.headerInfoReadOnlyChunk, &element->info_offset);
            int64_t       infoOffset       = cacheImageInfoAddress.rawValue() - infoOffsetVMAddr.rawValue();
            element->info_offset           = infoOffset;
            // Check for truncation
            assert(element->info_offset == infoOffset);

            // metadata_offset
            CacheVMAddress metadataOffsetVMAddr = getVMAddressInSection(*this->objcOptimizer.headerInfoReadOnlyChunk, &element->metadata_offset);
            int64_t metadataOffset         = ldrVMAddr.rawValue() - metadataOffsetVMAddr.rawValue();
            element->metadata_offset       = metadataOffset;
            // Check for truncation
            assert(element->metadata_offset == metadataOffset);
        }
        else {
            ObjCOptimizer::header_info_ro_32_t* element = (ObjCOptimizer::header_info_ro_32_t*)arrayElement;

            // mhdr_offset
            CacheVMAddress headerOffsetVMAddr = getVMAddressInSection(*this->objcOptimizer.headerInfoReadOnlyChunk, &element->mhdr_offset);
            int64_t       headerOffset       = machHeaderVMAddr.rawValue() - headerOffsetVMAddr.rawValue();
            element->mhdr_offset             = (int32_t)headerOffset;
            // Check for truncation
            assert(element->mhdr_offset == headerOffset);

            // info_offset
            CacheVMAddress infoOffsetVMAddr = getVMAddressInSection(*this->objcOptimizer.headerInfoReadOnlyChunk, &element->info_offset);
            int64_t       infoOffset       = cacheImageInfoAddress.rawValue() - infoOffsetVMAddr.rawValue();
            element->info_offset           = (int32_t)infoOffset;
            // Check for truncation
            assert(element->info_offset == infoOffset);

            // metadata_offset
            CacheVMAddress metadataOffsetVMAddr = getVMAddressInSection(*this->objcOptimizer.headerInfoReadOnlyChunk, &element->metadata_offset);
            int64_t       metadataOffset   = ldrVMAddr.rawValue() - metadataOffsetVMAddr.rawValue();
            element->metadata_offset       = (int32_t)metadataOffset;
            // Check for truncation
            assert(element->metadata_offset == metadataOffset);
        }

        // Set the dylib to be optimized, which lets it use this header info
        objc::objc_image_info* info = (objc::objc_image_info*)cacheImageInfoBuffer;
        info->flags |= optimizedByDyldFlag;
        if ( this->objcCategoryOptimizer.preAttachedDylibs.contains(i) ) {
            if ( !this->objcCategoryOptimizer.excludedDylibs.contains(i) )
                info->flags |= dyldCategoriesOptimizedFlag;
        }

        // Also copy in to the contiguous space
        memcpy(&imageInfoArray[i], info, sizeof(objc::objc_image_info));
    }

    // Emit header info RW
    auto* readWriteList    = (ObjCOptimizer::header_info_rw_list_t*)this->objcOptimizer.headerInfoReadWriteChunk->subCacheBuffer;
    readWriteList->count   = (uint32_t)this->objcOptimizer.objcDylibs.size();
    readWriteList->entsize = this->config.layout.is64 ? sizeof(ObjCOptimizer::header_info_rw_64_t) : sizeof(ObjCOptimizer::header_info_rw_32_t);

    for ( uint32_t i = 0; i != readWriteList->count; ++i ) {
        void* arrayElement = &readWriteList->arrayBase[0] + (i * readWriteList->entsize);
        if ( this->config.layout.is64 ) {
            bzero(arrayElement, sizeof(ObjCOptimizer::header_info_rw_64_t));
        }
        else {
            bzero(arrayElement, sizeof(ObjCOptimizer::header_info_rw_32_t));
        }
    }
}

void SharedCacheBuilder::emitObjCOptsHeader()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return;

    Timer::Scope timedScope(this->config, "emitObjCOptsHeader time");

    CacheVMAddress cacheBaseAddress = this->config.layout.cacheBaseAddress;

    auto* headerChunk = this->objcOptimizer.optsHeaderChunk;

    uint32_t headerFlags = 0;
    switch ( this->options.kind ) {
        case CacheKind::development:
            break;
        case CacheKind::universal:
            headerFlags |= objc_opt::IsProduction;
            break;
    }
    if ( !this->objcOptimizer.foundMissingWeakSuperclass )
        headerFlags |= objc_opt::NoMissingWeakSuperclasses;
    headerFlags |= objc_opt::LargeSharedCache;

    assert(headerChunk->subCacheFileSize.rawValue() == sizeof(ObjCOptimizationHeader));
    ObjCOptimizationHeader* header                  = (ObjCOptimizationHeader*)headerChunk->subCacheBuffer;
    header->version                                 = 1;
    header->flags                                   = headerFlags;
    header->headerInfoROCacheOffset                 = 0;
    header->headerInfoRWCacheOffset                 = 0;
    header->selectorHashTableCacheOffset            = 0;
    header->classHashTableCacheOffset               = 0;
    header->protocolHashTableCacheOffset            = 0;
    header->relativeMethodSelectorBaseAddressOffset = 0;

    // TODO: Do we need to check if these sections have content?
    header->headerInfoROCacheOffset                 = (this->objcOptimizer.headerInfoReadOnlyChunk->cacheVMAddress - cacheBaseAddress).rawValue();
    header->headerInfoRWCacheOffset                 = (this->objcOptimizer.headerInfoReadWriteChunk->cacheVMAddress - cacheBaseAddress).rawValue();
    header->selectorHashTableCacheOffset            = (this->objcSelectorOptimizer.selectorHashTableChunk->cacheVMAddress - cacheBaseAddress).rawValue();
    header->classHashTableCacheOffset               = (this->objcClassOptimizer.classHashTableChunk->cacheVMAddress - cacheBaseAddress).rawValue();
    header->protocolHashTableCacheOffset            = (this->objcProtocolOptimizer.protocolHashTableChunk->cacheVMAddress - cacheBaseAddress).rawValue();
    header->relativeMethodSelectorBaseAddressOffset = (this->objcSelectorOptimizer.selectorStringsChunk->cacheVMAddress - cacheBaseAddress).rawValue();

    // Also fill in the fields in the objc section.
    // FIXME: Remove this once libobjc and lldb can use SPI or the above shared cache struct
    for ( CacheDylib& cacheDylib : this->cacheDylibs ) {
        if ( cacheDylib.installName != "/usr/lib/libobjc.A.dylib" )
            continue;

        cacheDylib.cacheHdr->forEachSection(^(const Header::SegmentInfo &segInfo, const Header::SectionInfo &sectInfo, bool &stop) {
            if ( sectInfo.segmentName != "__TEXT" )
                return;
            if ( sectInfo.sectionName != "__objc_opt_ro" )
                return;

            // Find the buffer for the section
            stop = true;

            const DylibSegmentChunk& segment = cacheDylib.segments[sectInfo.segIndex];

            VMAddress sectionVMAddr(sectInfo.address);
            VMAddress segmentVMAddr(segInfo.vmaddr);
            VMOffset sectionOffsetInSegment = sectionVMAddr - segmentVMAddr;
            uint8_t* sectionBuffer = segment.subCacheBuffer + sectionOffsetInSegment.rawValue();

            // All fields in the old header are offsets from the header.  This is how much to
            // shift them by
            uint64_t headerCacheOffset = sectInfo.address - this->config.layout.cacheBaseAddress.rawValue();

            // Found the section, now write the content
            objc_opt::objc_opt_t* libROHeader = (objc_opt::objc_opt_t *)sectionBuffer;
            libROHeader->flags                                   = header->flags;
            libROHeader->selopt_offset                           = (uint32_t)(header->selectorHashTableCacheOffset - headerCacheOffset);
            libROHeader->unused_clsopt_offset                    = 0;
            libROHeader->unused_protocolopt_offset               = 0;
            libROHeader->headeropt_ro_offset                     = (uint32_t)(header->headerInfoROCacheOffset - headerCacheOffset);
            libROHeader->headeropt_rw_offset                     = (uint32_t)(header->headerInfoRWCacheOffset - headerCacheOffset);
            libROHeader->unused_protocolopt2_offset              = 0;
            libROHeader->largeSharedCachesClassOffset            = (uint32_t)(header->classHashTableCacheOffset - headerCacheOffset);
            libROHeader->largeSharedCachesProtocolOffset         = (uint32_t)(header->protocolHashTableCacheOffset - headerCacheOffset);
            libROHeader->relativeMethodSelectorBaseAddressOffset = (header->relativeMethodSelectorBaseAddressOffset - headerCacheOffset);
        });
    }
}

// FIXME: If we delete CacheVMAddress then we don't need a template
template <typename VMAddrType>
static void updateFixupRebaseTarget(const BuilderConfig& config,
                                    MachOFile::ChainedFixupPointerOnDisk* ref, uint16_t chainedPointerFormat,
                                    VMAddrType newVMAddress, VMAddrType cacheBaseAddress)
{
    VMOffset cacheVMOffset = newVMAddress - cacheBaseAddress;

    if ( (chainedPointerFormat == DYLD_CHAINED_PTR_ARM64E_USERLAND) || (chainedPointerFormat == DYLD_CHAINED_PTR_ARM64E_USERLAND24) ) {
        assert(!ref->arm64e.rebase.auth);
        ref->arm64e.rebase.target = cacheVMOffset.rawValue();
        assert(ref->arm64e.rebase.target == cacheVMOffset.rawValue());
    }
    else if ( chainedPointerFormat == DYLD_CHAINED_PTR_64_OFFSET ) {
        ref->generic64.rebase.target = cacheVMOffset.rawValue();
        assert(ref->generic64.rebase.target == cacheVMOffset.rawValue());
    }
    else if ( !config.layout.is64 ) {
        // 32-bit cache dylibs don't have enough bits for the chain, so we use raw VMAddr's instead
        assert(chainedPointerFormat == 0);

        ref->raw32 = (uint32_t)newVMAddress.rawValue();
    }
    else {
        assert(0);
    }
}

void SharedCacheBuilder::optimizeTLVs()
{
    // driverkit does not support thread-locals, all other platforms do
    if ( options.platform == Platform::driverKit )
        return;

    Stats        stats(this->config);
    Timer::Scope timedScope(this->config, "optimizeTLVs time");

    typedef CacheDylib::BindTargetAndName BindTargetAndName;
    typedef CacheDylib::SearchMode SearchMode;

    __block Diagnostics diag;

    //
    // Find libpthread to find the available pthread key range
    // Find libdyld to make the thunks point to tlv_get_addr
    //
    const CacheDylib* pthreadDylib = nullptr;
    const CacheDylib* libdyldDylib = nullptr;
    for ( const CacheDylib& cacheDylib : this->cacheDylibs ) {
        if ( cacheDylib.installName.ends_with("/libsystem_pthread.dylib") )
            pthreadDylib = &cacheDylib;
        else if ( cacheDylib.installName.ends_with("/libdyld.dylib") )
            libdyldDylib = &cacheDylib;
    }

    if ( (pthreadDylib == nullptr) || (libdyldDylib == nullptr) ) {
        this->warning("Could not find libpthread or libdyld (TLVs not optimized)");
        return;
    }

    // Find _tlv_get_addr function in libdyld.dylib
    const Image& libdyldImg = *libdyldDylib->inputImage;

    Symbol tlvBootstrapSymbol;
    if ( !libdyldImg.hasExportsTrie() || !libdyldImg.exportsTrie().hasExportedSymbol("__tlv_bootstrap", tlvBootstrapSymbol) ) {
        this->warning("Could not find '_tlv_get_addr' in libdyld");
        return;
    }
    // NOTE:  magic here:
    // To cleanly error of if TLVs are not set up, the on-disk thunks bind to _tlv_bootstrap, which aborts in invoked.
    // The thunks when setup are changed to point to _tlv_get_addr, which is not an exported symbol.  Therefore
    // the cache builder has no way to find it. The fix/hack is that _tlv_bootstrap and _tlv_get_addr are written
    // in assembly and always 8 bytes apart.
    CacheVMAddress getAddrVMAddr(libdyldDylib->cacheLoadAddress.rawValue() + tlvBootstrapSymbol.implOffset() + 8);

    // We read the value for this symbol to know the first key we can allocate for TLVs
    // We then have to stop optimizing if and when we reach "end", that's the
    // maximum number of keys allocated to us by libpthread.
    // Keys have to lie within [start, end] (closed range)
    // As of Sydney, there are 80 keys available with 35 used (47 on Rome)

    auto getSymbol = ^(const char* symbolName) {
        std::optional<BindTargetAndName> symbol = pthreadDylib->hasExportedSymbol(diag, symbolName, SearchMode::onlySelf);
        if ( !symbol.has_value() ) {
            this->warning("libpthread's TSD optimization symbols missing (TLVs not optimized)");
            return (const void*)nullptr;
        }

        // hasExportedSymbol() returns the address in the input image.  Convert to cache addresses
        if ( symbol->first.kind == CacheDylib::BindTarget::Kind::inputImage ) {
            const CacheDylib::BindTarget::InputImage& inputImage = symbol->first.inputImage;
            CacheVMAddress vmAddr = inputImage.targetDylib->cacheLoadAddress + inputImage.targetRuntimeOffset;
            for ( const DylibSegmentChunk& segment : inputImage.targetDylib->segments ) {
                CacheVMAddress segmentStartAddr = segment.cacheVMAddress;
                CacheVMAddress segmentEndAddr = segmentStartAddr + segment.cacheVMSize;
                if ( (vmAddr >= segmentStartAddr) && (vmAddr < segmentEndAddr) ) {
                    VMOffset offsetInSegment = vmAddr - segmentStartAddr;
                    return (const void*)(segment.subCacheBuffer + offsetInSegment.rawValue());
                }
            }
            this->warning("libpthread's TSD optimization symbol is not in cache dylib (TLVs not optimized)");
            return (const void*)nullptr;
        } else {
            this->warning("libpthread's TSD optimization symbol is wrong kind (TLVs not optimized)");
            return (const void*)nullptr;
        }
    };

    const uint32_t* firstKey = (const uint32_t*)getSymbol("__pthread_tsd_shared_cache_first");
    const uint32_t* lastKey = (const uint32_t*)getSymbol("__pthread_tsd_shared_cache_last");
    if ( (firstKey == nullptr) || (lastKey == nullptr) ) {
        // We should have emitted a warning in getSymbol().
        return;
    }

    // Closed range.
    const uint32_t availableKeyCount = *lastKey - *firstKey + 1;

    __block uint32_t tlvCount = 0;

    for ( CacheDylib& cacheDylib : this->cacheDylibs ) {
        if (tlvCount > availableKeyCount) {
            return;
        }

        if ( !cacheDylib.cacheHdr->hasThreadLocalVariables() )
            continue;

        // Get the next available key (one key per dylib)
        int key = *firstKey + tlvCount++;

        if ( tlvCount > availableKeyCount ) {
            // See above, we have to stop optimizing when we have used
            // all the keys libpthread has set aside for us.
            // The enumeration happens in cache order, so in theory
            // we optimize the dylibs which are in most processes first.
            // Any dylibs that we drop here are supposed not to have a
            // significant memory impact.
            this->warning("Out of available shared cache keys, stopping TLV optimization");
            return;
        }

        // find initial content for all thread locals in this dylib
        __block bool        initialContentNonZero = false;
        __block uint64_t    initialContentAddr    = 0;
        __block size_t      initialContentSize    = 0;
        cacheDylib.cacheHdr->forEachSection(^(const Header::SectionInfo& sectInfo, bool& stop) {
            switch ( sectInfo.flags & SECTION_TYPE ) {
                case S_THREAD_LOCAL_REGULAR:
                    initialContentNonZero = true;
                    [[clang::fallthrough]];
                case S_THREAD_LOCAL_ZEROFILL:
                    if ( initialContentSize == 0 ) {
                        // first of N contiguous TLV template sections, record as if this was only section
                        initialContentAddr = sectInfo.address;
                        initialContentSize = sectInfo.size;
                    }
                    else {
                        // non-first of N contiguous TLV template sections, accumlate values
                        initialContentSize = sectInfo.address + sectInfo.size - initialContentAddr;
                    }
                    break;
            }
        });

        cacheDylib.cacheHdr->forEachSection(^(const Header::SegmentInfo &segInfo, const Header::SectionInfo& sectInfo, bool& stop) {
            if ( (sectInfo.flags & SECTION_TYPE) != S_THREAD_LOCAL_VARIABLES )
                return;

            DylibSegmentChunk& segment = cacheDylib.segments[sectInfo.segIndex];

            VMAddress sectionVMAddr(sectInfo.address);
            VMAddress segmentVMAddr(segInfo.vmaddr);
            VMOffset sectionOffsetInSegment = sectionVMAddr - segmentVMAddr;
            uint8_t* sectionBuffer = segment.subCacheBuffer + sectionOffsetInSegment.rawValue();

            if ( this->config.layout.is64 ) {
                struct tlv_disk_thunk64_t
                {
                    uint64_t func;
                    uint64_t key;
                    uint64_t offset;
                };

                uint32_t            count       = (uint32_t)(sectInfo.size / sizeof(tlv_disk_thunk64_t));
                tlv_disk_thunk64_t* thunkBuffer = (tlv_disk_thunk64_t*)sectionBuffer;
                for ( uint32_t i = 0; i < count; ++i ) {
                    size_t                                      offset   = thunkBuffer[i].offset; // only value needed from disk format
                    dyld::ThreadLocalVariables::TLV_Thunkv2&   newThunk = *((dyld::ThreadLocalVariables::TLV_Thunkv2*)&thunkBuffer[i]);

                    // Reset the fields using TLV_Thunkv2 format
                    newThunk.key                 = key;
                    newThunk.offset              = (uint32_t)offset;
                    newThunk.initialContentSize  = (uint32_t)initialContentSize;
                    newThunk.initialContentDelta = 0;
                    if ( initialContentNonZero ) {
                        uint64_t newThunkDeltaFieldAddr = (sectInfo.address + i*sizeof(tlv_disk_thunk64_t) + offsetof(dyld::ThreadLocalVariables::TLV_Thunkv2,initialContentDelta));
                        newThunk.initialContentDelta = (int32_t)(initialContentAddr - newThunkDeltaFieldAddr);
                    }

                    // Set the thunk to tlv_get_addr()
                    uint8_t  high8          = 0;
                    uint16_t authDiversity  = 0;
                    bool     authHasAddrDiv = false;
                    uint8_t  authKey        = ptrauth_key_asia;
                    bool     isAuth         = this->config.layout.hasAuthRegion;
                    Fixup::Cache64::setLocation(this->config.layout.cacheBaseAddress, &newThunk.func,
                                                getAddrVMAddr, high8,
                                                authDiversity, authHasAddrDiv, authKey, isAuth);

                    // Add to ASLR tracker
                    segment.tracker.add(&newThunk.func);
                }
            } 
            else {
                struct tlv_disk_thunk32_t
                {
                    uint32_t func;
                    uint32_t key;
                    uint32_t offset;
                };
                struct tlv_cache_thunk32_t
                {
                    uint32_t     func;
                    uint16_t     key;
                    uint16_t     offset;
                    int32_t      machHeaderDelta; // if < 0, content is found by walking load commands. If > 0, then it is size and content is all zeros
                };
                static_assert(sizeof(tlv_disk_thunk32_t) == sizeof(tlv_cache_thunk32_t));
                uint32_t            loadAddr    = (uint32_t)(cacheDylib.cacheHdr->preferredLoadAddress());
                uint32_t            count       = (uint32_t)(sectInfo.size / sizeof(tlv_disk_thunk32_t));
                tlv_disk_thunk32_t* thunkBuffer = (tlv_disk_thunk32_t*)sectionBuffer;
                for ( uint32_t i = 0; i < count; ++i ) {
                    uint32_t               offset   = thunkBuffer[i].offset; // only value needed from disk format
                    tlv_cache_thunk32_t&   newThunk = *((tlv_cache_thunk32_t*)&thunkBuffer[i]);

                    if ( offset > 0xFFFF )
                        this->warning("thread-local too large (%u max 65535) in %s", offset, cacheDylib.inputFile->path.c_str());

                    // Reset the fields using TLV_Thunkv2 format
                    newThunk.key                 = (uint16_t)key;
                    newThunk.offset              = (uint16_t)offset;    // FIXME: error if offset > 0xFFFF
                    newThunk.machHeaderDelta     = (uint32_t)initialContentSize;
                    if ( initialContentNonZero ) {
                        uint64_t newThunkDeltaFieldAddr = (sectInfo.address + i*sizeof(tlv_disk_thunk32_t) + offsetof(tlv_cache_thunk32_t,machHeaderDelta));
                        newThunk.machHeaderDelta = (int32_t)(loadAddr - newThunkDeltaFieldAddr);
                    }

                    // Set the thunk to tlv_get_addr()
                    Fixup::Cache32::setLocation(this->config.layout.cacheBaseAddress, &newThunk.func, getAddrVMAddr);

                    // Add to ASLR tracker
                    segment.tracker.add(&newThunk.func);
                }
            }
        });
    }

    if ( this->config.log.printStats ) {
        stats.add("  TLVs: optimized using %d shared cache keys\n", tlvCount);
    }
}


Error SharedCacheBuilder::emitUniquedGOTs()
{
    Timer::Scope timedScope(this->config, "emitUniquedGOTs time");

    // DylibSegmentChunk's don't have a pointer to their cache dylib.  Make a map for them
    std::unordered_map<const InputFile*, CacheDylib*> fileToDylibMap;
    fileToDylibMap.reserve(this->cacheDylibs.size());
    for ( CacheDylib& dylib : this->cacheDylibs )
        fileToDylibMap[dylib.inputFile] = &dylib;

    for ( SubCache& subCache : this->subCaches ) {
        // Find the DATA_CONST/AUTH_CONST in each SubCache, if it has any
        Region* dataConstRegion = nullptr;
        Region* authConstRegion = nullptr;
        for ( Region& region : subCache.regions ) {
            if ( region.kind == Region::Kind::dataConst ) {
                dataConstRegion = &region;
                continue;
            }
            if ( region.kind == Region::Kind::authConst ) {
                authConstRegion = &region;
                continue;
            }
        }

        if ( (dataConstRegion == nullptr) && (authConstRegion == nullptr) )
            continue;

        for ( UniquedGOTKind sectionKind : { UniquedGOTKind::regular, UniquedGOTKind::authGot, UniquedGOTKind::authPtr } ) {

            Region* region = nullptr;
            CoalescedGOTSection* subCacheUniquedGOTs = nullptr;

            // Skip sections if their segment doesn't exist
            switch ( sectionKind ) {
                case UniquedGOTKind::regular:
                    region = dataConstRegion;
                    subCacheUniquedGOTs = &subCache.uniquedGOTsOptimizer.regularGOTs;
                    break;
                case UniquedGOTKind::authGot:
                    region = authConstRegion;
                    subCacheUniquedGOTs = &subCache.uniquedGOTsOptimizer.authGOTs;
                    break;
                case UniquedGOTKind::authPtr:
                    region = authConstRegion;
                    subCacheUniquedGOTs = &subCache.uniquedGOTsOptimizer.authPtrs;
                    break;
            }

            if ( region == nullptr )
                continue;

            if ( subCacheUniquedGOTs->empty() )
                continue;

            std::set<const void*> seenFixups;
            std::vector<PatchInfo::GOTInfo> gots;
            for ( const Chunk* chunk : region->chunks ) {
                const DylibSegmentChunk* segmentChunk = chunk->isDylibSegmentChunk();
                if ( !segmentChunk )
                    continue;

                CacheDylib*                 cacheDylib = fileToDylibMap.at(segmentChunk->inputFile);
                PatchInfo& dylibPatchInfo = this->patchTableOptimizer.patchInfos[cacheDylib->cacheIndex];

                // Walk all the binds in this dylib, looking for GOT uses of the bind
                assert(cacheDylib->bindTargets.size() == dylibPatchInfo.bindGOTUses.size());
                assert(cacheDylib->bindTargets.size() == dylibPatchInfo.bindAuthGOTUses.size());
                assert(cacheDylib->bindTargets.size() == dylibPatchInfo.bindAuthPtrUses.size());
                for ( uint32_t bindIndex = 0; bindIndex != cacheDylib->bindTargets.size(); ++bindIndex ) {
                    const CacheDylib::BindTarget& bindTarget = cacheDylib->bindTargets[bindIndex];

                    std::span<PatchInfo::GOTInfo> bindUses;
                    switch ( sectionKind ) {
                        case UniquedGOTKind::regular:
                            bindUses = dylibPatchInfo.bindGOTUses[bindIndex];
                            break;
                        case UniquedGOTKind::authGot:
                            bindUses = dylibPatchInfo.bindAuthGOTUses[bindIndex];
                            break;
                        case UniquedGOTKind::authPtr:
                            bindUses = dylibPatchInfo.bindAuthPtrUses[bindIndex];
                            break;
                    }

                    if ( bindUses.empty() )
                        continue;

                    // For absolute binds, just set the pointers and move on
                    if ( bindTarget.kind == CacheDylib::BindTarget::Kind::absolute ) {
                        for ( const PatchInfo::GOTInfo& got : bindUses ) {
                            CacheVMAddress gotVMAddr = got.useLocation.clientGOT->cacheVMAddress + got.useLocation.clientGOTOffset;
                            const void* fixupLoc = subCacheUniquedGOTs->gotLocation(gotVMAddr);
                            uint64_t targetValue = std::get<uint64_t>(got.targetValue);
                            if ( this->config.layout.is64 ) {
                                *(uint64_t*)fixupLoc = targetValue;
                            } else {
                                *(uint32_t*)fixupLoc = (uint32_t)targetValue;
                            }
                        }
                        continue;
                    }

                    assert(bindTarget.kind == CacheDylib::BindTarget::Kind::cacheImage);
                    gots.insert(gots.end(), bindUses.begin(), bindUses.end());
                }
            }

            // Found all the GOTs/authGOTS for this subCache.  Now we need to emit them
            for ( const PatchInfo::GOTInfo& got : gots ) {
                CacheVMAddress gotVMAddr = got.useLocation.clientGOT->cacheVMAddress + got.useLocation.clientGOTOffset;

                // Function variants don't get emitted right now
                if ( !subCacheUniquedGOTs->shouldEmitGOT(gotVMAddr) )
                    continue;

                void* rawFixupLoc = subCacheUniquedGOTs->gotLocation(gotVMAddr);

                // Ignore dupes
                if ( seenFixups.count(rawFixupLoc) )
                    continue;

                seenFixups.insert(rawFixupLoc);

                const DylibOffset& dylibOffset = std::get<DylibOffset>(got.targetValue);
                InputDylibVMAddress inputVMAddr = dylibOffset.cacheDylib->inputLoadAddress + dylibOffset.vmOffset;
                CacheVMAddress targetVMAddr = dylibOffset.cacheDylib->adjustor->adjustVMAddr(inputVMAddr);
                if ( this->config.layout.is64 ) {
                    uint64_t high8 = 0;
                    uint64_t finalVMAddr = targetVMAddr.rawValue();
                    if ( !got.useLocation.authenticated ) {
                        high8 = (finalVMAddr >> 56);
                        if ( high8 != 0 ) {
                            // Remove high8 from the vmAddr
                            finalVMAddr = finalVMAddr & 0x00FFFFFFFFFFFFFFULL;
                        }
                    }
                    Fixup::Cache64::setLocation(this->config.layout.cacheBaseAddress,
                                                rawFixupLoc,
                                                CacheVMAddress(finalVMAddr),
                                                high8,
                                                got.useLocation.discriminator,
                                                got.useLocation.usesAddressDiversity, got.useLocation.key,
                                                got.useLocation.authenticated);
                } else {
                    Fixup::Cache32::setLocation(this->config.layout.cacheBaseAddress,
                                                rawFixupLoc,
                                                CacheVMAddress(targetVMAddr));
                }

                subCacheUniquedGOTs->trackFixup(rawFixupLoc);
            }
        }
    }

    return Error();
}

Error SharedCacheBuilder::emitCanonicalObjCProtocols()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return Error();

    Timer::Scope timedScope(this->config, "emitCanonicalObjCProtocols time");

    const bool log = false;

    // We need to find the Protocol class from libojc
    VMAddress                  protocolClassVMAddr;
    MachOFile::PointerMetaData protocolClassPMD;
    Error error = findProtocolClass(this->config, this->objcOptimizer.objcDylibs, protocolClassVMAddr, protocolClassPMD);
    if ( error.hasError() )
        return error;

    // Build ObjCVisitors for all the objc dylibs.  This is assuming we need at least 1 protocol from
    // each dylib, so its not worth doing this lazily
    std::vector<objc_visitor::Visitor> objcVisitors;
    objcVisitors.reserve(this->objcOptimizer.objcDylibs.size());

    for ( CacheDylib* cacheDylib : this->objcOptimizer.objcDylibs ) {
        objcVisitors.push_back(cacheDylib->makeCacheObjCVisitor(config, nullptr,
                                                                this->objcProtocolOptimizer.canonicalProtocolsChunk,
                                                                this->objcCategoryOptimizer.categoriesChunk));
    }

    // The offset in the protocol buffer for the next protocol to emit
    __block VMOffset newProtocolOffset(0ULL);

    // Maps from existing protocols to the new canonical definition for that protocol
    __block std::unordered_map<VMAddress, VMAddress, VMAddressHash, VMAddressEqual> canonicalProtocolMap;

    for ( const objc::ObjCString& stringAndOffset : this->objcProtocolOptimizer.namesArray ) {
        const std::string_view& protocolName = stringAndOffset.first;
        if ( log ) {
            printf("Processing protocol: %s\n", protocolName.data());
        }

        auto protocolIt = this->objcProtocolOptimizer.protocols.find(protocolName.data());
        assert(protocolIt != this->objcProtocolOptimizer.protocols.end());

        uint64_t protocolVMAddr = protocolIt->second.first;
        uint64_t dylibObjCIndex = protocolIt->second.second;

        assert(dylibObjCIndex < this->objcOptimizer.objcDylibs.size());
        objc_visitor::Visitor& objcVisitor = objcVisitors[dylibObjCIndex];

        if ( log ) {
            printf("  at 0x%llx in %s\n", protocolVMAddr, objcVisitor.hdr()->installName());
        }

        __block bool foundProtocol = false;
        objcVisitor.forEachProtocol(^(const objc_visitor::Protocol& objcProtocol, bool& stopProtocol) {
            if ( objcProtocol.getVMAddress().rawValue() != protocolVMAddr )
                return;

            foundProtocol = true;
            stopProtocol  = true;

            // Protocols in the cache dylibs might be smaller than the new one. We copy whatever fields we can
            uint32_t oldSize = objcProtocol.getSize(objcVisitor);
            uint32_t newSize = objc_visitor::Protocol::getSize(this->config.layout.is64);

            // Make sure we have space
            assert((newProtocolOffset.rawValue() + newSize) <= this->objcProtocolOptimizer.canonicalProtocolsChunk->cacheVMSize.rawValue());
            uint8_t* newProtocolPos = this->objcProtocolOptimizer.canonicalProtocolsChunk->subCacheBuffer + newProtocolOffset.rawValue();
            memcpy(newProtocolPos, objcProtocol.getLocation(), oldSize);

            uint64_t newProtocolVMAddr = (this->objcProtocolOptimizer.canonicalProtocolsChunk->cacheVMAddress + newProtocolOffset).rawValue();
            objc_visitor::Protocol newProtocol(objcVisitor.getValueFor(VMAddress(newProtocolVMAddr)));

            // Protocols don't normally have an ISA, so set it to the protocol class in libobjc
            if ( !newProtocol.getISAVMAddr(objcVisitor).has_value() ) {
                newProtocol.setISA(objcVisitor, protocolClassVMAddr, protocolClassPMD);
            }

            if ( oldSize < newSize ) {
                // Protocol object is old. Populate new fields.
                newProtocol.setSize(objcVisitor, newSize);
            }

            // Some protocol objects are big enough to have the demangledName field but don't initialize it.
            // Initialize it here if it is not already set.
            if ( !newProtocol.getDemangledName(objcVisitor) ) {
                VMAddress protocolNameVMAddr = newProtocol.getNameVMAddr(objcVisitor);
                if ( std::optional<std::string> demangledName = copySwiftDemangledName(newProtocol.getName(objcVisitor), true) ) {
                    // Find the name in the map.  It should have been added in findObjCProtocols()
                    auto it = this->objcProtocolOptimizer.swiftDemangledNamesMap.find(*demangledName);
                    assert(it != this->objcProtocolOptimizer.swiftDemangledNamesMap.end());

                    VMOffset demangledNameBufferOffset = it->second;
                    assert(demangledNameBufferOffset.rawValue() < this->objcProtocolOptimizer.swiftDemangledNameStringsChunk->cacheVMSize.rawValue());
                    CacheVMAddress demangleNameVMAddr = this->objcProtocolOptimizer.swiftDemangledNameStringsChunk->cacheVMAddress + demangledNameBufferOffset;

                    protocolNameVMAddr = VMAddress(demangleNameVMAddr.rawValue());
                }
                newProtocol.setDemangledName(objcVisitor, protocolNameVMAddr);
            }
            newProtocol.setFixedUp(objcVisitor);
            newProtocol.setIsCanonical(objcVisitor);

            // Redirect the protocol table at our new object.
            // Note we update all entries as this is a multimap
            auto protocolRange = this->objcProtocolOptimizer.protocols.equal_range(protocolName.data());
            for ( auto it = protocolRange.first; it != protocolRange.second; ++it ) {
                canonicalProtocolMap[VMAddress(it->second.first)] = VMAddress(newProtocolVMAddr);
                it->second.first                                  = newProtocolVMAddr;
            }

            // Add new fixup entries.
            // FIXME: Make this a forEachFixup
            std::vector<void*> fixups;
            newProtocol.addFixups(objcVisitor, fixups);
            for ( void* fixup : fixups )
                this->objcProtocolOptimizer.canonicalProtocolsChunk->tracker.add(fixup);

            newProtocolOffset += newSize;
        });
        assert(foundProtocol);
    }

    // Update all clients to use the new canonical protocols
    // Protocols are referenced by __objc_protorefs, classes, categories, and other protocols.
    // We update all of these references.  But we do NOT update __objc_protolist to point to the new canonical protocols
    // __objc_protolist continues to point to the original protocols, in case the objc runtime needs them
    for ( uint32_t i = 0; i != objcVisitors.size(); ++i ) {
        objc_visitor::Visitor& objcVisitor = objcVisitors[i];

        // Update every protocol reference to point to the canonical protocols
        objcVisitor.forEachProtocolReference(^(metadata_visitor::ResolvedValue& protocolRef) {
            VMAddress protocolVMAddr = objcVisitor.resolveRebase(protocolRef).vmAddress();

            // Find the protocol in the map
            auto it = canonicalProtocolMap.find(protocolVMAddr);
            assert(it != canonicalProtocolMap.end());
            objcVisitor.updateTargetVMAddress(protocolRef, CacheVMAddress(it->second.rawValue()));
        });

        auto visitProtocolList = ^(objc_visitor::ProtocolList objcProtocolList) {
            uint64_t numProtocols = objcProtocolList.numProtocols(objcVisitor);
            for ( uint64_t protocolIndex = 0; protocolIndex != numProtocols; ++protocolIndex ) {
                objc_visitor::Protocol objcProtocol = objcProtocolList.getProtocol(objcVisitor, protocolIndex);

                VMAddress protocolVMAddr = objcProtocol.getVMAddress();

                // Find the protocol in the map
                auto it = canonicalProtocolMap.find(protocolVMAddr);
                // It seems to be ok if the protocol is missing.  On a class for example, both
                // the class and metaclass will refer to the name protocol list, so if we are the metaclass
                // then the class already updated it.
                // We only continue to visit the metaclass as the old code did too, and perhaps its required
                if ( it != canonicalProtocolMap.end() )
                    objcProtocolList.setProtocol(objcVisitor, protocolIndex, it->second);
            }
        };

        // Protocol lists in classes
        objcVisitor.forEachClassAndMetaClass(^(const objc_visitor::Class& objcClass, bool& stopClass) {
            visitProtocolList(objcClass.getBaseProtocols(objcVisitor));
        });

        // Protocol lists in categories
        objcVisitor.forEachCategory(^(const objc_visitor::Category& objcCategory, bool& stopCategory) {
            visitProtocolList(objcCategory.getProtocols(objcVisitor));
        });

        // Protocol lists in protocols
        objcVisitor.forEachProtocol(^(const objc_visitor::Protocol& objcProtocol, bool& stopProtocol) {
            visitProtocolList(objcProtocol.getProtocols(objcVisitor));
        });
    }

    return Error();
}

Error SharedCacheBuilder::computeObjCClassLayout()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return Error();

    Timer::Scope timedScope(this->config, "computeObjCClassLayout time");

    const bool log = false;

    // We need to walk all classes in all dylibs.  Each dylib needs its own objc visitor object
    std::vector<objc_visitor::Visitor> objcVisitors;
    objcVisitors.reserve(this->cacheDylibs.size());

    for ( CacheDylib& cacheDylib : this->cacheDylibs ) {
        objcVisitors.push_back(cacheDylib.makeCacheObjCVisitor(config, nullptr, nullptr, nullptr));
    }

    // Check for missing superclasses, but only error on customer/universal caches
    {
        __block Error error;
        for ( objc_visitor::Visitor& objcVisitor : objcVisitors ) {
            objcVisitor.forEachClassAndMetaClass(^(const objc_visitor::Class& objcClass, bool& stopClass) {
                if ( objcClass.isRootClass(objcVisitor) )
                    return;

                std::optional<VMAddress> superclass = objcClass.getSuperclassVMAddr(objcVisitor);
                if ( !superclass.has_value() ) {
                    if ( this->options.kind == CacheKind::universal )
                        error = Error("Superclass of class '%s' is weak-import"
                                      "and missing.  Referenced in %s",
                                      objcClass.getName(objcVisitor),
                                      objcVisitor.hdr()->installName());
                    stopClass = true;
                    this->objcOptimizer.foundMissingWeakSuperclass = true;
                }
            });
            if ( this->objcOptimizer.foundMissingWeakSuperclass )
                break;
        }
        if ( error.hasError() )
            return std::move(error);
    }

    // Walk all classes, starting from root classes, and compute their layout
    struct ClassInfo
    {
        objc_visitor::Visitor *                 objcVisitor = nullptr;
        objc_visitor::Class                     classPos;
        std::vector<ClassInfo*>                 subClasses;
    };
    __block std::vector<ClassInfo> classInfos;
    __block std::unordered_map<VMAddress, uint32_t, VMAddressHash, VMAddressEqual> classMap;
    __block std::unordered_map<VMAddress, uint32_t, VMAddressHash, VMAddressEqual> metaclassMap;

    // First add all the classes to the map
    for ( objc_visitor::Visitor& objcVisitor : objcVisitors ) {
        objcVisitor.forEachClassAndMetaClass(^(const objc_visitor::Class& objcClass, bool& stopClass) {
            VMAddress classVMAddr = objcClass.getVMAddress();
            if ( objcClass.isMetaClass )
                metaclassMap[classVMAddr] = (uint32_t)classInfos.size();
            else
                classMap[classVMAddr] = (uint32_t)classInfos.size();

            if ( log ) {
                printf("%s: [0x%08llx] %s%s\n", objcVisitor.hdr()->installName(), classVMAddr.rawValue(),
                       objcClass.getName(objcVisitor), objcClass.isMetaClass ? " (meta)" : "");
            }

            ClassInfo classInfo = { &objcVisitor, objcClass };
            classInfos.push_back(classInfo);
        });
    }

    // Next add all the parent->child links
    for ( objc_visitor::Visitor& objcVisitor : objcVisitors ) {
        objcVisitor.forEachClassAndMetaClass(^(const objc_visitor::Class& objcClass, bool& stopClass) {
            // Don't add parent->child links to root classes. They have no superclass
            if ( objcClass.isRootClass(objcVisitor) )
                return;

            auto& map = objcClass.isMetaClass ? metaclassMap : classMap;

            VMAddress                classVMAddr      = objcClass.getVMAddress();
            std::optional<VMAddress> superclassVMAddr = objcClass.getSuperclassVMAddr(objcVisitor);

            // Skip classes with no superclass
            if ( !superclassVMAddr.has_value() )
                return;

            auto classIt = map.find(classVMAddr);
            assert(classIt != map.end());
            ClassInfo& classInfo = classInfos[classIt->second];

            auto superclassIt = map.find(superclassVMAddr.value());
            assert(superclassIt != map.end());
            ClassInfo& superclassInfo = classInfos[superclassIt->second];

            superclassInfo.subClasses.push_back(&classInfo);
        });
    }

    std::list<ClassInfo*> worklist;

    // Find the root classes
    for ( ClassInfo& classInfo : classInfos ) {
        objc_visitor::Class& objcClass = classInfo.classPos;
        if ( objcClass.isRootClass(*classInfo.objcVisitor) ) {
            // We don't need to add the root classes to the worklist, as they are already done
            // But track them as being processed
            worklist.insert(worklist.end(), classInfo.subClasses.begin(), classInfo.subClasses.end());
        }
    }

    while ( !worklist.empty() ) {
        const ClassInfo* classInfo = worklist.front();
        worklist.pop_front();
        worklist.insert(worklist.end(), classInfo->subClasses.begin(), classInfo->subClasses.end());
        bool elidedSomething = false;
        const objc_visitor::Class& objcClass = classInfo->classPos;
        const bool isSwiftClass = objcClass.isSwift(*classInfo->objcVisitor);
        auto& map = objcClass.isMetaClass ? metaclassMap : classMap;

        std::optional<VMAddress> superclassVMAddr = objcClass.getSuperclassVMAddr(*classInfo->objcVisitor);
        auto                     superclassIt     = map.find(superclassVMAddr.value());
        assert(superclassIt != map.end());
        ClassInfo&             superclassInfo = classInfos[superclassIt->second];
        const objc_visitor::Class& objcSuperClass = superclassInfo.classPos;

        int32_t diff = objcSuperClass.getInstanceSize(*superclassInfo.objcVisitor) - objcClass.getInstanceStart(*classInfo->objcVisitor);
        if ( diff > 0 ) {
            objc_visitor::IVarList ivars = objcClass.getIVars(*classInfo->objcVisitor);
            uint32_t numIVars = ivars.numIVars();

            // Compute max alignment from all the fields
            uint32_t maxAlignment = 1;
            for ( uint32_t i = 0; i != numIVars; ++i ) {
                objc_visitor::IVar ivar = ivars.getIVar(*classInfo->objcVisitor, i);
                uint32_t alignment = ivar.getAlignment(*classInfo->objcVisitor);
                if ( alignment == ~0U )
                    alignment = this->config.layout.is64 ? 8 : 4;
                else
                    alignment = 1 << alignment;
                maxAlignment = std::max(maxAlignment, alignment);
            }

            // Compute a slide value that preserves that alignment
            uint32_t alignMask = maxAlignment - 1;
            if ( diff & alignMask )
                diff = (diff + alignMask) & ~alignMask;

            for ( uint32_t i = 0; i != numIVars; ++i ) {
                objc_visitor::IVar ivar = ivars.getIVar(*classInfo->objcVisitor, i);

                std::optional<uint32_t> offset = ivar.getOffset(*classInfo->objcVisitor);

                // skip anonymous bitfields
                if ( !offset.has_value() )
                    continue;

                // skip ivars that swiftc has optimized away
                if ( isSwiftClass && ivar.elided(*classInfo->objcVisitor) ) {
                    if ( log ) {
                        if ( !elidedSomething )
                            printf("adjusting ivars for %s\n", objcClass.getName(*classInfo->objcVisitor));
                        elidedSomething = true;
                        printf("  eliding ivar %s\n", ivar.getName(*classInfo->objcVisitor));
                    }
                    continue;
                }

                uint32_t oldOffset = (uint32_t)offset.value();
                uint32_t newOffset = oldOffset + diff;
                ivar.setOffset(*classInfo->objcVisitor, newOffset);
            }

            objcClass.setInstanceStart(*classInfo->objcVisitor, objcClass.getInstanceStart(*classInfo->objcVisitor) + diff);
            objcClass.setInstanceSize(*classInfo->objcVisitor, objcClass.getInstanceSize(*classInfo->objcVisitor) + diff);
        }
    }

    return Error();
}

Error SharedCacheBuilder::emitPreAttachedObjCCategories()
{
    
    if ( this->objcOptimizer.objcDylibs.empty() )
        return Error();

    Timer::Scope timedScope(this->config, "dylib emitPreAttachedObjCCategories time");

    ObjCPreAttachedCategoriesChunk* categoriesChunk = this->objcCategoryOptimizer.categoriesChunk;

    // Build reverse map of categories for fast lookup during optimization
    __block std::unordered_multimap<size_t, uint64_t> dylibsToClasses;
    __block std::unordered_multimap<uint64_t, const ObjCCategoryOptimizer::Category*> classMap;
    __block std::unordered_multimap<uint64_t, const ObjCCategoryOptimizer::Category*> metaClassMap;
    auto& categories = this->objcCategoryOptimizer.categories;
    for (size_t i = 0; i < categories.size(); i++) {
        dylibsToClasses.insert({ categories[i].classDylibIndex.value(), categories[i].classVMAddress.value().rawValue() });
        classMap.insert({ categories[i].classVMAddress.value().rawValue(), &categories[i] });
    }

    __block dyld3::MachOFile::PointerMetaData methodListPMD;
    if ( this->config.layout.hasAuthRegion ) {
        methodListPMD.diversity         = 0xC310;
        methodListPMD.high8             = 0;
        methodListPMD.authenticated     = 1;
        methodListPMD.key               = ptrauth_key_asda;
        methodListPMD.usesAddrDiversity = 1;
    }

    __block uint64_t chunkOffset = 0;

    // The very first thing we want to do is make an empty class method list
    // All classes which have no method lists will have this added as the last entry
    // in their list
    assert(categoriesChunk->subCacheFileSize.rawValue() >= 8);
    void* emptyMethodListLocation = categoriesChunk->subCacheBuffer;
    CacheVMAddress emptyMethodListVMAddr = categoriesChunk->cacheVMAddress;
    chunkOffset += objc_visitor::MethodList::makeEmptyMethodList(emptyMethodListLocation);

    auto visitCategoryMetaClass = ^(objc_visitor::Visitor &objCVisitor,
                                size_t classCacheIndex, size_t classObjcIndex,
                                objc_visitor::Class &objcClass,
                                std::span<DylibSegmentChunk> cacheDylibSegments) {
        auto metaClassRange = metaClassMap.equal_range(objcClass.getVMAddress().rawValue());
        if ( metaClassRange.first == metaClassRange.second )
            return;

        //fprintf(stderr, "meta class %s %s 0x%llx\n", this->cacheDylibs[classCacheIndex].installName.data(), objcClass.getName(objCVisitor), objcClass.getVMAddress().rawValue());
        // class method lists
        {
            uint8_t* listBuffer = categoriesChunk->subCacheBuffer + chunkOffset;
            uint64_t firstEntryOffset = chunkOffset;
            ListOfListsEntry* listHeader = (ListOfListsEntry*)listBuffer;
            ListOfListsEntry* listEntry = listHeader + 1;

            bool createdNewList = false;
            for (auto classEntry = metaClassRange.first; classEntry != metaClassRange.second; classEntry++) {
                const ObjCCategoryOptimizer::Category* category = classEntry->second;
                if ( !category->cMethodListVMAddress.has_value() )
                    continue;

                //fprintf(stderr, "  meta cat %s 0x%llx %s (%llu) => %zu\n", category->name.data(), category->vmAddress.value().rawValue(), this->objcOptimizer.objcDylibs[category->dylibObjcIndex.value()]->installName.data(), category->dylibObjcIndex.value(), classObjcIndex);
                if ( !createdNewList ) {
                    createdNewList = true;
                    // New list with count and entry size
                    listHeader->entsize = sizeof(ListOfListsEntry);
                    listHeader->count = 0;
                    chunkOffset += sizeof(ListOfListsEntry);
                }

                listEntry->imageIndex = category->dylibObjcIndex.value();
                int64_t destVMAddr = (int64_t)category->cMethodListVMAddress.value().rawValue();
                listEntry->offset = destVMAddr - getVMAddressInSection(*categoriesChunk, listEntry).rawValue();
                listEntry++;
                listHeader->count++;
                chunkOffset += sizeof(ListOfListsEntry);
            }

            if ( createdNewList ) {
                objc_visitor::MethodList methodList = objcClass.getBaseMethods(objCVisitor);
                // add original method list
                if ( methodList.numMethods() > 0 ) {
                    listEntry->imageIndex = classObjcIndex;
                    int64_t destVMAddr = (int64_t)methodList.getVMAddress().value().rawValue();
                    listEntry->offset = destVMAddr - getVMAddressInSection(*categoriesChunk, listEntry).rawValue();
                } else {
                    // add an empty list entry if no original was found
                    listEntry->imageIndex = classObjcIndex;
                    int64_t destVMAddr = (int64_t)emptyMethodListVMAddr.rawValue();
                    listEntry->offset = destVMAddr - getVMAddressInSection(*categoriesChunk, listEntry).rawValue();
                }
                listEntry++;
                listHeader->count++;
                chunkOffset += sizeof(ListOfListsEntry);
                //fprintf(stderr, "Total cMethod list lists: %d\n", listHeader->count);
                // store new base methods pointer to update
                CacheVMAddress newBaseMethods = categoriesChunk->cacheVMAddress + VMOffset(firstEntryOffset);
                metadata_visitor::ResolvedValue field = objcClass.setBaseMethodsVMAddr(objCVisitor,
                                                                                       VMAddress(newBaseMethods.rawValue() | 1),
                                                                                       methodListPMD);
                cacheDylibSegments[field.segmentIndex()].tracker.add(field.value());
            }
        }
        // class property lists
        {
            uint8_t* listBuffer = categoriesChunk->subCacheBuffer + chunkOffset;
            uint64_t firstEntryOffset = chunkOffset;
            ListOfListsEntry* listHeader = (ListOfListsEntry*)listBuffer;
            ListOfListsEntry* listEntry = listHeader + 1;

            bool createdNewList = false;
            for (auto classEntry = metaClassRange.first; classEntry != metaClassRange.second; classEntry++) {
                const ObjCCategoryOptimizer::Category* category = classEntry->second;
                if ( !category->cPropertyListVMAddress.has_value() )
                    continue;

                //fprintf(stderr, "  meta cat %s 0x%llx %s (%llu) => %zu\n", category->name.data(), category->vmAddress.value().rawValue(), this->objcOptimizer.objcDylibs[category->dylibObjcIndex.value()]->installName.data(), category->dylibObjcIndex.value(), classObjcIndex);
                if ( !createdNewList ) {
                    createdNewList = true;
                    // New list with count and entry size
                    listHeader->entsize = sizeof(ListOfListsEntry);
                    listHeader->count = 0;
                    chunkOffset += sizeof(ListOfListsEntry);
                }

                listEntry->imageIndex = category->dylibObjcIndex.value();
                int64_t destVMAddr = (int64_t)category->cPropertyListVMAddress.value().rawValue();
                listEntry->offset = destVMAddr - getVMAddressInSection(*categoriesChunk, listEntry).rawValue();
                listEntry++;
                listHeader->count++;
                chunkOffset += sizeof(ListOfListsEntry);
            }

            if ( createdNewList ) {
                objc_visitor::PropertyList propertyList = objcClass.getBaseProperties(objCVisitor);
                // add original method list
                if ( propertyList.numProperties() > 0 ) {
                    listEntry->imageIndex = classObjcIndex;
                    int64_t destVMAddr = (int64_t)propertyList.getVMAddress().value().rawValue();
                    listEntry->offset = destVMAddr - getVMAddressInSection(*categoriesChunk, listEntry).rawValue();
                } else {
                    // add an empty list entry if no original was found
                    // Zeroing the entry will make the offset point to itself
                    // That will then be interpreted as a ListOfListsEntry of count 0
                    // This also means that the image at index 0 needs to always be libobjc.A.dylib
                    listEntry->imageIndex = 0;
                    listEntry->offset = 0;
                }
                listEntry++;
                listHeader->count++;
                chunkOffset += sizeof(ListOfListsEntry);

                //fprintf(stderr, "Total cProperty list lists: %d\n", listHeader->count);
                // store new base properties pointer to update
                CacheVMAddress newBaseProperties = categoriesChunk->cacheVMAddress + VMOffset(firstEntryOffset);
                metadata_visitor::ResolvedValue field = objcClass.setBasePropertiesVMAddr(objCVisitor,
                                                                                          VMAddress(newBaseProperties.rawValue() | 1));
                cacheDylibSegments[field.segmentIndex()].tracker.add(field.value());
            }
        }
        return;
    };
    auto visitCategoryClass = ^(objc_visitor::Visitor &objCVisitor,
                                size_t classCacheIndex, size_t classObjcIndex,
                                objc_visitor::Class &objcClass,
                                std::span<DylibSegmentChunk> cacheDylibSegments) {
        auto classRange = classMap.equal_range(objcClass.getVMAddress().rawValue());
        if ( classRange.first == classRange.second )
            return;

        //fprintf(stderr, "class %s %s 0x%llx\n", this->cacheDylibs[classCacheIndex].installName.data(), objcClass.getName(objCVisitor), objcClass.getVMAddress().rawValue());
        // instance method lists
        {
            uint8_t* listBuffer = categoriesChunk->subCacheBuffer + chunkOffset;
            uint64_t firstEntryOffset = chunkOffset;
            ListOfListsEntry* listHeader = (ListOfListsEntry*)listBuffer;
            ListOfListsEntry* listEntry = listHeader + 1;

            bool createdNewList = false;
            for (auto classEntry = classRange.first; classEntry != classRange.second; classEntry++) {
                const ObjCCategoryOptimizer::Category* category = classEntry->second;
                if ( !category->iMethodListVMAddress.has_value() )
                    continue;

                //fprintf(stderr, "  cat %s 0x%llx %s (%llu) => %zu\n", category->name.data(), category->vmAddress.value().rawValue(), this->objcOptimizer.objcDylibs[category->dylibObjcIndex.value()]->installName.data(), category->dylibObjcIndex.value(), classObjcIndex);
                if ( !createdNewList ) {
                    createdNewList = true;
                    // New list with count and entry size
                    listHeader->entsize = sizeof(ListOfListsEntry);
                    listHeader->count = 0;
                    chunkOffset += sizeof(ListOfListsEntry);
                }

                listEntry->imageIndex = category->dylibObjcIndex.value();
                int64_t destVMAddr = (int64_t)category->iMethodListVMAddress.value().rawValue();
                listEntry->offset = destVMAddr - getVMAddressInSection(*categoriesChunk, listEntry).rawValue();
                listEntry++;
                listHeader->count++;
                chunkOffset += sizeof(ListOfListsEntry);
            }

            if ( createdNewList ) {
                objc_visitor::MethodList methodList = objcClass.getBaseMethods(objCVisitor);
                // add original method list
                if ( methodList.numMethods() > 0 ) {
                    listEntry->imageIndex = classObjcIndex;
                    int64_t destVMAddr = (int64_t)methodList.getVMAddress().value().rawValue();
                    listEntry->offset = destVMAddr - getVMAddressInSection(*categoriesChunk, listEntry).rawValue();
                } else {
                    // add an empty list entry if no original was found
                    listEntry->imageIndex = classObjcIndex;
                    int64_t destVMAddr = (int64_t)emptyMethodListVMAddr.rawValue();
                    listEntry->offset = destVMAddr - getVMAddressInSection(*categoriesChunk, listEntry).rawValue();
                }
                listEntry++;
                listHeader->count++;
                chunkOffset += sizeof(ListOfListsEntry);
                //fprintf(stderr, "Total iMethod list lists: %d\n", listHeader->count);
                // store new base methods pointer to update
                CacheVMAddress newBaseMethods = categoriesChunk->cacheVMAddress + VMOffset(firstEntryOffset);
                metadata_visitor::ResolvedValue field = objcClass.setBaseMethodsVMAddr(objCVisitor,
                                                                                       VMAddress(newBaseMethods.rawValue() | 1),
                                                                                       methodListPMD);
                cacheDylibSegments[field.segmentIndex()].tracker.add(field.value());
            }
        }

        // protocol lists
        {
            uint8_t* listBuffer = categoriesChunk->subCacheBuffer + chunkOffset;
            uint64_t firstEntryOffset = chunkOffset;
            ListOfListsEntry* listHeader = (ListOfListsEntry*)listBuffer;
            ListOfListsEntry* listEntry = listHeader + 1;

            bool createdNewList = false;
            for (auto classEntry = classRange.first; classEntry != classRange.second; classEntry++) {
                const ObjCCategoryOptimizer::Category* category = classEntry->second;
                if ( !category->protocolListVMAddress.has_value() )
                    continue;

                //fprintf(stderr, "  cat %s 0x%llx %s (%llu) => %zu\n", category->name.data(), category->vmAddress.value().rawValue(), this->objcOptimizer.objcDylibs[category->dylibObjcIndex.value()]->installName.data(), category->dylibObjcIndex.value(), classObjcIndex);
                if ( !createdNewList ) {
                    createdNewList = true;
                    // New list with count and entry size
                    listHeader->entsize = sizeof(ListOfListsEntry);
                    listHeader->count = 0;
                    chunkOffset += sizeof(ListOfListsEntry);
                }

                listEntry->imageIndex = category->dylibObjcIndex.value();
                int64_t destVMAddr = (int64_t)category->protocolListVMAddress.value().rawValue();
                listEntry->offset = destVMAddr - getVMAddressInSection(*categoriesChunk, listEntry).rawValue();
                listEntry++;
                listHeader->count++;
                chunkOffset += sizeof(ListOfListsEntry);
            }

            if ( createdNewList ) {
                objc_visitor::ProtocolList protocolList = objcClass.getBaseProtocols(objCVisitor);
                // add original protocol list
                if ( protocolList.numProtocols(objCVisitor) > 0 ) {
                    listEntry->imageIndex = classObjcIndex;
                    int64_t destVMAddr = (int64_t)protocolList.getVMAddress().value().rawValue();
                    listEntry->offset = destVMAddr - getVMAddressInSection(*categoriesChunk, listEntry).rawValue();
                } else {
                    // add an empty list entry if no original was found
                    // Zeroing the entry will make the offset point to itself
                    // That will then be interpreted as a ListOfListsEntry of count 0
                    // This also means that the image at index 0 needs to always be libobjc.A.dylib
                    listEntry->imageIndex = 0;
                    listEntry->offset = 0;
                }
                listEntry++;
                listHeader->count++;
                chunkOffset += sizeof(ListOfListsEntry);

                //fprintf(stderr, "Total Protocol list lists: %d\n", listHeader->count);
                // store new base protocols pointer to update
                CacheVMAddress newBaseProtocols = categoriesChunk->cacheVMAddress + VMOffset(firstEntryOffset);
                metadata_visitor::ResolvedValue field = objcClass.setBaseProtocolsVMAddr(objCVisitor,
                                                                                         VMAddress(newBaseProtocols.rawValue() | 1));
                cacheDylibSegments[field.segmentIndex()].tracker.add(field.value());
            }
        }

        // instance properties
        {
            uint8_t* listBuffer = categoriesChunk->subCacheBuffer + chunkOffset;
            uint64_t firstEntryOffset = chunkOffset;
            ListOfListsEntry* listHeader = (ListOfListsEntry*)listBuffer;
            ListOfListsEntry* listEntry = listHeader + 1;

            bool createdNewList = false;
            for (auto classEntry = classRange.first; classEntry != classRange.second; classEntry++) {
                const ObjCCategoryOptimizer::Category* category = classEntry->second;
                if ( !category->iPropertyListVMAddress.has_value() )
                    continue;

                //fprintf(stderr, "  cat %s 0x%llx %s (%llu) => %zu\n", category->name.data(), category->vmAddress.value().rawValue(), this->objcOptimizer.objcDylibs[category->dylibObjcIndex.value()]->installName.data(), category->dylibObjcIndex.value(), classObjcIndex);
                if ( !createdNewList ) {
                    createdNewList = true;
                    // New list with count and entry size
                    listHeader->entsize = sizeof(ListOfListsEntry);
                    listHeader->count = 0;
                    chunkOffset += sizeof(ListOfListsEntry);
                }

                listEntry->imageIndex = category->dylibObjcIndex.value();
                int64_t destVMAddr = (int64_t)category->iPropertyListVMAddress.value().rawValue();
                listEntry->offset = destVMAddr - getVMAddressInSection(*categoriesChunk, listEntry).rawValue();
                listEntry++;
                listHeader->count++;
                chunkOffset += sizeof(ListOfListsEntry);
            }

            if ( createdNewList ) {
                objc_visitor::PropertyList propertyList = objcClass.getBaseProperties(objCVisitor);
                // add original property list
                if ( propertyList.numProperties() > 0 ) {
                    listEntry->imageIndex = classObjcIndex;
                    int64_t destVMAddr = (int64_t)propertyList.getVMAddress().value().rawValue();
                    listEntry->offset = destVMAddr - getVMAddressInSection(*categoriesChunk, listEntry).rawValue();
                } else {
                    // add an empty list entry if no original was found
                    // Zeroing the entry will make the offset point to itself
                    // That will then be interpreted as a ListOfListsEntry of count 0
                    // This also means that the image at index 0 needs to always be libobjc.A.dylib
                    listEntry->imageIndex = 0;
                    listEntry->offset = 0;
                }
                listEntry++;
                listHeader->count++;
                chunkOffset += sizeof(ListOfListsEntry);
                //fprintf(stderr, "Total iProperty list lists: %d\n", listHeader->count);
                // store new base properties pointer to update
                CacheVMAddress newBaseProperties = categoriesChunk->cacheVMAddress + VMOffset(firstEntryOffset);
                metadata_visitor::ResolvedValue field = objcClass.setBasePropertiesVMAddr(objCVisitor,
                                                                                          VMAddress(newBaseProperties.rawValue() | 1));
                cacheDylibSegments[field.segmentIndex()].tracker.add(field.value());
            }
        }

        // class method lists and class properties
        {
            // check if we need to update the meta class
            bool isPatchableClass;
            VMAddress metaClassVMAddr = objcClass.getISA(objCVisitor, isPatchableClass).vmAddress();

            bool visitMetaClassMap = false;
            for (auto classEntry = classRange.first; classEntry != classRange.second; classEntry++) {
                const ObjCCategoryOptimizer::Category* category = classEntry->second;
                if ( category->cPropertyListVMAddress.has_value() || category->cMethodListVMAddress.has_value() ) {
                    metaClassMap.insert({ metaClassVMAddr.rawValue(), category });
                    visitMetaClassMap = true;
                }
            }
            if ( visitMetaClassMap ) {
                metadata_visitor::ResolvedValue metaClassValue = objCVisitor.getValueFor(metaClassVMAddr);
                objc_visitor::Class objcMetaClass(metaClassValue, /*isMetaClass*/ true, /*isPatchable*/ false);
                visitCategoryMetaClass(objCVisitor, classCacheIndex, classObjcIndex, objcMetaClass, cacheDylibSegments);
            }
        }
    };

    size_t objcIndex = 0;
    for (size_t cacheIndex = 0; cacheIndex < this->cacheDylibs.size(); cacheIndex++) {
        CacheDylib& cacheDylib = this->cacheDylibs[cacheIndex];
        if ( !cacheDylib.inputHdr->hasObjC() )
            continue;

        this->objcCategoryOptimizer.preAttachedDylibs.insert(objcIndex);
        __block objc_visitor::Visitor objCVisitor = cacheDylib.makeCacheObjCVisitor(config, nullptr, nullptr, categoriesChunk);

        // dylibsToClasses can contain multiple entries with the same pair of key/values
        std::set<uint64_t> visitedClasses;
        auto dylibToClassRange = dylibsToClasses.equal_range(cacheIndex);
        for (auto dylibToClass = dylibToClassRange.first; dylibToClass != dylibToClassRange.second; dylibToClass++) {
            if ( visitedClasses.contains(dylibToClass->second) )
                continue;
            visitedClasses.insert(dylibToClass->second);
            metadata_visitor::ResolvedValue classValue = objCVisitor.getValueFor(VMAddress(dylibToClass->second));
            objc_visitor::Class objcClass(classValue, /*isMetaClass*/ false, /*isPatchable*/ false);
            visitCategoryClass(objCVisitor, cacheIndex, objcIndex, objcClass, cacheDylib.segments);
        }
        objcIndex++;
    }

    return Error();
}

Error SharedCacheBuilder::emitSwiftHashTables()
{
    if ( this->objcOptimizer.objcDylibs.empty() )
        return Error();

    Timer::Scope timedScope(this->config, "emitSwiftHashTables time");

    // HACK: We know Swift will resolve pointers across dylib boundaries.  The SwiftVisitor
    // requires that it can identify the buffer for every pointer.  It won't resolve to a pointer
    // in our dylib, so we should add all the regions in the cache builder
    std::vector<metadata_visitor::Segment> extraRegions;
    for ( const SubCache& subCache : this->subCaches ) {
        for ( const Region& region : subCache.regions ) {
            if ( !region.needsSharedCacheMapping() )
                continue;
            CacheVMAddress endVMAddr = region.subCacheVMAddress + region.subCacheVMSize;
            metadata_visitor::Segment segment;
            segment.startVMAddr     = VMAddress(region.subCacheVMAddress.rawValue());
            segment.endVMAddr       = VMAddress(endVMAddr.rawValue());
            segment.bufferStart     = region.subCacheBuffer;
            segment.segIndex        = ~0U;
            segment.onDiskDylibChainedPointerFormat = std::nullopt;

            extraRegions.push_back(segment);
        }
    }

    Diagnostics diag;
    auto objcClassOpt = (objc::ClassHashTable*)this->objcClassOptimizer.classHashTableChunk->subCacheBuffer;
    buildSwiftHashTables(this->config, diag, this->objcOptimizer.objcDylibs,
                         extraRegions, objcClassOpt,
                         this->objcOptimizer.headerInfoReadOnlyChunk->subCacheBuffer,
                         this->objcOptimizer.headerInfoReadWriteChunk->subCacheBuffer,
                         this->objcOptimizer.headerInfoReadOnlyChunk->cacheVMAddress,
                         swiftPrespecializedDylib,
                         this->swiftOptimizer);
    if ( diag.hasError() )
        return Error("Couldn't build Swift protocol opts because: %s", diag.errorMessageCStr());

    return Error();
}

static void getFunctionVariantTable(const CacheDylib& cacheDylib, uint64_t& vmAddr, uint64_t& vmSize)
{
    vmAddr = 0;
    vmSize = 0;
    for ( const LinkeditDataChunk& chunk : cacheDylib.linkeditChunks ) {
        if ( chunk.isFunctionVariantsTable() ) {
            vmAddr = chunk.cacheVMAddress.rawValue();
            vmSize = chunk.cacheVMSize.rawValue();
        }
    }
}

void SharedCacheBuilder::emitFunctionVariants()
{
    // find uniqued GOT slots in each subcache that point to function variants
    for ( SubCache& subCache : this->subCaches ) {
        subCache.uniquedGOTsOptimizer.forEachFunctionVariant(^(const CoalescedGOTSection::FunctionVariantInfo& fv, uint64_t gotVMAddr,
                                                               dyld3::MachOFile::PointerMetaData pmd) {
            uint32_t targetDylibIndex = fv.dylibIndex;
            uint64_t fvTableVmAddr;
            uint64_t fvTableVmSize;
            getFunctionVariantTable(this->cacheDylibs[targetDylibIndex], fvTableVmAddr, fvTableVmSize);
            dyld_cache_function_variant_entry entry;
            entry.fixupLocVmAddr               = gotVMAddr;
            entry.functionVariantTableVmAddr   = fvTableVmAddr;
            entry.functionVariantTableSizeDiv4 = fvTableVmSize/4;
            entry.dylibHeaderVmAddr            = this->cacheDylibs[targetDylibIndex].cacheLoadAddress.rawValue();
            entry.variantIndex                 = fv.variantIndex;
            entry.pacAuth                      = pmd.authenticated;
            entry.pacAddress                   = pmd.usesAddrDiversity;
            entry.pacKey                       = pmd.key;
            entry.pacDiversity                 = pmd.diversity;
            entry.targetDylibIndex             = targetDylibIndex;
            assert(entry.variantIndex == fv.variantIndex);
            this->functionVariantsOptimizer.infos.push_back(entry);
        });
    }

    // make sure it fits in estimated size
    size_t actualSize = offsetof(dyld_cache_function_variant_info, entries[this->functionVariantsOptimizer.infos.size()]);
    assert(actualSize < this->functionVariantsOptimizer.fvInfoTotalByteSize);
    this->functionVariantsOptimizer.fvInfoTotalByteSize = actualSize;
    
    // write table to LINKEDIT
    dyld_cache_function_variant_info* table = (dyld_cache_function_variant_info*)(this->functionVariantsOptimizer.chunk->subCacheBuffer);
    table->version = 1;
    table->count   = (uint32_t)this->functionVariantsOptimizer.infos.size();
    if ( table->count > 0 )
        memcpy(table->entries, &this->functionVariantsOptimizer.infos[0], sizeof(dyld_cache_function_variant_entry)*this->functionVariantsOptimizer.infos.size());
}


void SharedCacheBuilder::emitCacheDylibsTrie()
{
    Timer::Scope timedScope(this->config, "emitCacheDylibsTrie time");

    assert(this->dylibTrieOptimizer.dylibsTrieChunk->subCacheFileSize.rawValue() == this->dylibTrieOptimizer.dylibsTrie.size());

    memcpy(this->dylibTrieOptimizer.dylibsTrieChunk->subCacheBuffer, this->dylibTrieOptimizer.dylibsTrie.data(), this->dylibTrieOptimizer.dylibsTrie.size());
}

void SharedCacheBuilder::computeSlideInfo()
{
    Timer::Scope timedScope(this->config, "computeSlideInfo time");

    if ( !this->config.slideInfo.slideInfoFormat.has_value() ) {
        assert(this->options.isSimulator());
    }

    Error err = parallel::forEach(this->subCaches, ^(size_t index, SubCache& subCache) {
        return subCache.computeSlideInfo(this->config);
    });

    assert(!err.hasError());
}

uint64_t SharedCacheBuilder::getMaxSlide() const
{
    if ( !config.slideInfo.slideInfoFormat.has_value() ) {
        // Simulator caches can't slide
        return 0;
    }

    CacheVMSize maxSlide(~0ULL);
    if ( this->config.layout.discontiguous.has_value() ) {
        // Large x86_64 caches.  All TEXT/DATA/LINKEDIT are on their own 1GB ranges
        // The max slide keeps them within their ranges.
        // TODO: Check if we can just slide these arbitrarily within the VM space,
        // now that thair slid ranges will always be on 1GB boundaries.

        CacheVMSize subCacheLimit(this->config.layout.discontiguous->regionAlignment.value());
        for ( const SubCache& subCache : this->subCaches ) {
            // .symbols files don't contribute to maxSlide
            if ( subCache.isSymbolsCache() )
                continue;

            const Region* firstDataRegion = nullptr;
            const Region* lastDataRegion = nullptr;
            for ( const Region& region : subCache.regions ) {
                switch ( region.kind ) {
                    case Region::Kind::text:
                    case Region::Kind::dynamicConfig:
                    case Region::Kind::readOnly:
                    case Region::Kind::linkedit:
                        maxSlide = std::min(maxSlide, subCacheLimit - region.subCacheVMSize);
                        break;
                    case Region::Kind::tproConst:
                    case Region::Kind::data:
                    case Region::Kind::dataConst:
                    case Region::Kind::tproAuthConst:
                    case Region::Kind::auth:
                    case Region::Kind::authConst:
                        if ( firstDataRegion == nullptr )
                            firstDataRegion = &region;
                        lastDataRegion = &region;
                        break;
                    case Region::Kind::unmapped:
                    case Region::Kind::codeSignature:
                    case Region::Kind::numKinds:
                        break;
                }
            }

            CacheVMAddress startOfData = firstDataRegion->subCacheVMAddress;
            CacheVMAddress endOfData = lastDataRegion->subCacheVMAddress + lastDataRegion->subCacheVMSize;
            CacheVMSize dataRegionSize((endOfData - startOfData).rawValue());
            maxSlide = std::min(maxSlide, subCacheLimit - dataRegionSize);
        }
        return maxSlide.rawValue();
    }

    // We must be a largeContiguous cache. Others were dealt with above in the x86_64 and/or sim cases
    assert(this->config.layout.contiguous.has_value());

    // Some caches have a fixed max slide
    if ( this->config.layout.cacheFixedSlide.has_value() ) {
        return this->config.layout.cacheFixedSlide.value();
    }

    // Start off making sure we can't slide past the end of the cache
    CacheVMAddress maxVMAddress(0ULL);
    for ( const Region& region : this->subCaches.back().regions ) {
        if ( !region.needsSharedCacheReserveAddressSpace() )
            continue;

        CacheVMAddress endOfRegion = region.subCacheVMAddress + region.subCacheVMSize;
        maxVMAddress = std::max(maxVMAddress, endOfRegion);
    }

    CacheVMAddress endOfSharedRegion = this->config.layout.cacheBaseAddress + this->config.layout.cacheSize;
    maxSlide = CacheVMSize((endOfSharedRegion - maxVMAddress).rawValue());

    // <rdar://problem/49852839> branch predictor on arm64 currently only looks at low 32-bits,
    // so try not slide cache more than 2GB
    CacheVMAddress endOfText(0ULL);
    for ( const SubCache& subCache : this->subCaches ) {
        for ( const Region& region : subCache.regions ) {
            if ( region.kind != Region::Kind::text )
                continue;

            endOfText = region.subCacheVMAddress + region.subCacheVMSize;
        }
    }

    const uint64_t twoGB = 0x80000000ULL;
    uint64_t sizeUpToTextEnd = (endOfText - this->config.layout.cacheBaseAddress).rawValue();
    if ( sizeUpToTextEnd <= twoGB )
        maxSlide = CacheVMSize(twoGB - sizeUpToTextEnd);

    if ( this->config.layout.cacheMaxSlide.has_value() ) {
        maxSlide = std::min(maxSlide, CacheVMSize(this->config.layout.cacheMaxSlide.value()));
    }

    return maxSlide.rawValue();
}

void SharedCacheBuilder::addObjcSegments()
{
    Timer::Scope timedScope(this->config, "addObjcSegments time");
    Timer::AggregateTimer aggregateTimerOwner(this->config);
    auto& aggregateTimer = aggregateTimerOwner;

    for ( CacheDylib& cacheDylib : this->cacheDylibs ) {
        Diagnostics diag;
        cacheDylib.addObjcSegments(diag, aggregateTimer,
                                   this->objcOptimizer.headerInfoReadOnlyChunk,
                                   this->objcOptimizer.imageInfoChunk,
                                   this->objcProtocolOptimizer.protocolHashTableChunk,
                                   this->objcCategoryOptimizer.categoriesChunk,
                                   this->objcOptimizer.headerInfoReadWriteChunk,
                                   this->objcProtocolOptimizer.canonicalProtocolsChunk);
    }
}

Error SharedCacheBuilder::patchLinkedDylibs(CacheDylib& cacheDylib)
{
    if ( swiftPrespecializedDylib == nullptr )
        return Error::none();

    Diagnostics diag;
    if ( &cacheDylib == swiftPrespecializedDylib ) {
        // remove all but libSystem
        cacheDylib.removeLinkedDylibs(diag);
    } else if ( cacheDylib.installName.find("libswiftCore.dylib") != std::string_view::npos ) {
        // add Swift prespecialized dylib dependency to libswiftCore
        cacheDylib.addLinkedDylib(diag, *swiftPrespecializedDylib);
    }

    if ( diag.hasError() )
        return Error("%s", diag.errorMessageCStr());

    return Error::none();
}

void SharedCacheBuilder::addSubCacheFileInfo(uint64_t cacheVMAddress, PropertyList::Array &files, const SubCache &subCache) {
    using Array         = PropertyList::Array;
    using Integer       = PropertyList::Integer;
    using String        = PropertyList::String;
    using Dictionary    = PropertyList::Dictionary;

    uuid_t subcacheUUID;
    uuid_parse(subCache.uuidString, subcacheUUID);
    auto& subCacheFile = files.addObject<Dictionary>();

    subCacheFile.addObjectForKey<String>("name", options.mainCacheFileName + subCache.fileSuffix);
    subCacheFile.addObjectForKey<PropertyList::UUID>(kDyldAtlasSharedCacheUUIDKey,subcacheUUID);
    subCacheFile.addObjectForKey<Integer>("voff",subCache.subCacheVMAddress.rawValue()-cacheVMAddress);
    subCacheFile.addObjectForKey<Integer>("fsze", subCache.bufferSize);
    subCacheFile.addObjectForKey<Integer>("padr", subCache.subCacheVMAddress.rawValue());
    auto& mappingsArray = subCacheFile.addObjectForKey<Array>(kDyldAtlasSharedCacheMappingArrayKey);

    dyld_cache_header* subCacheHeader   = (dyld_cache_header*)subCache.buffer;
    auto* mappings                      = (dyld_cache_mapping_info*)((uint8_t*)subCacheHeader + subCacheHeader->mappingOffset);

    uint64_t lastAddress = 0;
    for ( auto i = 0; i < subCacheHeader->mappingCount; ++i) {
        auto& mapping = mappingsArray.addObject<Dictionary>();
        mapping.addObjectForKey<Integer>(kDyldAtlasSharedCacheMappingsSizeKey, mappings[i].size);
        mapping.addObjectForKey<Integer>(kDyldAtlasSharedCacheMappingsPreferredLoadAddressKey, mappings[i].address);
        mapping.addObjectForKey<Integer>(kDyldAtlasSharedCacheMappingsFileOffsetKey, mappings[i].fileOffset);
        mapping.addObjectForKey<Integer>(kDyldAtlasSharedCacheMappingsMaxProtKey, mappings[i].maxProt);
        if (mappings[i].address + mappings[i].size > lastAddress) {
            lastAddress = mappings[i].address + mappings[i].size;
        }
    }
    subCacheFile.addObjectForKey<Integer>("size", lastAddress-subCacheHeader->sharedRegionStart);
}

void SharedCacheBuilder::addCacheAtlasInfo(PropertyList::Dictionary *cacheAtlas, const SubCache &mainCache) {
    using Array         = PropertyList::Array;
    using Integer       = PropertyList::Integer;
    using String        = PropertyList::String;

    uint64_t cacheVMAddress = mainCache.subCacheVMAddress.rawValue();
    uuid_t cacheUUID;
    uuid_parse(mainCache.uuidString, cacheUUID);
    cacheAtlas->addObjectForKey<PropertyList::UUID>(kDyldAtlasSharedCacheUUIDKey, cacheUUID);
    cacheAtlas->addObjectForKey<Integer>(kDyldAtlasSharedCachePreferredLoadAddressKey, mainCache.subCacheVMAddress.rawValue());
    cacheAtlas->addObjectForKey<Integer>(kDyldAtlasSharedCacheVMSizeKey, this->totalVMSize.rawValue());
    dyld_cache_header*   cacheHeader        = (dyld_cache_header*)mainCache.buffer;

    if (!uuid_is_null(cacheHeader->symbolFileUUID)) {
        cacheAtlas->addObjectForKey<String>(kDyldAtlasSharedCacheSymbolFileName, options.mainCacheFileName + ".symbols");
        cacheAtlas->addObjectForKey<PropertyList::UUID>(kDyldAtlasSharedCacheSymbolFileName, cacheHeader->symbolFileUUID);
    }

    auto& files = cacheAtlas->addObjectForKey<Array>("dscs");
    addSubCacheFileInfo(cacheVMAddress, files, mainCache);
    for (auto& subCache : mainCache.subCaches) {
        addSubCacheFileInfo(cacheVMAddress, files, *subCache);
    }

    // FIXME: Remove once deprecate legacy APIs that need this
    if (strncmp(cacheHeader->magic, "dyld_v1arm64_32", 15) != 0) {
        cacheAtlas->addObjectForKey<Integer>("psze", 4);
    } else {
        cacheAtlas->addObjectForKey<Integer>("psze", 8);
    }
}

// This generates the atlas binary plist included with the shared cache
void SharedCacheBuilder::buildAtlas() {
    STACK_ALLOCATOR(allocator, 0);
    using Array         = PropertyList::Array;
    using Dictionary    = PropertyList::Dictionary;
    using Integer       = PropertyList::Integer;
    using String        = PropertyList::String;
    auto propertyListEncoder            = PropertyList(allocator);
    auto& rootDictionary                = propertyListEncoder.rootDictionary();
    // The same plist contains both the customer and shared cache data, since they share layouts
    // We include dictionaries at the root so they can be lookup by leaf name or UUID
    auto& byUuidDictionary              = rootDictionary.addObjectForKey<Dictionary>("uuids");
    auto& byNameDictionary              = rootDictionary.addObjectForKey<Dictionary>("names");
    Dictionary* customerCacheAtlas      = nullptr;
    Dictionary* devCacheAtlas           = nullptr;
    Array* images                       = nullptr;
    uuid_string_t customerCacheUUID     = {0};
    uuid_string_t devCacheUUID          = {0};
    std::string   customerCacheName;
    std::string   devCacheName;

    for ( const SubCache& subCache : this->subCaches ) {
        if ( subCache.isMainCustomerCache() ) {
            customerCacheName = options.mainCacheFileName + subCache.fileSuffix;
            customerCacheAtlas = &byUuidDictionary.addObjectForKey<Dictionary>(subCache.uuidString);
            byNameDictionary.insertObjectForKey(customerCacheName, *customerCacheAtlas);
            addCacheAtlasInfo(customerCacheAtlas, subCache);
            strcpy(customerCacheUUID, subCache.uuidString);
        } else if ( subCache.isMainDevelopmentCache() ) {
            devCacheName = options.mainCacheFileName + subCache.fileSuffix;
            devCacheAtlas = &byUuidDictionary.addObjectForKey<Dictionary>(subCache.uuidString);
            byNameDictionary.insertObjectForKey(devCacheName, *devCacheAtlas);
            addCacheAtlasInfo(devCacheAtlas, subCache);
            strcpy(devCacheUUID, subCache.uuidString);
        }
    }
    assert((customerCacheAtlas != nullptr) || (devCacheAtlas != nullptr));

    // The bplist00 format supports uniquing objects, but uniquing collections is slow. Since we know a priori the images for both cache variants
    // will be the same we create it int he first cache atlas, and if there is a second we insert a reference to the already existing one.
    if (customerCacheAtlas) {
        images = &customerCacheAtlas->addObjectForKey<Array>(kDyldAtlasSharedCacheImageArrayKey);
        if (devCacheAtlas) {
            devCacheAtlas->insertObjectForKey(kDyldAtlasSharedCacheImageArrayKey, *images);
        }
    } else {
        images = &devCacheAtlas->addObjectForKey<Array>(kDyldAtlasSharedCacheImageArrayKey);
    }

    for ( const CacheDylib& cacheDylib : this->cacheDylibs ) {
        auto& image = images->addObject<Dictionary>();
        auto& segments = image.addObjectForKey<Array>(kDyldAtlasImageSegmentArrayKey);
        image.addObjectForKey<String>(kDyldAtlasImageInstallnameKey, cacheDylib.installName);
        image.addObjectForKey<Integer>(kDyldAtlasImagePreferredLoadAddressKey, cacheDylib.cacheLoadAddress.rawValue());
        uuid_t uuid;
        assert(cacheDylib.cacheHdr->getUuid(uuid));
        image.addObjectForKey<PropertyList::UUID>(kDyldAtlasImageUUIDKey, uuid);

        for ( const DylibSegmentChunk& segmentChunk : cacheDylib.segments ) {
            auto& segment = segments.addObject<Dictionary>();
            segment.addObjectForKey<String>(kDyldAtlasSegmentNameKey, segmentChunk.name());
            segment.addObjectForKey<Integer>(kDyldAtlasSegmentPreferredLoadAddressKey, segmentChunk.cacheVMAddress.rawValue());
            segment.addObjectForKey<Integer>(kDyldAtlasSegmentSizeKey, segmentChunk.cacheVMSize.rawValue());
            segment.addObjectForKey<Integer>(kDyldAtlasSegmentFileOffsetKey, segmentChunk.subCacheFileOffset.rawValue());
            segment.addObjectForKey<Integer>(kDyldAtlasSegmentFileSizeKey, segmentChunk.subCacheFileSize.rawValue());
            if ( strcmp("__TEXT", segmentChunk.name()) == 0 ) {
                segment.addObjectForKey<Integer>(kDyldAtlasSegmentPermissionsKey, VM_PROT_READ | VM_PROT_EXECUTE);
            } else if ( strcmp("__LINKEDIT", segmentChunk.name()) == 0 ) {
                segment.addObjectForKey<Integer>(kDyldAtlasSegmentPermissionsKey, VM_PROT_READ);
            } else {
                segment.addObjectForKey<Integer>(kDyldAtlasSegmentPermissionsKey, VM_PROT_READ | VM_PROT_WRITE);
            }
        }
    }

    ByteStream fileStream(allocator);
    propertyListEncoder.encode(fileStream);
    AAREncoder aarEncoder(allocator);

    if (customerCacheUUID[0]) {
        std::string plistPath = std::string("caches/uuids/") + customerCacheUUID + ".plist";
        std::string symlinkTarget = std::string("../uuids/") + customerCacheUUID + ".plist";
        std::string symlinkSource = std::string("caches/names/") + customerCacheName + ".plist";

        aarEncoder.addFile(plistPath, fileStream.span());
        aarEncoder.addSymLink(symlinkSource, symlinkTarget);
        if (devCacheUUID[0]) {
            std::string devPlistPath = std::string("caches/uuids/") + devCacheUUID + ".plist";
            std::string devSymlinkSource = std::string("caches/names/") + devCacheName + ".plist";
            aarEncoder.addSymLink(devPlistPath, symlinkTarget);
            aarEncoder.addSymLink(devSymlinkSource, symlinkTarget);
        }
    } else {
        assert(devCacheUUID[0] != 0);
        std::string plistPath = std::string("caches/uuids/") + devCacheUUID + ".plist";
        std::string symlinkTarget = std::string("../uuids/") + devCacheUUID + ".plist";
        std::string symlinkSource = std::string("caches/names/") + devCacheName + ".plist";

        aarEncoder.addFile(plistPath, fileStream.span());
        aarEncoder.addSymLink(symlinkSource, symlinkTarget);
    }

    ByteStream outputStream(allocator);
    aarEncoder.encode(outputStream);
    std::copy(outputStream.begin(), outputStream.end(), std::back_insert_iterator(atlasData));
}

void SharedCacheBuilder::computeCacheHeaders()
{
    Timer::Scope timedScope(this->config, "computeCacheHeaders time");

    // Content for all subcaches
    __block uint32_t osVersion                  = 0;
    __block uint32_t altPlatform                = 0;
    __block uint32_t altOsVersion               = 0;

    // Content for the first (main) subCache only
    CacheVMAddress   dyldInCacheUnslidAddr      = CacheVMAddress(0ULL);
    CacheVMAddress   dyldInCacheEntryUnslidAddr = CacheVMAddress(0ULL);

    {
        // look for libdyld.dylib and record OS verson info into cache header
        for ( const CacheDylib& cacheDylib : this->cacheDylibs ) {
            if ( endsWith(cacheDylib.installName, "/libdyld.dylib") ) {
                cacheDylib.inputHdr->platformAndVersions().unzip(^(mach_o::PlatformAndVersions pvs) {
                    if ( pvs.platform == options.platform ) {
                        osVersion = pvs.minOS.value();
                    }
                    else {
                        altPlatform = pvs.platform.value();
                        altOsVersion = pvs.minOS.value();
                    }
                });
            }
            else if ( cacheDylib.installName == "/usr/lib/dyld" ) {
                // record in header where dyld is located in cache
                dyldInCacheUnslidAddr = cacheDylib.cacheLoadAddress;
                uint64_t dyldEntryOffset;
                bool     usesCRT;
                if ( cacheDylib.cacheHdr->getEntry(dyldEntryOffset, usesCRT) ) {
                    // the "pc" value in the LC_UNIXTHREAD was adjusted when dyld was placed in the cache
                    dyldInCacheEntryUnslidAddr = dyldInCacheUnslidAddr + VMOffset(dyldEntryOffset);
                }
            }
        }
    }

    for ( SubCache& subCache : this->subCaches )
        subCache.writeCacheHeader(this->options, this->config, this->cacheDylibs,
                                  osVersion, altPlatform, altOsVersion);

    // Fill in info for the main caches.  This must be after addCacheHeaderImageInfo().
    for ( SubCache& subCache : this->subCaches ) {
        if ( subCache.isMainCache() )  {
            subCache.addMainCacheHeaderInfo(this->options, this->config,
                                            this->cacheDylibs,
                                            this->totalVMSize, getMaxSlide(),
                                            dyldInCacheUnslidAddr, dyldInCacheEntryUnslidAddr,
                                            this->dylibTrieOptimizer,
                                            this->objcOptimizer, this->swiftOptimizer,
                                            this->patchTableOptimizer, this->functionVariantsOptimizer,
                                            this->prebuiltLoaderBuilder, this->prewarmingOptimizer);
            continue;
        }

        if ( subCache.isSymbolsCache() )
            subCache.addSymbolsCacheHeaderInfo(this->unmappedSymbolsOptimizer);
    }
}

void SharedCacheBuilder::codeSign()
{
    Timer::Scope timedScope(this->config, "codeSign time");

    // The first subCache has the UUIDs of all the others in its cache header.
    // We need to compute those first before measuring the first subCache

    // FIXME: Propagate errors
    Diagnostics diag;

    // Note we don't do this in parallel, as we already loop over the pages in parallel
    for ( SubCache& subCache : this->subCaches ) {
        // Skip main caches.  We'll do them later
        if ( subCache.isMainCache() )
            continue;
        subCache.codeSign(diag, this->options, this->config);
        assert(!diag.hasError());
    }

    for ( SubCache& mainSubCache : this->subCaches ) {
        if ( !mainSubCache.isMainCache() )
            continue;

        // Copy UUIDS from sub caches
        Chunk&               mainCacheHeaderChunk   = *mainSubCache.cacheHeader.get();
        dyld_cache_header*   mainCacheHeader        = (dyld_cache_header*)mainCacheHeaderChunk.subCacheBuffer;
        dyld_subcache_entry* subCacheEntries        = (dyld_subcache_entry*)((uint8_t*)mainCacheHeaderChunk.subCacheBuffer + mainCacheHeader->subCacheArrayOffset);

        if ( !mainSubCache.subCaches.empty() ) {
            for ( uint32_t index = 0; index != mainSubCache.subCaches.size(); ++index ) {
                const SubCache* subCache = mainSubCache.subCaches[index];
                assert(subCache->isSubCache() || subCache->isStubsCache());

                const Chunk&             subCacheHeaderChunk   = *subCache->cacheHeader.get();
                const dyld_cache_header* subCacheHeader        = (dyld_cache_header*)subCacheHeaderChunk.subCacheBuffer;
                memcpy(subCacheEntries[index].uuid, subCacheHeader->uuid, sizeof(subCacheHeader->uuid));
            }
        }

        // Add the locals if we have it
        if ( this->options.localSymbolsMode == LocalSymbolsMode::unmap ) {
            for ( SubCache& subCache : this->subCaches ) {
                if ( !subCache.isSymbolsCache() )
                    continue;

                const Chunk&             subCacheHeaderChunk   = *subCache.cacheHeader.get();
                const dyld_cache_header* subCacheHeader        = (dyld_cache_header*)subCacheHeaderChunk.subCacheBuffer;
                memcpy(mainCacheHeader->symbolFileUUID, subCacheHeader->uuid, sizeof(subCacheHeader->uuid));
            }
        }

        // Codesign the main cache now that all its subCaches have been updated in its header
        mainSubCache.codeSign(diag, this->options, this->config);
        assert(!diag.hasError());
    }
}

//
// MARK: --- SharedCacheBuilder other methods ---
//

static const std::string cdHashToString(const uint8_t hash[20])
{
    char buff[48];
    for (int i = 0; i < 20; ++i)
        snprintf(&buff[2*i], sizeof(buff), "%2.2x", hash[i]);
    return buff;
}

std::span<const std::string_view> SharedCacheBuilder::getEvictedDylibs() const
{
    return this->evictedDylibs;
}

std::string_view SharedCacheBuilder::getSwiftPrespecializedDylibBuildError() const
{
    return swiftPrespecializedDylibBuildError;
}

void SharedCacheBuilder::getResults(std::vector<CacheBuffer>& results, std::vector<std::byte>& atlas) const
{
    for ( const SubCache& subCache : this->subCaches ) {
        CacheBuffer buffer;
        buffer.bufferData = subCache.buffer;
        buffer.bufferSize = subCache.bufferSize;

        buffer.cdHash = cdHashToString(subCache.cdHash);
        if ( this->config.codeSign.mode == CodeSign::Mode::agile )
            buffer.agilecdHash = cdHashToString(subCache.agilecdHash);
        buffer.uuid   = subCache.uuidString;

        buffer.cacheFileSuffix = subCache.fileSuffix;

        buffer.usedByCustomerConfig = subCache.shouldKeepCache(false, true);
        buffer.usedByDevelopmentConfig = subCache.shouldKeepCache(true, false);

        results.push_back(std::move(buffer));
        atlas = std::move(this->atlasData);
    }
}

std::string SharedCacheBuilder::getMapFileBuffer() const
{
    std::string result;
    result.reserve(256*1024);

    for ( const SubCache& subCache : this->subCaches ) {
        for ( const Region& region : subCache.regions ) {
            const char* prot = "";
            switch ( region.kind ) {
                case Region::Kind::text:
                    prot = "EX";
                    break;
                case Region::Kind::tproConst:
                case Region::Kind::data:
                case Region::Kind::dataConst:
                case Region::Kind::tproAuthConst:
                case Region::Kind::auth:
                case Region::Kind::authConst:
                    prot = "RW";
                    break;
                case Region::Kind::readOnly:
                case Region::Kind::linkedit:
                    prot = "RO";
                    break;
                case Region::Kind::unmapped:
                case Region::Kind::codeSignature:
                case Region::Kind::dynamicConfig:
                case Region::Kind::numKinds:
                    continue;
            }
            uint64_t vmAddr = region.subCacheVMAddress.rawValue();
            uint64_t vmSize = region.subCacheVMSize.rawValue();

            char lineBuffer[256];
            if ( vmSize > 1024*1024 )
                snprintf(lineBuffer, sizeof(lineBuffer), "mapping  %s %4lluMB 0x%0llX -> 0x%0llX\n", prot, vmSize/(1024*1024), vmAddr, vmAddr+vmSize);
            else
                snprintf(lineBuffer, sizeof(lineBuffer), "mapping  %s %4lluKB 0x%0llX -> 0x%0llX\n", prot, vmSize/1024,        vmAddr, vmAddr+vmSize);
            result += lineBuffer;
        }
    }

    // TODO:  add linkedit breakdown
    result += "\n\n";

    for ( const CacheDylib& cacheDylib : this->cacheDylibs ) {
        result += std::string(cacheDylib.installName) + "\n";
        for ( const DylibSegmentChunk& segmentChunk : cacheDylib.segments ) {
            const char* name = segmentChunk.segmentName.data();
            uint64_t vmAddr = segmentChunk.cacheVMAddress.rawValue();
            uint64_t vmSize = segmentChunk.cacheVMSize.rawValue();

            char lineBuffer[256];
            snprintf(lineBuffer, sizeof(lineBuffer), "\t%16s 0x%08llX -> 0x%08llX\n", name, vmAddr, vmAddr + vmSize);
            result += lineBuffer;
        }
        result += "\n";
    }

    return result;
}

// MRM map file generator
std::string SharedCacheBuilder::generateJSONMap(std::string_view disposition,
                                                const SubCache& mainSubCache) const
{
    uint64_t baseAddress = this->config.layout.cacheBaseAddress.rawValue();

    assert(mainSubCache.isMainCache());

    json::Node cacheNode;

    cacheNode.map["version"].value = "1";
    cacheNode.map["disposition"].value = disposition;
    cacheNode.map["arch"].value = this->options.arch.name();
    cacheNode.map["platform"].value = mach_o::Platform(this->options.platform).name();
    cacheNode.map["base-address"].value = json::hex(baseAddress);
    cacheNode.map["uuid"].value = mainSubCache.uuidString;

    json::Node imagesNode;
    for ( const CacheDylib& cacheDylib : this->cacheDylibs ) {
        json::Node imageNode;
        imageNode.map["path"].value = cacheDylib.installName;
        uuid_t uuid;
        if ( cacheDylib.cacheHdr->getUuid(uuid) ) {
            uuid_string_t uuidStr;
            uuid_unparse(uuid, uuidStr);
            imageNode.map["uuid"].value = uuidStr;
        }

        __block json::Node segmentsNode;
        cacheDylib.cacheHdr->forEachSegment(^(const Header::SegmentInfo &info, bool &stop) {
            json::Node segmentNode;
            segmentNode.map["name"].value = info.segmentName;
            segmentNode.map["start-vmaddr"].value = json::hex(info.vmaddr);
            segmentNode.map["end-vmaddr"].value = json::hex(info.vmaddr + info.vmsize);

            // Add sections in verbose mode
            segmentsNode.array.push_back(segmentNode);
        });
        imageNode.map["segments"] = segmentsNode;
        imagesNode.array.push_back(imageNode);
    }

    cacheNode.map["images"] = imagesNode;

    std::stringstream stream;
    printJSON(cacheNode, 0, stream);

    return stream.str();
}

std::string SharedCacheBuilder::developmentLoggingPrefix() const
{
    // On universal caches, we need to add the .development to the end of the prefix generated
    // earlier.  In all other cases, the logging prefix is correct
    switch ( this->options.kind ) {
        case CacheKind::development:
            return this->options.logPrefix;
        case CacheKind::universal:
            return this->options.logPrefix + ".development";
    }
}

std::string SharedCacheBuilder::customerLoggingPrefix() const
{
    // The customer logging prefix is already correct on all cache kinds
    return this->options.logPrefix;
}

std::string SharedCacheBuilder::developmentJSONMap(std::string_view disposition) const
{
    for ( const SubCache& subCache : this->subCaches ) {
        if ( subCache.isMainDevelopmentCache() )
            return this->generateJSONMap(disposition, subCache);
    }

    assert("Expected main dev cache");
    return "";
}

std::string SharedCacheBuilder::customerJSONMap(std::string_view disposition) const
{
    for ( const SubCache& subCache : this->subCaches ) {
        if ( subCache.isMainCustomerCache() )
            return this->generateJSONMap(disposition, subCache);
    }

    return "";
}

std::string SharedCacheBuilder::developmentCacheUUID() const
{
    for ( const SubCache& subCache : this->subCaches ) {
        if ( subCache.isMainDevelopmentCache() )
            return subCache.uuidString;
    }

    assert("Expected main dev cache");
    return "";
}

std::string SharedCacheBuilder::customerCacheUUID() const
{
    for ( const SubCache& subCache : this->subCaches ) {
        if ( subCache.isMainCustomerCache() )
            return subCache.uuidString;
    }

    return "";
}

void SharedCacheBuilder::warning(const char *format, ...)
{
    va_list list;
    va_start(list, format);
    _SIMPLE_STRING buffer = _simple_salloc();
    _simple_vsprintf(buffer, format, list);
    this->warnings.push_back(_simple_string(buffer));
    _simple_sfree(buffer);
    va_end(list);

}

__attribute__((used))
void SharedCacheBuilder::debug(const char* installName) const
{
    for ( const CacheDylib& dylib : this->cacheDylibs ) {
        if ( dylib.installName == installName ) {
            fprintf(stderr, "Found %s\n", installName);
            for ( const DylibSegmentChunk& segment : dylib.segments ) {
                fprintf(stderr, "%16s, VM 0x%llx -> 0x%llx, file 0x%llx -> 0x%llx\n",
                        segment.segmentName.data(),
                        segment.cacheVMAddress.rawValue(), segment.cacheVMAddress.rawValue() + segment.cacheVMSize.rawValue(),
                        segment.subCacheFileOffset.rawValue(), segment.subCacheFileOffset.rawValue() + segment.inputFileSize.rawValue());
            }
            return;
        }
    }

    fprintf(stderr, "Didn't find a dylib with install name: %s\n", installName);
}

// This name is used only to create a placeholder input file and determine the library order.
const std::string_view swiftPrespecializedDylibInstallName = "/usr/lib/libswiftPrespecialized.dylib";

bool SharedCacheBuilder::shouldBuildSwiftPrespecializedDylib()
{
    if ( options.platform == Platform::driverKit )
        return false;

    if ( options.platform.isExclaveKit() )
        return false;

    // build the dylib, only if the order file is defined
    if ( options.swiftGenericMetadataFile.empty() )
        return false;

    // check if the metadata builder is available
#if !BUILDING_CACHE_BUILDER_UNIT_TESTS && !BUILDING_SIM_CACHE_BUILDER
    if ( swift_externalMetadataBuilder_create == nullptr )
        return false;
#endif // !BUILDING_CACHE_BUILDER_UNIT_TESTS

    return true;
}

Error SharedCacheBuilder::buildSwiftPrespecializedDylibJSON()
{
#if !BUILDING_CACHE_BUILDER_UNIT_TESTS && !BUILDING_SIM_CACHE_BUILDER
    Timer::Scope timedScope(this->config, "buildSwiftPrespecializedDylibJSON time");

    SwiftExternalMetadataBuilder* builder = swift_externalMetadataBuilder_create(options.platform.value(), options.arch.name());
    if ( !builder )
        return Error("swift_externalMetadataBuilder_create failed");

    for ( const CacheDylib& dylib : this->cacheDylibs ) {
        if ( dylib.inputHdr == nullptr ) continue;

        // TODO: rdar://132262275 (dyld shared cache builder should tell Swift Metadata builder also about dyld)
        if ( dylib.inputHdr->isDylinker() ) continue;

        if ( const char* err = swift_externalMetadataBuilder_addDylib(builder, dylib.inputHdr->installName(),
                (const struct mach_header*)dylib.inputHdr, dylib.inputFile->size) )
            return Error("swift_externalMetadataBuilder_addDylib failed: %s", err);
    }

    if ( const char* err = swift_externalMetadataBuilder_readNamesJSON(builder, options.swiftGenericMetadataFile.c_str()) )
        return Error("swift_externalMetadataBuilder_readNamesJSON failed: %s", err);

    if ( const char* err = swift_externalMetadataBuilder_buildMetadata(builder) )
        return Error("swift_externalMetadataBuilder_buildMetadata failed: %s", err);

    if ( const char* json = swift_externalMetadataBuilder_getMetadataJSON(builder) )
        swiftPrespecializedDylibJSON = json;
    else
        return Error("swift_externalMetadataBuilder_getMetadataJSON returned an empty JSON");

    const std::string_view placeholderVersion = R"("platformVersion": "1.0")";
    // Patch platformVersion if it's 1.0 until rdar://122585868 is fixed
    if ( auto pos = swiftPrespecializedDylibJSON.find(placeholderVersion);
            pos != swiftPrespecializedDylibJSON.npos ) {

        __block mach_o::Version32 newMinOS;
        // determine new deployment target based on dyld's version
        for ( const InputFile& inputFile : allInputFiles ) {
            if ( !inputFile.mf )
                continue;

            if ( !endsWith(inputFile.path, "dyld") )
                continue;

            ((Header*)inputFile.mf)->platformAndVersions().unzip(^(mach_o::PlatformAndVersions pvs) {
                if ( pvs.platform == options.platform )
                    newMinOS = pvs.minOS;
            });
            break;
        }

        if ( newMinOS > mach_o::Version32(1, 0) ) {
            char verStr[32];
            newMinOS.toString(verStr);
            std::string newVersion = "\"platformVersion\": \"";
            newVersion += verStr;
            newVersion += "\"";

            swiftPrespecializedDylibJSON.replace(pos, placeholderVersion.size(), newVersion);
        }
    }

    swift_externalMetadataBuilder_destroy(builder);

    if ( options.debug ) {
        std::string path;
        if ( const char* dir = getenv("TMPDIR") )
            path = dir;
        if ( path.empty() )
            path = "/tmp";
        path += "/swift-prespecialized.json-XXXXXX";

        int outFileFd = mkstemp(path.data());
        if ( outFileFd != -1 ) {
            write(outFileFd, swiftPrespecializedDylibJSON.data(), swiftPrespecializedDylibJSON.size());
        }
    }
#endif // !BUILDING_CACHE_BUILDER_UNIT_TESTS

    return Error::none();
}

bool SharedCacheBuilder::reserveSwiftPrespecializedInputFile()
{
    if ( !shouldBuildSwiftPrespecializedDylib() )
        return false;

    InputFile inputFile;
    inputFile.mf = nullptr;
    inputFile.inode = 0;
    inputFile.mtime = 0;
    inputFile.path = swiftPrespecializedDylibInstallName;
    allInputFiles.push_back(std::move(inputFile));
    cacheDylibs.push_back(CacheDylib(swiftPrespecializedDylibInstallName));
    return true;
}

Error SharedCacheBuilder::createSwiftPrespecializedDylib()
{
    if ( !shouldBuildSwiftPrespecializedDylib() )
        return Error::none();

    if ( Error err = buildSwiftPrespecializedDylibJSON() )
        return err;

    Timer::Scope timedScope(this->config, "createSwiftPrespecializedDylib time");

    InputFile* inputFile = nullptr;
    if ( allInputFiles.empty() || allInputFiles.back().path != swiftPrespecializedDylibInstallName )
        return Error("missing input file placeholder for Swift prespecialized dylib");
    inputFile = &allInputFiles.back();

    std::vector<const char*> dylibsList;
    // the dylib list needs to be in order of objc dylibs
    for ( const CacheDylib* dylib : this->objcOptimizer.objcDylibs )
        dylibsList.push_back(CString::dup(dylib->installName).c_str());

    // TODO: support in-memory file buffer
    std::string path;
    if ( const char* dir = getenv("TMPDIR") )
        path = dir;
    if ( path.empty() )
        path = "/tmp";
    path += "/libswiftPrespecialized.dylib-XXXXXX";

    int outFileFd = mkstemp(path.data());
    if ( outFileFd == -1 )
        return Error("couldn't create a temporary file for Swift prespecialized dylib: %s", (const char*)strerror(errno));

    close(outFileFd);
    if ( const char* err = ldMakeDylibFromJSON(swiftPrespecializedDylibJSON, dylibsList, path.c_str()) )
        return Error("%s", err);

    // cleanup dylibs list
    for ( const char* str : dylibsList )
        free((void*)str);

    // re-open output file
    outFileFd = open(path.c_str(), O_RDONLY);
    if ( outFileFd < 0 )
        return Error("could not open swift dylib file because: %s", (const char*)strerror(errno));

    struct stat stat_buf;
    if (  fstat(outFileFd, &stat_buf) == -1 )
        return Error("could not stat swift dylib file because: %s", (const char*)strerror(errno));

    vm_size_t bufferSize = stat_buf.st_size;
    void* buffer = mmap(nullptr, bufferSize, PROT_READ, MAP_FILE | MAP_SHARED, outFileFd, 0);
    if ( buffer == MAP_FAILED ) {
        // Failed to mmap the file
        return Error("could not mmap swift dylib file because: %s", (const char*)strerror(errno));
    }

    Diagnostics diag;
    uint64_t    sliceOffset = 0;
    inputFile->mf = MachOFile::compatibleSlice(diag, sliceOffset, inputFile->size, buffer, bufferSize, path.data(),
                                               this->options.platform, /* isOSBinary */ false,
                                               this->options.gradedArchs);
    if ( diag.hasError() )
        return Error("%s", diag.errorMessageCStr());

    // recreate cache dylib at the reserved slot
    auto cacheDylibIt = std::find_if(cacheDylibs.begin(), cacheDylibs.end(), [](CacheDylib& dylib) {
            return dylib.inputHdr == nullptr && dylib.installName == swiftPrespecializedDylibInstallName;
    });
    if ( cacheDylibIt == cacheDylibs.end() )
        return Error("missing cache dylib slot for Swift prespecialized dylib");

    // save previously computed cache index
    uint32_t index = cacheDylibIt->cacheIndex;
    // recreate cache dylib with the updated input file
    *cacheDylibIt = CacheDylib(*inputFile);
    cacheDylibIt->cacheIndex = index;
    // rdar://122906481 (Shared cache builder - explicitly model dylibs without a need for a patch table)
    cacheDylibIt->needsPatchTable = false;
    this->swiftPrespecializedDylib = &*cacheDylibIt;

    // sanity check Swift dylib compatibility
    __block Error err = Error::none();
    inputFile->mf->withFileLayout(diag, ^(const mach_o::Layout& layout) {
        mach_o::SplitSeg splitSeg(layout);

        if ( !splitSeg.isV2() )
            err = Error("Swift prespecialized dylib must use split seg V2");
    });
    if ( !inputFile->mf->hasChainedFixups() )
        err = Error("Swift prespecialized dylib must use chained fixups");

    return std::move(err);
}
