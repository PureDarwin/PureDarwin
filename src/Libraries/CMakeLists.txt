# Left 0 by xnu's cdefs.h (no PLATFORM_* defined), which asm-renames 64-bit calls
# to $UNIX2003 symbols that do not exist. Userland only: the kernel's own cdefs.h
# KERNEL branch defines it as 0 and would collide.
add_compile_definitions(__DARWIN_ONLY_UNIX_CONFORMANCE=1)

# kexts take only the availability and pthread header targets
if(PUREDARWIN_KEXTS_ONLY)
    add_subdirectory(AvailabilityVersions)
    add_subdirectory(libSystem/pthread)
    return()
endif()

# The frameworks built against a prebuilt libSystem: libSystem's header targets, the small libraries they
# compile in, and themselves. The rest of the tree is libSystem's own code, which comes prebuilt
if(PUREDARWIN_LIBSYSTEM_HEADERS_ONLY)
    set(_puredarwin_header_only_dirs AvailabilityVersions architecture clang_bootstrap libSystem)
    if(PUREDARWIN_ENABLE_SYSTEMCONFIGURATION OR PUREDARWIN_ENABLE_DISKARBITRATION)
        list(APPEND _puredarwin_header_only_dirs CrashReporterClient)
    endif()
    if(PUREDARWIN_ENABLE_SECURITY)
        list(APPEND _puredarwin_header_only_dirs libDER)
    endif()
    # these return early unless their own PUREDARWIN_ENABLE_ option is on
    list(APPEND _puredarwin_header_only_dirs bootp SystemConfiguration Security DiskArbitration SymptomReporter)
    if(PUREDARWIN_ENABLE_IOKITCF)
        list(APPEND _puredarwin_header_only_dirs IOKit)
    endif()
    foreach(_puredarwin_library_dir ${_puredarwin_header_only_dirs})
        add_subdirectory("${_puredarwin_library_dir}")
    endforeach()
    return()
endif()

foreach(_puredarwin_library_dir
    AvailabilityVersions
    architecture
    CrashReporterClient
    CommonCrypto
    libDER
    clang_bootstrap
    libcxxabi
    libSystem
    # after libSystem: needs libc's header targets.
    libsandbox
    libdarwin
    libsystem_trace
    mDNSResponder
    libresolv
    libSystemConfiguration
    XPC
    # after XPC: the MIG rule for asl_ipc.defs pulls its include path from
    # XPC_libxpc_static, so that target has to exist first.
    syslog
    # after XPC for the same reason: config.defs' MIG rule takes its include
    # path from the SystemConfiguration target, which needs libxpc's headers.
    # before SystemConfiguration: configd links the IPConfiguration plugin that
    # bootp builds, so those targets have to exist first.
    bootp
    SystemConfiguration
    # after SystemConfiguration: Security links CoreFoundation/libobjc/Foundation
    # by prefix, but shares libDER_static, corecrypto_static and
    # commoncrypto_static with libSystem, so those targets must exist first.
    Security
    DiskArbitration
    SymptomReporter
    dyld
    IOKit
    PDGOP
)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_puredarwin_library_dir}/CMakeLists.txt")
        add_subdirectory("${_puredarwin_library_dir}")
    endif()
endforeach()
