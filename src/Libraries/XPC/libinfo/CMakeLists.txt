add_darwin_static_library(XPC_libinfo_static)
target_sources(XPC_libinfo_static PRIVATE
    si_module.c
    search_module.c
    cache_module.c
    file_module.c
    si_data.c
    si_compare.c
    kvbuf.c
    thread_data.c
    libinfo.c
    si_getaddrinfo.c
    getnameinfo_link.c
    if_indextoname.c
    if_nameindex.c
    ils.c
    mdns_module.c
    dns.subproj/herror.c
    gen.subproj/vars.c
    gen.subproj/getifaddrs.c
    # Apple's getifmaddrs, multicast group memberships from NET_RT_IFLIST2 (netstat -g)
    gen.subproj/getifmaddrs.c
    # Real if_nametoindex (built on getifaddrs above). The pd_net_compat.c stub
    # returned 0 = "not found" for every name, which made mDNSPosix's
    # SetupInterfaceList() 'continue' past every interface, so mDNS_Init()
    # failed even once getifaddrs worked.
    gen.subproj/if_nametoindex.c
    # Real ether_aton/ether_ntoa/ether_line (was libc/net/pd_ether_addr.c,
    # which had no ether_line and formatted octets without zero-padding).
    gen.subproj/ether_addr.c
    # Real mbr_* membership API. Without opendirectoryd (DS_AVAILABLE unset) it
    # answers from getpwuid/getgrgid with Apple's compatibility UUIDs.
    membership.subproj/membership.c
    util.subproj/hton.c
    # rcmd(3) and rresvport(3) as macOS libinfo has them, tclx and other BSD-era code import them
    util.subproj/rcmd.c
    util.subproj/bindresvport.c
)

# without INET6 rresvport_af and rcmd_af refuse AF_INET6
set_source_files_properties(util.subproj/rcmd.c PROPERTIES COMPILE_DEFINITIONS INET6)

target_compile_definitions(XPC_libinfo_static PRIVATE __DARWIN_ONLY_UNIX_CONFORMANCE=1 PRIVATE=1)
target_compile_options(XPC_libinfo_static PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-include${CMAKE_CURRENT_SOURCE_DIR}/../../libSystem/libplatform/pd_bridgeos_compat.h>
    -isysroot ${PUREDARWIN_MACOSX_SDK}
    -I${PUREDARWIN_MACOSX_SDK}/usr/include)

target_include_directories(XPC_libinfo_static PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/membership.subproj
    ${CMAKE_CURRENT_SOURCE_DIR}/compat
    ${CMAKE_CURRENT_SOURCE_DIR}/../../mDNSResponder/mDNSShared
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libresolv/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libSystem/libc
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libSystem/libc/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libSystem/libc/darwin
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libSystem/libc/locale
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libSystem/libc/locale/FreeBSD
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libSystem/libc/stdtime/FreeBSD
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libSystem/libsystem_kernel/private_include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libSystem/libsystem_kernel/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libSystem/pthread/include/pthread
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libSystem/pthread/private
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libSystem/libplatform/private
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libSystem/libdispatch
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libSystem/libdispatch/os
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libSystem/libdispatch/private
    ${CMAKE_CURRENT_SOURCE_DIR}/../../CrashReporterClient/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libSystem/libc/pd-compat-include
    ${CMAKE_BINARY_DIR}/src/Libraries/libSystem/libc/include/${PUREDARWIN_ARCH}
    ${CMAKE_BINARY_DIR}/src/Libraries/libSystem/libsystem_kernel/public_include
    ${CMAKE_SOURCE_DIR}/src/Kernel/xnu/osfmk
    ${CMAKE_SOURCE_DIR}/src/Kernel/xnu/bsd
)
target_link_libraries(XPC_libinfo_static PRIVATE
    AvailabilityHeaders
    clang_bootstrap_headers
    libc_public_headers
    libc_features
    pthread_common_headers
    xnu_headers
    xnu_private_headers
)
add_dependencies(XPC_libinfo_static libc_features libsystem_kernel_static)

add_library(XPC_libinfo_headers INTERFACE)
target_include_directories(XPC_libinfo_headers INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
