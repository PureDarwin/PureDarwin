# ifconfig(8) from Apple's network_cmds-606.140.1, unchanged
add_darwin_executable(ifconfig MACOSX_VERSION_MIN 26.5)

get_target_property(_ifconfig_opts ifconfig COMPILE_OPTIONS)
if(_ifconfig_opts)
    list(REMOVE_ITEM _ifconfig_opts -nostdinc)
    set_target_properties(ifconfig PROPERTIES COMPILE_OPTIONS "${_ifconfig_opts}")
endif()

# if6lowpan.c is left out, xnu here has no net/if_6lowpan_var.h
target_sources(ifconfig PRIVATE
    af_inet.c af_inet6.c af_link.c ifbond.c ifbridge.c ifclone.c ifconfig.c
    iffake.c ifmedia.c ifvlan.c nexus.c
    # libSystem does not export inet_makeaddr or link_addr yet, unchanged Libc-1439.141.1 copies here
    inet_makeaddr.c
    linkaddr.c
)

target_compile_definitions(ifconfig PRIVATE
    PRIVATE=1 INET6 IPSEC USE_RFC2292BIS=1 __APPLE_USE_RFC_3542=1
    __APPLE_API_OBSOLETE=1 __DARWIN_ONLY_UNIX_CONFORMANCE=1)
if(PUREDARWIN_ARCH STREQUAL "arm64" OR PUREDARWIN_ARCH STREQUAL "riscv64")
    target_compile_definitions(ifconfig PRIVATE
        __DARWIN_ONLY_VERS_1050=1
        __DARWIN_ONLY_64_BIT_INO_T=1)
endif()

target_compile_options(ifconfig PRIVATE
    -isysroot ${PUREDARWIN_MACOSX_SDK}
    -I${CMAKE_CURRENT_SOURCE_DIR}
    -I${CMAKE_CURRENT_SOURCE_DIR}/shim
    # xnu's bsd tree for the private net, netinet and sys headers ifconfig reads
    -I${CMAKE_SOURCE_DIR}/src/Kernel/xnu/bsd
    -I${CMAKE_SOURCE_DIR}/src/Libraries/libresolv/include
    -fno-builtin
    -fno-stack-protector
)

target_link_options(ifconfig PRIVATE
    -nostdlib
    -Wl,-L,$<TARGET_FILE_DIR:libSystem_B_stub>
    -Wl,-dylinker_install_name,/usr/lib/dyld
    -Wl,-platform_version,macos,26.5,26.5
    -lSystem
)

add_dependencies(ifconfig libSystem_B_stub dyld)

install(TARGETS ifconfig DESTINATION sbin COMPONENT BaseSystem)

# FreeBSD alias macro, Darwin has no __weak_reference
set_source_files_properties(inet_makeaddr.c PROPERTIES COMPILE_OPTIONS "-D__weak_reference(a,b)=")
