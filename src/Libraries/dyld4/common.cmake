# common.cmake - what dyld4's dyld and libdyld share: dyld-1335's tree, its include dirs and compile options
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

set(PD_DYLD4_DIR ${CMAKE_CURRENT_LIST_DIR})
set(D4 ${PD_DYLD4_DIR}/upstream)

set(DYLD4_INCLUDES
    ${PD_DYLD4_DIR}/compat-include
    ${D4}/dyld ${D4}/common ${D4}/mach_o ${D4}/lsl ${D4}/libdyld ${D4}/libdyld_introspection
    ${D4}/include ${D4}/include/mach-o ${D4}/cache_builder ${D4}/other-tools
    ${PD_CORECRYPTO_INCLUDE_DIRS}
    ${CMAKE_SOURCE_DIR}/src/Libraries/CrashReporterClient/include
    ${CMAKE_BINARY_DIR}/src/Libraries/libSystem/libsystem_kernel/public_include)

set(DYLD4_HEADER_LIBS
    AvailabilityHeaders dyld_availability_headers clang_bootstrap_headers architecture_headers
    libc_public_headers libc_private_headers libc_kernel_headers
    pthread_common_headers pthread_common_private_headers
    libplatform_headers libplatform_private_headers)

list(REMOVE_ITEM CMAKE_CXX_IMPLICIT_INCLUDE_DIRECTORIES "${PUREDARWIN_MACOSX_SDK}/usr/include/c++/v1")

# compile options for a dyld4 target, against the SDK's libc++ and PureDarwin's private headers
function(pd_dyld4_target target)
    get_target_property(_copts ${target} COMPILE_OPTIONS)
    if(_copts)
        list(REMOVE_ITEM _copts -nostdinc)
        set_target_properties(${target} PROPERTIES COMPILE_OPTIONS "${_copts}")
    endif()
    target_include_directories(${target} BEFORE PRIVATE ${PUREDARWIN_MACOSX_SDK}/usr/include/c++/v1)
    target_include_directories(${target} PRIVATE ${DYLD4_INCLUDES})
    target_link_libraries(${target} PRIVATE ${DYLD4_HEADER_LIBS})
    target_compile_definitions(${target} PRIVATE
        DYLD_VERSION=1335 _LIBCPP_NO_EXCEPTIONS=1 PRIVATE=1 _DARWIN_C_SOURCE
        CORECRYPTO_DONOT_USE_TRANSPARENT_UNION _FORTIFY_SOURCE=0)
    target_compile_options(${target} PRIVATE
        # dyld rebases itself in code that must not touch a pointer that needs rebasing,
        # which holds only as optimized (Apple builds dyld -Os)
        -Os -fno-stack-protector -isysroot ${PUREDARWIN_MACOSX_SDK}
        $<$<COMPILE_LANGUAGE:CXX>:-std=c++20;-fno-rtti;-fno-exceptions;-nostdinc++>
        $<$<COMPILE_LANGUAGE:C>:-std=c2x>
        $<$<COMPILE_LANGUAGE:C,CXX>:-include${PD_DYLD4_DIR}/pd_dyld4_compat.h>
        -Wno-unknown-pragmas -Wno-nullability-completeness -Wno-availability)
    add_dependencies(${target} libsystem_kernel_static)
endfunction()
