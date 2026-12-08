# libdyld.cmake - /usr/lib/system/libdyld.dylib from dyld-1335 (dyld4), included by src/Libraries/libSystem/libdyld on x86_64
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# libdyld binds to the other /usr/lib/system components as Apple's does, so it
# links against the umbrella's first-round link stubs, and the components link
# against it in the second round. The libSystem split reads libdyld's exported
# names from libdyld4_static, which needs no link.
include(${CMAKE_CURRENT_LIST_DIR}/common.cmake)

set(LIBDYLD4_SRCS
    common/Diagnostics.cpp common/DyldSharedCache.cpp common/FileManager.cpp
    common/MachOFile.cpp common/MachOLayout.cpp common/MachOLoaded.cpp
    common/ProcessAtlas.cpp common/SafeVMPrimitives.cpp common/TargetPolicy.cpp
    common/Utilities.cpp
    libdyld/dyld_process_info.cpp libdyld/dyld_process_info_notify.cpp
    libdyld/libdyldGlue.cpp libdyld/LibSystemHelpers.cpp libdyld/ThreadLocalVariables.cpp
    libdyld/utils.cpp libdyld/threadLocalHelpers.s
    libdyld_introspection/dyld_introspection.cpp
    lsl/Allocator.cpp lsl/CRC32c.cpp lsl/PVLEInt64.cpp
    mach_o/Architecture.cpp mach_o/Error.cpp mach_o/ExportsTrie.cpp mach_o/Header.cpp
    mach_o/Image.cpp mach_o/Misc.cpp mach_o/Platform.cpp mach_o/Policy.cpp
    mach_o/Symbol.cpp mach_o/Version32.cpp mach_o/Version64.cpp mach_o/ChainedFixups.cpp
    mach_o/Fixups.cpp mach_o/RebaseOpcodes.cpp mach_o/BindOpcodes.cpp
    mach_o/FunctionStarts.cpp mach_o/CompactUnwind.cpp mach_o/NListSymbolTable.cpp
    mach_o/LoggingStub.cpp mach_o/GradedArchitectures.cpp mach_o/Universal.cpp
    mach_o/SplitSeg.cpp mach_o/DataInCode.cpp mach_o/ObjC.cpp mach_o/FunctionVariants.cpp
    mach_o/Instructions.cpp mach_o/LinkerOptimizationHints.cpp mach_o/DwarfDebug.cpp
    mach_o/Archive.cpp)
list(TRANSFORM LIBDYLD4_SRCS PREPEND ${D4}/)

add_darwin_object_library(libdyld4_objects MACOSX_VERSION_MIN 26.5)
target_sources(libdyld4_objects PRIVATE ${LIBDYLD4_SRCS}
    ${PD_DYLD4_DIR}/pd_dyld4_glue.c
    ${PD_DYLD4_DIR}/pd_libdyld4_extras.c
    # the Block runtime stays in libdyld, PureDarwin has no libsystem_blocks
    ${CMAKE_SOURCE_DIR}/src/Libraries/libSystem/libdispatch/src/BlocksRuntime/data.c
    ${CMAKE_SOURCE_DIR}/src/Libraries/libSystem/libdispatch/src/BlocksRuntime/runtime.c)
set_source_files_properties(${D4}/libdyld/threadLocalHelpers.s
    PROPERTIES LANGUAGE ASM COMPILE_FLAGS "-x assembler-with-cpp")
pd_dyld4_target(libdyld4_objects)
target_compile_definitions(libdyld4_objects PRIVATE BUILDING_LIBDYLD=1)

# the same objects as an archive, the split's list of what libdyld owns
add_darwin_static_library(libdyld4_static)
target_sources(libdyld4_static PRIVATE $<TARGET_OBJECTS:libdyld4_objects>)

set(_ld4_stubs ${CMAKE_BINARY_DIR}/src/Libraries/libSystem/stub/link-stubs)
set(_ld4_needs
    libsystem_kernel libsystem_platform libsystem_pthread libsystem_malloc libsystem_c
    libdispatch libsystem_trace libxpc libcompiler_rt libcorecrypto)

add_darwin_shared_library(libdyld
    MACOSX_VERSION_MIN 26.5
    INSTALL_NAME /usr/lib/system/libdyld.dylib)
target_sources(libdyld PRIVATE $<TARGET_OBJECTS:libdyld4_objects>)
add_dependencies(libdyld libSystem_link_stubs libcxxabi_static_build libcxx_static_build CrashReporterClient)
foreach(_c ${_ld4_needs})
    target_link_options(libdyld PRIVATE -Wl,-upward_library,${_ld4_stubs}/${_c}.dylib)
endforeach()
target_link_options(libdyld PRIVATE
    -Wl,-umbrella,System
    -Wl,-no_warn_unused_dylibs
    # gCRAnnotations is hidden, libdyld reports through its own copy
    -Wl,-force_load,$<TARGET_FILE:CrashReporterClient>
    -Wl,-load_hidden,$<TARGET_FILE:libcxxabi_static>
    -Wl,-load_hidden,$<TARGET_FILE:libcxx_static>
    -Wl,-unexported_symbol,__ZNSt3*
    -compatibility_version 1.0.0
    -current_version 1335
    -Wl,-fixup_chains
    -Wl,-dead_strip)
# __TPRO_CONST is a second writable segment, a shared cache takes that only with split seg v2,
# which ld64 writes for x86_64 macOS once a symbol move list is given, an empty one moves nothing
file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/libdyld-no-moves.txt "")
target_link_options(libdyld PRIVATE -Wl,-move_to_rw_segment,__DATA,${CMAKE_CURRENT_BINARY_DIR}/libdyld-no-moves.txt)

install(TARGETS libdyld LIBRARY DESTINATION usr/lib/system COMPONENT BaseSystem)
