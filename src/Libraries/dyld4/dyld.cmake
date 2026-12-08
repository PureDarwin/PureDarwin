# dyld.cmake - /usr/lib/dyld from dyld-1335 (dyld4), without a shared cache, included by src/Libraries/dyld on x86_64
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
include(${CMAKE_CURRENT_LIST_DIR}/common.cmake)

set(DYLD4_MACH_O_SRCS
    Architecture.cpp Archive.cpp BindOpcodes.cpp ChainedFixups.cpp CompactUnwind.cpp
    DataInCode.cpp DwarfDebug.cpp Error.cpp ExportsTrie.cpp Fixups.cpp FunctionStarts.cpp
    FunctionVariants.cpp GradedArchitectures.cpp Header.cpp Image.cpp Instructions.cpp
    LinkerOptimizationHints.cpp LoggingStub.cpp Misc.cpp NListSymbolTable.cpp ObjC.cpp
    Platform.cpp Policy.cpp RebaseOpcodes.cpp SplitSeg.cpp Symbol.cpp Universal.cpp
    Version32.cpp Version64.cpp)
list(TRANSFORM DYLD4_MACH_O_SRCS PREPEND ${D4}/mach_o/)

set(DYLD4_SRCS
    common/AAREncoder.cpp common/CachePatching.cpp common/Cksum.cpp common/Diagnostics.cpp
    common/DyldSharedCache.cpp common/FileManager.cpp common/MachOAnalyzer.cpp
    common/MachOFile.cpp common/MachOLayout.cpp common/MachOLoaded.cpp
    common/MetadataVisitor.cpp common/MurmurHash.cpp common/ObjCVisitor.cpp
    common/OptimizerSwift.cpp common/PerfectHash.cpp common/ProcessAtlas.cpp
    common/PropertyList.cpp common/SwiftVisitor.cpp common/TargetPolicy.cpp
    common/Utilities.cpp
    dyld/DyldAPIs.cpp dyld/DyldDelegates.cpp dyld/dyldMain.cpp dyld/DyldProcessConfig.cpp
    dyld/DyldRuntimeState.cpp dyld/ExternallyViewableState.cpp dyld/glue.c
    dyld/JustInTimeLoader.cpp dyld/Loader.cpp dyld/PrebuiltLoader.cpp dyld/PrebuiltObjC.cpp
    dyld/PrebuiltSwift.cpp dyld/PremappedLoader.cpp dyld/RemoteNotificationResponder.cpp
    dyld/SharedCacheRuntime.cpp dyld/Tracing.cpp
    libdyld_introspection/dyld_introspection.cpp
    lsl/Allocator.cpp lsl/CRC32c.cpp lsl/PVLEInt64.cpp
    dyld/dyldStartup.s lsl/ProtectedStack.s)
list(TRANSFORM DYLD4_SRCS PREPEND ${D4}/)

add_darwin_object_library(dyld4_objects MACOSX_VERSION_MIN 26.5)
target_sources(dyld4_objects PRIVATE ${DYLD4_SRCS} ${DYLD4_MACH_O_SRCS}
    ${PD_DYLD4_DIR}/pd_dyld4_glue.c ${PD_DYLD4_DIR}/pd_dyld4_dyld_glue.c ${PD_DYLD4_DIR}/pd_dyld4_malloc.cpp)
set_source_files_properties(${D4}/dyld/dyldStartup.s ${D4}/lsl/ProtectedStack.s
    PROPERTIES LANGUAGE ASM COMPILE_FLAGS "-x assembler-with-cpp")
pd_dyld4_target(dyld4_objects)
target_compile_definitions(dyld4_objects PRIVATE BUILDING_DYLD=1)

# /usr/lib/dyld: the dyld4 objects over the static libSystem archives, as dyld's xcconfig links it
add_darwin_executable(dyld MACOSX_VERSION_MIN 26.5)
target_sources(dyld PRIVATE $<TARGET_OBJECTS:dyld4_objects>)
add_dependencies(dyld libsystem_kernel_static corecrypto_static CrashReporterClient libplatform_static
    libc_static libc_internal_static pthread_static libcxxabi_static_build libcxx_static_build)
# libsystem_kernel without _libc_funcptr.c: that member has strcmp, memcpy and
# friends as trampolines through a table libSystem fills, and dyld calls them
# before it has even rebased itself. libplatform has the real ones.
set(_d4_kernel_a ${CMAKE_CURRENT_BINARY_DIR}/libsystem_kernel_dyld.a)
add_custom_command(OUTPUT ${_d4_kernel_a}
    COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:libsystem_kernel_static> ${_d4_kernel_a}
    COMMAND ${CMAKE_AR} d ${_d4_kernel_a} _libc_funcptr.c.o
    COMMAND ${CMAKE_RANLIB} ${_d4_kernel_a}
    DEPENDS libsystem_kernel_static
    VERBATIM)
add_custom_target(dyld4_kernel_archive DEPENDS ${_d4_kernel_a})
add_dependencies(dyld dyld4_kernel_archive)
target_link_libraries(dyld PRIVATE
    $<TARGET_FILE:libplatform_static>
    ${_d4_kernel_a}
    $<TARGET_FILE:pthread_static>
    $<TARGET_FILE:libc_static>
    $<TARGET_FILE:libc_internal_static>
    ${CMAKE_BINARY_DIR}/src/Libraries/libSystem/libsystem_kernel/syscalls.a
    $<TARGET_FILE:corecrypto_static>
    $<TARGET_FILE:CrashReporterClient>
    $<TARGET_FILE:libcxxabi_static>
    $<TARGET_FILE:libcxx_static>)
target_link_options(dyld PRIVATE
    -nostdlib
    -e __dyld_start
    -Wl,-exported_symbol,__dyld_start
    -Wl,-exported_symbol,_lldb_image_notifier
    -Wl,-exported_symbol,_dyld_all_image_infos
    -Wl,-dylinker
    -Wl,-dylinker_install_name,/usr/lib/dyld
    -Wl,-fixup_chains
    -Wl,-data_const
    -Wl,-dead_strip)

install(TARGETS dyld RUNTIME DESTINATION usr/lib COMPONENT BaseSystem)
