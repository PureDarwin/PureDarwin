# CMakeLists.txt - pd-cache-builder, dyld-1335's shared cache builder as a Linux host tool, and dyld_shared_cache_util
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
cmake_minimum_required(VERSION 3.20)
project(pd_cache_builder C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# Apple builds the builder with its asserts live, the release flags would drop them
set(CMAKE_CXX_FLAGS_RELEASE "-O2")

set(PD_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../..)
set(D4 ${PD_ROOT}/src/Libraries/dyld4/upstream)

find_package(OpenSSL REQUIRED COMPONENTS Crypto)
find_package(SQLite3 REQUIRED)
find_library(BLOCKS_RUNTIME BlocksRuntime REQUIRED)
find_path(BLOCKS_INCLUDE Block.h REQUIRED)
find_package(Threads REQUIRED)

# the libslc_builder target of dyld.xcodeproj, its ObjC JSON reader replaced
set(BUILDER_SOURCES
    ${D4}/common/AAREncoder.cpp ${D4}/common/Algorithm.cpp ${D4}/common/CachePatching.cpp ${D4}/common/Cksum.cpp
    ${D4}/common/Diagnostics.cpp ${D4}/common/DyldSharedCache.cpp ${D4}/common/FileManager.cpp ${D4}/common/MachOFile.cpp
    ${D4}/common/MachOLayout.cpp ${D4}/common/MachOLoaded.cpp ${D4}/common/MetadataVisitor.cpp ${D4}/common/MurmurHash.cpp
    ${D4}/common/ObjCVisitor.cpp ${D4}/common/OptimizerSwift.cpp ${D4}/common/PerfectHash.cpp ${D4}/common/ProcessAtlas.cpp
    ${D4}/common/PropertyList.cpp ${D4}/common/SwiftVisitor.cpp ${D4}/common/SymbolsCache.cpp ${D4}/common/TargetPolicy.cpp
    ${D4}/common/Utilities.cpp ${D4}/common/MachOAnalyzer.cpp
    ${D4}/cache_builder/ASLRTracker.cpp ${D4}/cache_builder/BuilderConfig.cpp ${D4}/cache_builder/BuilderFileSystem.cpp
    ${D4}/cache_builder/BuilderOptions.cpp ${D4}/cache_builder/CacheDylib.cpp ${D4}/cache_builder/Chunk.cpp
    ${D4}/cache_builder/Error.cpp ${D4}/cache_builder/IMPCaches.cpp ${D4}/cache_builder/NewAdjustDylibSegments.cpp
    ${D4}/cache_builder/NewSharedCacheBuilder.cpp ${D4}/cache_builder/Optimizers.cpp ${D4}/cache_builder/ParallelUtils.cpp
    ${D4}/cache_builder/SectionCoalescer.cpp ${D4}/cache_builder/SubCache.cpp ${D4}/cache_builder/Timer.cpp
    ${D4}/cache_builder/mrm_shared_cache_builder.cpp
    ${D4}/dyld/DyldDelegates.cpp ${D4}/dyld/DyldProcessConfig.cpp ${D4}/dyld/DyldRuntimeState.cpp
    ${D4}/dyld/JustInTimeLoader.cpp ${D4}/dyld/Loader.cpp ${D4}/dyld/PrebuiltLoader.cpp ${D4}/dyld/PrebuiltObjC.cpp
    ${D4}/dyld/PrebuiltSwift.cpp
    ${D4}/other-tools/FileUtils.cpp ${D4}/libdyld_introspection/dyld_introspection.cpp
    ${D4}/lsl/Allocator.cpp)
file(GLOB MACH_O_SOURCES ${D4}/mach_o/*.cpp ${D4}/lsl/CRC32c.cpp ${D4}/lsl/PVLEInt64.cpp ${D4}/mach_o_writer/*.cpp)

set(HOST_SOURCES pd_host_runtime.cpp pd_host_dyld_glue.cpp pd_json_reader.cpp)

add_library(pd_dyld_host STATIC ${BUILDER_SOURCES} ${MACH_O_SOURCES} ${HOST_SOURCES})
target_include_directories(pd_dyld_host PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${D4}/dyld ${D4}/common ${D4}/mach_o ${D4}/mach_o_writer ${D4}/lsl ${D4}/libdyld ${D4}/libdyld_introspection
    ${D4}/include ${D4}/include/mach-o ${D4}/cache_builder ${D4}/other-tools ${D4}/framework
    ${BLOCKS_INCLUDE})
target_compile_definitions(pd_dyld_host PUBLIC
    DYLD_VERSION=1335 __PUREDARWIN__=1 _DARWIN_C_SOURCE
    BUILDING_CACHE_BUILDER=1 BUILDING_MRM_CACHE_BUILDER=1 BUILDING_MACHO_WRITER=1)
target_compile_options(pd_dyld_host PUBLIC
    -fblocks -include ${CMAKE_CURRENT_SOURCE_DIR}/include/pd_host_compat.h
    -idirafter ${PD_ROOT}/tools/cctools/include
    -Wno-everything)
target_link_libraries(pd_dyld_host PUBLIC OpenSSL::Crypto SQLite::SQLite3 ${BLOCKS_RUNTIME} Threads::Threads)

add_executable(pd-cache-builder pd_cache_builder.cpp)
target_link_libraries(pd-cache-builder PRIVATE pd_dyld_host)

# the dyld_shared_cache_util target, its shared sources built again as the tool builds them
set(UTIL_SOURCES
    ${D4}/lsl/Allocator.cpp ${D4}/common/Algorithm.cpp ${D4}/common/CachePatching.cpp ${D4}/common/ClosureFileSystemPhysical.cpp
    ${D4}/common/Diagnostics.cpp ${D4}/dyld/DyldDelegates.cpp ${D4}/dyld/DyldProcessConfig.cpp ${D4}/dyld/DyldRuntimeState.cpp
    ${D4}/common/DyldSharedCache.cpp ${D4}/common/FileManager.cpp ${D4}/common/MachOAnalyzer.cpp ${D4}/common/MachOFile.cpp
    ${D4}/common/MachOLayout.cpp ${D4}/common/MachOLoaded.cpp ${D4}/common/MetadataVisitor.cpp ${D4}/common/ObjCVisitor.cpp
    ${D4}/common/OptimizerSwift.cpp ${D4}/common/PerfectHash.cpp ${D4}/common/SwiftVisitor.cpp ${D4}/common/MurmurHash.cpp
    ${D4}/common/ProcessAtlas.cpp ${D4}/common/TargetPolicy.cpp ${D4}/common/Utilities.cpp
    ${D4}/libdyld_introspection/dyld_introspection.cpp
    ${D4}/other-tools/SymbolicatedImage.cpp ${D4}/other-tools/dsc_extractor.cpp ${D4}/other-tools/dsc_iterator.cpp
    ${D4}/other-tools/dyld_shared_cache_util.cpp ${D4}/other-tools/make_obj_file.cpp ${D4}/other-tools/prune_trie.cpp)

add_executable(dyld_shared_cache_util ${UTIL_SOURCES} ${MACH_O_SOURCES} ${HOST_SOURCES})
target_include_directories(dyld_shared_cache_util PRIVATE $<TARGET_PROPERTY:pd_dyld_host,INTERFACE_INCLUDE_DIRECTORIES>)
target_compile_definitions(dyld_shared_cache_util PRIVATE DYLD_VERSION=1335 __PUREDARWIN__=1 _DARWIN_C_SOURCE BUILDING_SHARED_CACHE_UTIL=1)
target_compile_options(dyld_shared_cache_util PRIVATE
    -fblocks -include ${CMAKE_CURRENT_SOURCE_DIR}/include/pd_host_compat.h
    -idirafter ${PD_ROOT}/tools/cctools/include
    -ffunction-sections -fdata-sections -Wno-everything)
# the published sources reference functions the tool never calls, Apple's link dead strips them
target_link_options(dyld_shared_cache_util PRIVATE -Wl,--gc-sections)
target_link_libraries(dyld_shared_cache_util PRIVATE OpenSSL::Crypto SQLite::SQLite3 ${BLOCKS_RUNTIME} Threads::Threads)

install(TARGETS pd-cache-builder dyld_shared_cache_util RUNTIME DESTINATION bin)
