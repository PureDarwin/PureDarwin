# umbrella.cmake - libSystem.B.dylib as an umbrella over the /usr/lib/system dylibs
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#
# Each component is its own dylib under /usr/lib/system, linked -umbrella System,
# exporting its share of libSystem.exports and what the other components call
# of it, and libSystem.B.dylib holds the
# initializer and an LC_REEXPORT_DYLIB for each of them.
#
# The components call each other in cycles (libc needs the kernel, the kernel
# calls back into malloc), so they link in two rounds. The first links each one
# alone with -undefined dynamic_lookup, only as something to link against. The
# second links the real dylibs against the first round's.

set(_ls_split ${CMAKE_CURRENT_BINARY_DIR}/split)
set(_ls_stubs ${CMAKE_CURRENT_BINARY_DIR}/link-stubs)
set(_ls_out ${CMAKE_CURRENT_BINARY_DIR}/system)

# PD glue that used to sit in libSystem.B.dylib itself, built the same way
function(_pd_ls_glue name)
    add_darwin_static_library(${name})
    set_target_properties(${name} PROPERTIES EXCLUDE_FROM_ALL TRUE)
    target_sources(${name} PRIVATE ${ARGN})
    get_target_property(_copts ${name} COMPILE_OPTIONS)
    if(_copts)
        list(REMOVE_ITEM _copts -nostdinc)
        set_target_properties(${name} PROPERTIES COMPILE_OPTIONS "${_copts}")
    endif()
    target_compile_options(${name} PRIVATE -isysroot ${PUREDARWIN_MACOSX_SDK})
    target_include_directories(${name} PRIVATE
        ${CMAKE_SOURCE_DIR}/src/Libraries/XPC/launchd/System-compat
        ${CMAKE_SOURCE_DIR}/tools/cctools/include)
endfunction()

_pd_ls_glue(libSystem_glue_c
    pd_dirhelper.c
    pd_libSystem_compat.c
    pd_libSystem_additions.c
    ${CMAKE_SOURCE_DIR}/src/Libraries/dyld/pd_libc_common_storage.c)
_pd_ls_glue(libSystem_glue_sandbox
    ${CMAKE_SOURCE_DIR}/src/Libraries/XPC/launchd/pd_sandbox_check.c)
_pd_ls_glue(libSystem_glue_compiler_rt
    pd_chkstk_darwin.s)
# getsectiondata and friends, NXGetArchInfo*, the mach-o/utils.h helpers
_pd_ls_glue(libSystem_glue_macho
    ${CMAKE_SOURCE_DIR}/tools/cctools/libmacho/getsecbyname.c
    ${CMAKE_SOURCE_DIR}/tools/cctools/libmacho/get_end.c
    ${CMAKE_SOURCE_DIR}/tools/cctools/libmacho/arch.c
    ${CMAKE_SOURCE_DIR}/tools/cctools/libmacho/utils.c
    ${CMAKE_SOURCE_DIR}/tools/cctools/libmacho/swap.c)

# arm64 libc builds the x86 suffixed entry points under their plain names, and
# compiler-rt adds the cache maintenance calls a JIT needs
set(_ls_arch_public)
if(PUREDARWIN_ARM64)
    file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/libSystem.exports _ls_lines)
    list(FILTER _ls_lines INCLUDE REGEX "\\$(UNIX2003|INODE64|1050)$")
    list(TRANSFORM _ls_lines REPLACE "\\$(UNIX2003|INODE64|1050)$" "")
    list(APPEND _ls_lines _select _pselect _fstat _fstatat _fstatfs _getfsstat _getmntinfo
        _lstat _stat _statfs _readdir _glob _globfree
        __FE_DFL_ENV _fegetexceptflag _fesetround
        ___clear_cache _sys_icache_invalidate _sys_dcache_flush)
    if(PUREDARWIN_COMPILER_RT_PREFIX)
        list(APPEND _ls_lines ___powisf2)
    endif()
    list(REMOVE_DUPLICATES _ls_lines)
    list(JOIN _ls_lines "\n" _ls_lines)
    file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/libSystem.arm64.exports "${_ls_lines}\n")
    set(_ls_arch_public "public ${CMAKE_CURRENT_BINARY_DIR}/libSystem.arm64.exports\n")
endif()

# x86_64 has the 32-bit inode calls too, under the plain names
set(_ls_inode32)
if(TARGET libc_inode32_static)
    set(_ls_inode32 "archive $<TARGET_FILE:libc_inode32_static>\narchive $<TARGET_FILE:libc_internal_inode32_static>\n")
endif()

# Components in priority order: when two define the same name the first one
# exports it. That is also the umbrella's re-export order.
set(_ls_libs ${CMAKE_BINARY_DIR}/src/Libraries)
set(_ls_config
"component libsystem_platform
archive $<TARGET_FILE:libplatform_static>
component libsystem_kernel
archive $<TARGET_FILE:libsystem_kernel_static>
archive ${CMAKE_BINARY_DIR}/src/Libraries/libSystem/libsystem_kernel/syscalls.a
component libsystem_pthread
archive $<TARGET_FILE:pthread_full_static>
component libsystem_malloc
archive $<TARGET_FILE:libmalloc_static>
component libsystem_asl
archive $<TARGET_FILE:syslog_asl_static>
component libsystem_info
archive $<TARGET_FILE:XPC_libinfo_static>
component libsystem_c
archive $<TARGET_FILE:libc_static>
archive $<TARGET_FILE:libc_internal_static>
${_ls_inode32}archive $<TARGET_FILE:CrashReporterClient>
extra $<TARGET_FILE:libSystem_glue_c>
component libsystem_m
archive $<TARGET_FILE:openlibm_static>
component libdispatch
archive $<TARGET_FILE:libdispatch_static>
drop runtime.c.o
component libsystem_trace
archive $<TARGET_FILE:libsystem_trace_static>
component libsystem_darwin
archive $<TARGET_FILE:libdarwin_static>
component libsystem_notify
archive $<TARGET_FILE:XPC_notify_client_static>
archive $<TARGET_FILE:XPC_notifyd_mig_static>
archive $<TARGET_FILE:CrashReporterClient>
component libsystem_dnssd
archive $<TARGET_FILE:mDNSResponder_dnssd_static>
component libsystem_configuration
archive $<TARGET_FILE:libSystemConfiguration_static>
component libsystem_sandbox
archive $<TARGET_FILE:libsandbox_static>
extra $<TARGET_FILE:libSystem_glue_sandbox>
component libxpc
archive $<TARGET_FILE:XPC_libxpc_static>
archive $<TARGET_FILE:XPC_libxpc_objc_static>
archive $<TARGET_FILE:XPC_libnv_static>
archive $<TARGET_FILE:XPC_launchd_mig_static>
archive $<TARGET_FILE:CrashReporterClient>
component libcorecrypto
archive $<TARGET_FILE:corecrypto_static>
component libcommonCrypto
archive $<TARGET_FILE:commoncrypto_static>
drop pd_cc_digest_bridge.c.o
component libsystem_resolv
archive $<TARGET_FILE:libresolv_static>
component libmacho
extra $<TARGET_FILE:libSystem_glue_macho>
owner $<TARGET_FILE:libdyld4_static>
public ${CMAKE_CURRENT_SOURCE_DIR}/libSystem.exports
${_ls_arch_public}public ${CMAKE_CURRENT_SOURCE_DIR}/libSystem_init.exports
public ${CMAKE_SOURCE_DIR}/src/Libraries/libSystem/libc/scripts/legacy_alias.list
public ${CMAKE_SOURCE_DIR}/src/Libraries/libSystem/libsystem_kernel/Platforms/MacOSX/${PUREDARWIN_ARCH}/syscall.map
provider $<TARGET_FILE:CrashReporterClient>
provider $<TARGET_FILE:libcxxabi_static>
provider $<TARGET_FILE:libcxx_static>
")
set(_ls_components
    libsystem_platform libsystem_kernel libsystem_pthread libsystem_malloc
    libsystem_asl libsystem_info libsystem_c libsystem_m libdispatch
    libsystem_trace libsystem_darwin libsystem_notify libsystem_dnssd
    libsystem_configuration libsystem_sandbox libxpc libcorecrypto
    libcommonCrypto libsystem_resolv libmacho)
set(_ls_deps
    libplatform_static libsystem_kernel_static pthread_full_static libmalloc_static
    syslog_asl_static XPC_libinfo_static libc_static libc_internal_static
    CrashReporterClient openlibm_static libdispatch_static libsystem_trace_static
    libdarwin_static XPC_notify_client_static XPC_notifyd_mig_static
    mDNSResponder_dnssd_static libSystemConfiguration_static libsandbox_static
    XPC_libxpc_static XPC_libxpc_objc_static XPC_libnv_static XPC_launchd_mig_static
    corecrypto_static commoncrypto_static libresolv_static
    libSystem_glue_c libSystem_glue_sandbox libSystem_glue_compiler_rt libSystem_glue_macho)
if(TARGET libc_inode32_static)
    list(APPEND _ls_deps libc_inode32_static libc_internal_inode32_static)
endif()
set(_ls_dep_files)
foreach(_t ${_ls_deps})
    list(APPEND _ls_dep_files $<TARGET_FILE:${_t}>)
endforeach()
list(APPEND _ls_dep_files ${CMAKE_BINARY_DIR}/src/Libraries/libSystem/libsystem_kernel/syscalls.a)

# libunwind and the compiler's builtins, Apple's libunwind.dylib and libcompiler_rt.dylib
if(TARGET libunwind_static)
    string(APPEND _ls_config "component libunwind\narchive $<TARGET_FILE:libunwind_static>\n")
    list(APPEND _ls_components libunwind)
    list(APPEND _ls_deps libunwind_static_build)
    list(APPEND _ls_dep_files $<TARGET_FILE:libunwind_static>)
endif()
string(APPEND _ls_config "component libcompiler_rt\n")
if(PUREDARWIN_COMPILER_RT_PREFIX)
    set(_pd_compiler_rt "${PUREDARWIN_COMPILER_RT_PREFIX}/lib/libcompiler_rt.a")
    if(NOT EXISTS "${_pd_compiler_rt}")
        message(FATAL_ERROR
            "PUREDARWIN_COMPILER_RT_PREFIX is set but ${_pd_compiler_rt} does not exist")
    endif()
    # x86.c is __builtin_cpu_supports' model, filled by a static initializer,
    # and nothing in libSystem may run one before libSystem's own
    string(APPEND _ls_config "archive ${_pd_compiler_rt}\ndrop x86.c.o\ndrop cpu_model.c.o\n")
    list(APPEND _ls_dep_files ${_pd_compiler_rt})
endif()
string(APPEND _ls_config "extra $<TARGET_FILE:libSystem_glue_compiler_rt>\n")
list(APPEND _ls_components libcompiler_rt)


set(_ls_fuse_ld)
if(NATIVE_LD64_EXECUTABLE)
    set(_ls_fuse_ld -fuse-ld=${NATIVE_LD64_EXECUTABLE})
    set(_ls_ld ${NATIVE_LD64_EXECUTABLE})
elseif(PUREDARWIN_USE_LD64_LLD)
    set(_ls_fuse_ld -fuse-ld=lld)
    set(_ls_ld lld)
else()
    message(FATAL_ERROR "the libSystem umbrella needs ld64 (NATIVE_LD64_EXECUTABLE) or ld64.lld")
endif()

set(_ls_lists)
foreach(_c ${_ls_components})
    list(APPEND _ls_lists ${_ls_split}/${_c}.list)
endforeach()
add_custom_command(
    OUTPUT ${_ls_lists}
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/pd_libsystem_split.py
        ${CMAKE_CURRENT_BINARY_DIR}/components.txt ${_ls_split}
        ${CMAKE_C_COMPILER} ${_ls_ld} ${CMAKE_NM} ${PUREDARWIN_ARCH}
    DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/pd_libsystem_split.py
        ${CMAKE_CURRENT_SOURCE_DIR}/libSystem.exports
        ${CMAKE_CURRENT_SOURCE_DIR}/libSystem_init.exports
        ${CMAKE_CURRENT_BINARY_DIR}/components.txt ${_ls_deps} ${_ls_dep_files}
        libdyld4_static libcxxabi_static_build libcxx_static_build
    COMMENT "Sorting libSystem into its /usr/lib/system components"
    VERBATIM)

# libdispatch.m and libxpc's objc side message the runtime in libobjc, which
# loads later through DYLD_INSERT_LIBRARIES (see the old link in monolith.cmake)
set(_ls_objc_undefined
    _class_createInstance __objc_atfork_child __objc_atfork_parent
    __objc_atfork_prepare _objc_autoreleasePoolPop _objc_autoreleasePoolPush
    _objc_begin_catch _OBJC_CLASS_$_NSObject _OBJC_METACLASS_$_NSObject
    _objc_destructInstance __objc_empty_cache _objc_end_catch __objc_init
    _objc_lookUpClass _objc_msgSend _objc_msgSendSuper2 ___objc_personality_v0
    _objc_release _objc_retain _objc_terminate _object_getClassName)
# components bind those names two-level to libobjc, upward through a stub of its exports,
# a flat lookup would keep them out of the dyld shared cache
set(_ls_objc_tbd_symbols)
foreach(_s ${_ls_objc_undefined})
    string(APPEND _ls_config "undefined ${_s}\n")
    if(NOT _s MATCHES "^_OBJC_(META)?CLASS_")
        list(APPEND _ls_objc_tbd_symbols "'${_s}'")
    endif()
endforeach()
list(JOIN _ls_objc_tbd_symbols ", " _ls_objc_tbd_symbols)
set(_ls_objc_tbd ${CMAKE_CURRENT_BINARY_DIR}/libobjc-link-stub.tbd)
file(WRITE ${_ls_objc_tbd} "--- !tapi-tbd
tbd-version: 4
targets: [ ${PUREDARWIN_ARCH}-macos ]
install-name: '/usr/lib/libobjc.A.dylib'
exports:
  - targets: [ ${PUREDARWIN_ARCH}-macos ]
    symbols: [ ${_ls_objc_tbd_symbols} ]
    objc-classes: [ NSObject ]
...
")
set(_ls_objc_flags -Wl,-upward_library,${_ls_objc_tbd})

file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/components.txt CONTENT "${_ls_config}")

set(_ls_common
    -arch ${PUREDARWIN_ARCH} -isysroot ${PUREDARWIN_MACOSX_SDK} ${_ls_fuse_ld}
    -dynamiclib -nostdlib -mmacosx-version-min=26.5
    -Wl,-headerpad_max_install_names -Wl,-umbrella,System
    -compatibility_version 1.0.0 -current_version 1292.100.5)
set(_ls_order ${CMAKE_SOURCE_DIR}/src/Libraries/libSystem/libdispatch/xcodeconfig/libdispatch.order)
set(_ls_extra_libdispatch
    -Wl,-order_file,${_ls_order}
    # libdispatch.aliases: the munmap destructor is the vm_deallocate one under mach
    -Wl,-alias,__dispatch_data_destructor_vm_deallocate,__dispatch_data_destructor_munmap
    -Wl,-exported_symbol,__dispatch_data_destructor_munmap)
if(PUREDARWIN_ARCH STREQUAL "x86_64")
    # libdispatch.aliases again, the plain names are the same functions
    foreach(_s _dispatch_assert_queue _dispatch_assert_queue_not _dispatch_queue_create_with_target)
        list(APPEND _ls_extra_libdispatch "-Wl,-alias,${_s}$V2,${_s}" "-Wl,-exported_symbol,${_s}")
    endforeach()
endif()

set(_ls_stub_files)
foreach(_c ${_ls_components})
    add_custom_command(
        OUTPUT ${_ls_stubs}/${_c}.dylib
        COMMAND ${CMAKE_COMMAND} -E make_directory ${_ls_stubs}
        COMMAND ${CMAKE_C_COMPILER} ${_ls_common}
            -install_name /usr/lib/system/${_c}.dylib
            -Wl,-undefined,dynamic_lookup -Wl,-not_for_dyld_shared_cache ${_ls_extra_${_c}}
            -Wl,-filelist,${_ls_split}/${_c}.list
            -Wl,-exported_symbols_list,${_ls_split}/${_c}.exports
            -o ${_ls_stubs}/${_c}.dylib
        DEPENDS ${_ls_split}/${_c}.list
        COMMENT "Linking ${_c} link stub"
        VERBATIM)
    list(APPEND _ls_stub_files ${_ls_stubs}/${_c}.dylib)
endforeach()
# libdyld links against these, the second round against libdyld
add_custom_target(libSystem_link_stubs DEPENDS ${_ls_stub_files})

# gCRAnnotations is declared hidden, so a component that reports a crash
# message carries its own copy of CrashReporterClient, as libdyld does
# the c++ runtime a component may use internally, kept out of its exports
set(_ls_hidden)
if(TARGET libcxxabi_static)
    list(APPEND _ls_hidden -Wl,-load_hidden,$<TARGET_FILE:libcxxabi_static>)
endif()
if(TARGET libcxx_static)
    list(APPEND _ls_hidden -Wl,-load_hidden,$<TARGET_FILE:libcxx_static>)
endif()

set(_ls_final_files)
foreach(_c ${_ls_components})
    set(_others)
    foreach(_o ${_ls_components})
        if(NOT _o STREQUAL _c)
            list(APPEND _others ${_ls_stubs}/${_o}.dylib)
        endif()
    endforeach()
    add_custom_command(
        OUTPUT ${_ls_out}/${_c}.dylib
        COMMAND ${CMAKE_COMMAND} -E make_directory ${_ls_out}
        COMMAND ${CMAKE_C_COMPILER} ${_ls_common}
            -install_name /usr/lib/system/${_c}.dylib
            ${_ls_extra_${_c}} ${_ls_objc_flags}
            -Wl,-dead_strip -Wl,-dead_strip_dylibs -Wl,-fixup_chains
            -Wl,-filelist,${_ls_split}/${_c}.list
            -Wl,-exported_symbols_list,${_ls_split}/${_c}.exports
            ${_others} $<TARGET_FILE:libdyld> ${_ls_hidden}
            -o ${_ls_out}/${_c}.dylib
        COMMAND ${CMAKE_COMMAND} -E create_symlink system/${_c}.dylib
            ${CMAKE_CURRENT_BINARY_DIR}/${_c}.dylib
        DEPENDS ${_ls_split}/${_c}.list ${_ls_stub_files} libdyld
        COMMENT "Linking /usr/lib/system/${_c}.dylib"
        VERBATIM)
    list(APPEND _ls_final_files ${_ls_out}/${_c}.dylib)
endforeach()
add_custom_target(libSystem_components DEPENDS ${_ls_final_files})
add_dependencies(libSystem_components libcxxabi_static_build libcxx_static_build)

add_darwin_shared_library(libSystem_B_stub
    MACOSX_VERSION_MIN 26.5
    INSTALL_NAME /usr/lib/libSystem.B.dylib)
set_property(TARGET libSystem_B_stub PROPERTY OUTPUT_NAME "System.B")
# ld follows a re-export by its install name, which only exists in the target's
# root. Consumers link a flat stub instead: -lSystem finds libSystem.tbd on the
# -L path they pass for this directory, there is no libSystem.dylib beside it,
# and a direct link to the target gets -dylib_file for each component.
add_custom_command(TARGET libSystem_B_stub POST_BUILD
    COMMAND python3 ${CMAKE_CURRENT_SOURCE_DIR}/pd_libsystem_tbd.py
        ${CMAKE_NM} ${PUREDARWIN_ARCH}-macos
        $<TARGET_FILE_DIR:libSystem_B_stub>/libSystem.tbd
        $<TARGET_FILE:libSystem_B_stub> ${_ls_final_files} $<TARGET_FILE:libdyld>
    VERBATIM)
foreach(_c ${_ls_components})
    target_link_options(libSystem_B_stub INTERFACE
        -Wl,-dylib_file,/usr/lib/system/${_c}.dylib:${_ls_out}/${_c}.dylib)
endforeach()
target_link_options(libSystem_B_stub INTERFACE
    -Wl,-dylib_file,/usr/lib/system/libdyld.dylib:$<TARGET_FILE:libdyld>)
target_sources(libSystem_B_stub PRIVATE empty.c pd_libSystem_init.c)
# dyld4's libdyld, its _dyld_initializer() replaces the dyld2 helper table
target_compile_definitions(libSystem_B_stub PRIVATE PD_DYLD4=1)
get_target_property(_libsystem_b_copts libSystem_B_stub COMPILE_OPTIONS)
if(_libsystem_b_copts)
    list(REMOVE_ITEM _libsystem_b_copts -nostdinc)
    set_target_properties(libSystem_B_stub PROPERTIES COMPILE_OPTIONS "${_libsystem_b_copts}")
endif()
target_compile_options(libSystem_B_stub PRIVATE -isysroot ${PUREDARWIN_MACOSX_SDK})
target_include_directories(libSystem_B_stub PRIVATE
    ${CMAKE_SOURCE_DIR}/src/Libraries/XPC/launchd/System-compat)
target_link_options(libSystem_B_stub PRIVATE
    -isysroot ${PUREDARWIN_MACOSX_SDK}
    -compatibility_version 1.0.0
    -current_version 1292.100.5
    -Wl,-fixup_chains)
add_dependencies(libSystem_B_stub libSystem_components libdyld)
foreach(_f ${_ls_final_files} $<TARGET_FILE:libdyld>)
    target_link_options(libSystem_B_stub PRIVATE -Wl,-reexport_library,${_f})
endforeach()
set_property(TARGET libSystem_B_stub APPEND PROPERTY LINK_DEPENDS ${_ls_final_files})

install(TARGETS libSystem_B_stub LIBRARY DESTINATION usr/lib COMPONENT BaseSystem)
install(FILES ${_ls_final_files} DESTINATION usr/lib/system COMPONENT BaseSystem)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/libSystem.tbd DESTINATION usr/lib COMPONENT BaseSystem)
install_symlink(usr/lib/libSystem.dylib libSystem.B.dylib COMPONENT BaseSystem)
install_symlink(usr/lib/libc.dylib libSystem.B.dylib COMPONENT BaseSystem)
install_symlink(usr/lib/libm.dylib libSystem.B.dylib COMPONENT BaseSystem)
