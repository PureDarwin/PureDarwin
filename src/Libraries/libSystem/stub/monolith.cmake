add_darwin_shared_library(libSystem_B_stub
    MACOSX_VERSION_MIN 26.5
    INSTALL_NAME /usr/lib/libSystem.B.dylib)
set_property(TARGET libSystem_B_stub PROPERTY OUTPUT_NAME "System.B")
add_custom_command(TARGET libSystem_B_stub POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E create_symlink
        "$<TARGET_FILE_NAME:libSystem_B_stub>"
        "$<TARGET_FILE_DIR:libSystem_B_stub>/libSystem.dylib"
    VERBATIM)

# This dylib carries LC_REEXPORT_DYLIB for /usr/lib/system/libdyld.dylib, and a
# linker can only follow that re-export if it can find libdyld.dylib on its
# search path - otherwise every symbol libSystem re-exports from it (the block
# runtime among them) comes out undefined. Consumers all pass -L for this
# directory already, so putting a link to libdyld here resolves it everywhere
# without touching each call site. It lives on this side of the pair because
# libSystem_B_stub already depends on libdyld; doing it from libdyld would close
# a dependency cycle.
add_custom_command(TARGET libSystem_B_stub POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E create_symlink
        "$<TARGET_FILE:libdyld>"
        "$<TARGET_FILE_DIR:libSystem_B_stub>/$<TARGET_FILE_NAME:libdyld>"
    VERBATIM)

target_sources(libSystem_B_stub PRIVATE
    empty.c
    pd_libSystem_init.c
    pd_dirhelper.c
    pd_libSystem_compat.c
    pd_libSystem_additions.c
    pd_chkstk_darwin.s
    ${CMAKE_SOURCE_DIR}/src/Libraries/dyld/pd_libc_common_storage.c
    ${CMAKE_SOURCE_DIR}/src/Libraries/XPC/launchd/pd_sandbox_check.c
    # mach-o getsection helpers (getsectiondata/getsegmentdata/... ) that
    # libobjc references; libmacho isn't otherwise compiled into PD libSystem.
    ${CMAKE_SOURCE_DIR}/tools/cctools/libmacho/getsecbyname.c
    # end(3)
    ${CMAKE_SOURCE_DIR}/tools/cctools/libmacho/get_end.c
    # NXGetArchInfo* - also libmacho, and also part of libSystem on Darwin.
    ${CMAKE_SOURCE_DIR}/tools/cctools/libmacho/arch.c
    # mach-o/utils.h (macOS 13) arch-name helpers, over that same table.
    ${CMAKE_SOURCE_DIR}/tools/cctools/libmacho/utils.c
    # swap.c gives the swap_* functions that libSystem.exports names.
    ${CMAKE_SOURCE_DIR}/tools/cctools/libmacho/swap.c)
# The PD copies of these helpers are not built when swap.c is in the link.
target_compile_definitions(libSystem_B_stub PRIVATE PD_LIBMACHO_SWAP=1)

target_link_options(libSystem_B_stub PRIVATE
    -compatibility_version 1.0.0
    -current_version 1292.100.5)

get_target_property(_libsystem_b_copts libSystem_B_stub COMPILE_OPTIONS)
if(_libsystem_b_copts)
    list(REMOVE_ITEM _libsystem_b_copts -nostdinc)
    set_target_properties(libSystem_B_stub PROPERTIES COMPILE_OPTIONS "${_libsystem_b_copts}")
endif()
target_compile_options(libSystem_B_stub PRIVATE -isysroot ${PUREDARWIN_MACOSX_SDK})
target_link_options(libSystem_B_stub PRIVATE -isysroot ${PUREDARWIN_MACOSX_SDK})
target_include_directories(libSystem_B_stub PRIVATE
    ${CMAKE_SOURCE_DIR}/src/Libraries/XPC/launchd/System-compat
    # libmacho/arch.c reaches for cctools' own stuff/openstep_mach.h
    ${CMAKE_SOURCE_DIR}/tools/cctools/include)

set(LIBSYSTEM_EXPORTS ${CMAKE_CURRENT_SOURCE_DIR}/libSystem.exports)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${LIBSYSTEM_EXPORTS})
# No ';' anywhere in libSystem.exports, comments included: CMake splits the line
# there and the ARM export list gets the tail as a symbol name
file(STRINGS ${LIBSYSTEM_EXPORTS} _libsystem_export_lines)
set(_libsystem_exports_for_link ${LIBSYSTEM_EXPORTS})
if(PUREDARWIN_ARM64 OR PUREDARWIN_ARM32 OR PUREDARWIN_RISCV64)
    # The legacy x86 ABI suffixes. On arm64 the toolchain defines
    # XNU_PLATFORM_MacOSX, so cdefs.h sets __DARWIN_ONLY_64_BIT_INO_T and
    # friends to 1 and libc compiles these entry points under their plain
    # names - strip the suffix rather than dropping the export, or nothing
    # exports stat/fstat at all. ARM32 has no such define, so it keeps the
    # old drop. Modern ARM64 APIs still use $DARWIN_EXTSN and $V2.
    if(PUREDARWIN_ARM64 OR PUREDARWIN_RISCV64)
        list(TRANSFORM _libsystem_export_lines REPLACE "\\$(UNIX2003|INODE64|1050)$" "")
        list(REMOVE_DUPLICATES _libsystem_export_lines)
    else()
        list(FILTER _libsystem_export_lines EXCLUDE REGEX "\\$(UNIX2003|INODE64|1050)$")
        list(FILTER _libsystem_export_lines EXCLUDE REGEX "^_(fts_.*|n?ftw|scandir_b|seekdir|telldir|[fl]?statx_np)$")
    endif()
    list(FILTER _libsystem_export_lines EXCLUDE REGEX "__ZNSt3__1plIc.*ERKS9_PKS6_")
    # Symbols that only exist on x86. Exporting one that was never built makes
    # the -exported_symbols_list itself the undefined reference, so the link
    # fails with no other clue as to who wanted it.
    #   i386_set_ldt   - x86 LDT syscall, no ARM equivalent
    #   nexttoward,
    #   scalbnl,
    #   *roundl,
    #   floorl         - openlibm builds these from its ld80/ tree, which is
    #                    80-bit x87 long double, on arm64 pd_long_double.c has them
    #   fe*except      - openlibm's fenv is the x86 SSE/x87 implementation
    list(FILTER _libsystem_export_lines EXCLUDE REGEX
        "^_(i386_set_ldt|i386_get_ldt|nexttoward|nexttowardf|getfsstat|stat64|lstat64|fstat64|fstatat64|fstatfs64|getfsstat64)$")
    # pd_arm64.c maps frexpl onto frexp and has fesetround and fegetexceptflag
    if(NOT PUREDARWIN_ARM64)
        list(FILTER _libsystem_export_lines EXCLUDE REGEX "^_(frexpl|fesetround|fegetexceptflag)$")
    endif()
    # libplatform builds the ucontext family on arm64 and riscv64, armv6 has
    # armv6 does not have it
    if(PUREDARWIN_ARM32)
        list(FILTER _libsystem_export_lines EXCLUDE REGEX
            "^_(getcontext|setcontext|makecontext|swapcontext)$")
    endif()
    # The rest of openlibm's long double surface (math.h and complex.h *l), arm64 has it from pd_long_double.c
    if(NOT PUREDARWIN_ARM64)
        list(FILTER _libsystem_export_lines EXCLUDE REGEX "^_(scalbnl|roundl|lroundl|llroundl|floorl)$")
        list(FILTER _libsystem_export_lines EXCLUDE REGEX
            "^_(acoshl|acosl|asinhl|asinl|atan2l|atanhl|atanl|cbrtl|ceill|copysignl|coshl|cosl|erfcl|erfl|exp2l|expl|expm1l|fabsl|fmal|fmaxl|fminl|fmodl|hypotl|ilogbl|lgammal|lgammal_r|llrintl|log10l|log1pl|log2l|logbl|logl|lrintl|modfl|nearbyintl|nextafterl|nexttowardl|powl|remainderl|remquol|rintl|scalblnl|sinhl|sinl|sqrtl|tanhl|tanl|tgammal|truncl)$")
        list(FILTER _libsystem_export_lines EXCLUDE REGEX
            "^_(cabsl|cacoshl|cacosl|cargl|casinhl|casinl|catanhl|catanl|ccoshl|ccosl|cexpl|cimagl|clogl|conjl|cpowl|cprojl|creall|csinhl|csinl|csqrtl|ctanhl|ctanl)$")
    endif()
    # ARM64 supplies the exception flag operations in openlibm's pd_arm64.c.
    if(PUREDARWIN_ARM32)
        list(FILTER _libsystem_export_lines EXCLUDE REGEX
            "^_(feclearexcept|feraiseexcept)$")
    endif()
    if(PUREDARWIN_ARM32)
        list(FILTER _libsystem_export_lines EXCLUDE REGEX
            "^_(fetestexcept|feholdexcept|fesetexceptflag|fesetenv|fegetenv|feupdateenv)$")
    endif()
    if(PUREDARWIN_ARM64 OR PUREDARWIN_RISCV64)
        list(APPEND _libsystem_export_lines __FE_DFL_ENV)
    endif()
    # the signpost entry points are __os_signpost_emit_*impl in C, so their symbols carry three underscores
    list(TRANSFORM _libsystem_export_lines REPLACE "^__os_signpost_emit(_unreliably)?_impl$" "_\\0")
    if(PUREDARWIN_ARM32)
        # The ARMv6 bootstrap runtime does not provide the x86-only long
        # double/fenv entry points, 64-bit integer builtins, generic DWARF
        # unwinder exports, or the x86 LDT ABI.
        list(FILTER _libsystem_export_lines EXCLUDE REGEX
            "^(__Unwind_(Backtrace|RaiseException|Find_FDE|Resume)|__dyld_find_unwind_sections|___gxx_personality_v0|___cxa_pure_virtual|__longjmp|___(u?divti3|u?modti3|fixdfti|floattidf))$")
        list(FILTER _libsystem_export_lines EXCLUDE REGEX
            "^_(isnormal|isfinite|isnan|scalbn)l$")
        # armv6 unwinds with sjlj, libunwind's zero-cost api is not built there
        list(FILTER _libsystem_export_lines EXCLUDE REGEX
            "^(_unw_.*|___unw_.*|__Unwind_(FindEnclosingFunction|ForcedUnwind|Resume_or_Rethrow))$")
        list(APPEND _libsystem_export_lines
            __Unwind_SjLj_Register __Unwind_SjLj_Unregister __Unwind_SjLj_RaiseException
            __Unwind_SjLj_Resume __Unwind_SjLj_Resume_or_Rethrow)
    endif()
    # The SDK headers use the unsuffixed ARM64 spellings for these syscalls,
    # while the shared export file only lists their x86 ABI variants.
    list(APPEND _libsystem_export_lines
        _select _pselect _pselect$DARWIN_EXTSN _fstat _fstatat _fstatfs _getfsstat _getmntinfo
        _lstat _stat _statfs _readdir _glob _globfree)
    # compiler-rt's __clear_cache. arm64 only: it issues the dc cvau/ic ivau
    # sequence a JIT needs after writing code, and x86's coherent instruction
    # cache means compiler-rt does not build it there at all - listing it in the
    # shared export file would make the export list itself an undefined
    # reference on x86.
    if(PUREDARWIN_ARM64 OR PUREDARWIN_RISCV64)
        list(APPEND _libsystem_export_lines ___clear_cache
            _sys_icache_invalidate _sys_dcache_flush)
    endif()
    set(_libsystem_exports_for_link ${CMAKE_CURRENT_BINARY_DIR}/libSystem.arm64.exports)
    file(WRITE ${_libsystem_exports_for_link} "")
    foreach(_line ${_libsystem_export_lines})
        file(APPEND ${_libsystem_exports_for_link} "${_line}\n")
    endforeach()
endif()
set(_libsystem_u_flags)
foreach(_line ${_libsystem_export_lines})
    string(STRIP "${_line}" _line)
    if(_line AND NOT _line MATCHES "^#")
        list(APPEND _libsystem_u_flags "-Wl,-u,${_line}")
    endif()
endforeach()
add_dependencies(libSystem_B_stub
    libsystem_kernel_static libplatform_static pthread_full_static
    libc_static libc_internal_static libmalloc_static
    corecrypto_static commoncrypto_static CrashReporterClient libresolv_static
    libdispatch_static openlibm_static XPC_notify_client_static XPC_notifyd_mig_static
    mDNSResponder_dnssd_static XPC_libinfo_static syslog_asl_static
    libsystem_trace_static libdarwin_static libSystemConfiguration_static
    XPC_libxpc_static XPC_libxpc_objc_static XPC_libnv_static XPC_launchd_mig_static
    libsandbox_static)
target_link_options(libSystem_B_stub PRIVATE
    # Without this only the archive members something already references get
    # pulled in, so most of libm (cosh, sinh, the erf/gamma family, ...) never
    # reaches the dylib however the export list is written.
    -Wl,-force_load,$<TARGET_FILE:openlibm_static>
    -Wl,-force_load,$<TARGET_FILE:XPC_notify_client_static>
    # libdns_sd is part of libSystem on Darwin (libsystem_dnssd.dylib).
    -Wl,-force_load,$<TARGET_FILE:mDNSResponder_dnssd_static>
    # libinfo is part of libSystem on Darwin: it provides the real getpwnam/
    # getgrnam/getservbyname/gethostbyname/getaddrinfo/getfsent, which were
    # previously hand-stubbed in libc because this archive was never linked.
    -Wl,-force_load,$<TARGET_FILE:XPC_libinfo_static>
    # libsystem_asl.dylib is part of libSystem on Darwin; asl(3) + syslog(3).
    -Wl,-force_load,$<TARGET_FILE:syslog_asl_static>
    # libsystem_trace.dylib (os_log/os_signpost) is part of libSystem on Darwin;
    # libsystem_asl above calls os_log_with_args() from it.
    -Wl,-force_load,$<TARGET_FILE:libsystem_trace_static>
    # libdarwin (os_variant_*, os_boot_mode_*, the os/bsd.h + os/stdlib.h
    # helpers) is part of libSystem on Darwin.
    -Wl,-force_load,$<TARGET_FILE:libdarwin_static>
    # libSystemConfiguration.a is part of libSystem on Darwin: the dnsinfo
    # client (dns_configuration_copy) that libresolv and mDNSResponder use to
    # pick up configd's DNS configuration.
    -Wl,-force_load,$<TARGET_FILE:libSystemConfiguration_static>
    # libsystem_sandbox is part of libSystem on Darwin: sandbox_init(3).
    -Wl,-force_load,$<TARGET_FILE:libsandbox_static>
    -Wl,-force_load,$<TARGET_FILE:XPC_libnv_static>
    -Wl,-force_load,$<TARGET_FILE:XPC_libxpc_static>
    -Wl,-force_load,$<TARGET_FILE:XPC_libxpc_objc_static>
    $<TARGET_FILE:XPC_notifyd_mig_static>
    $<TARGET_FILE:XPC_launchd_mig_static>)
if(PUREDARWIN_USE_LD64_LLD)
    target_link_libraries(libSystem_B_stub PRIVATE
        $<TARGET_FILE:libplatform_static>
        $<TARGET_FILE:pthread_full_static>
        $<TARGET_FILE:libc_static>
        $<TARGET_FILE:libc_internal_static>
        $<TARGET_FILE:openlibm_static>
        $<TARGET_FILE:libmalloc_static>
        $<TARGET_FILE:libdispatch_static>
        $<TARGET_FILE:libsystem_kernel_static>
        ${CMAKE_BINARY_DIR}/src/Libraries/libSystem/libsystem_kernel/syscalls.a
        $<TARGET_FILE:corecrypto_static>
        $<TARGET_FILE:CrashReporterClient>
        $<TARGET_FILE:libresolv_static>)
else()
    target_link_libraries(libSystem_B_stub PRIVATE
        $<TARGET_FILE:libsystem_kernel_static>
        $<TARGET_FILE:libplatform_static>
        $<TARGET_FILE:pthread_full_static>
        $<TARGET_FILE:libc_static>
        $<TARGET_FILE:libc_internal_static>
        $<TARGET_FILE:openlibm_static>
        $<TARGET_FILE:libmalloc_static>
        $<TARGET_FILE:libdispatch_static>
        ${CMAKE_BINARY_DIR}/src/Libraries/libSystem/libsystem_kernel/syscalls.a
        $<TARGET_FILE:corecrypto_static>
        $<TARGET_FILE:CrashReporterClient>
        $<TARGET_FILE:libresolv_static>)
endif()
# libunwind is part of libSystem (libsystem_unwind on Darwin) and exported from it, the c++ abi and
# libc++ archives only serve libSystem's own c++ and stay private through the export list
if(TARGET libunwind_static)
    add_dependencies(libSystem_B_stub libunwind_static_build)
    target_link_options(libSystem_B_stub PRIVATE -Wl,-force_load,$<TARGET_FILE:libunwind_static>)
endif()
if(TARGET libcxxabi_static)
    add_dependencies(libSystem_B_stub libcxxabi_static_build)
    target_link_libraries(libSystem_B_stub PRIVATE $<TARGET_FILE:libcxxabi_static>)
endif()
if(TARGET libcxx_static)
    add_dependencies(libSystem_B_stub libcxx_static_build)
    target_link_libraries(libSystem_B_stub PRIVATE $<TARGET_FILE:libcxx_static>)
endif()
if(TARGET commoncrypto_static)
    target_link_libraries(libSystem_B_stub PRIVATE $<TARGET_FILE:commoncrypto_static>)
endif()

# LLVM's compiler-rt builtins: 128-bit division, some float<->int conversions,
# __clear_cache and friends - everything the compiler lowers to a call because
# the hardware has no single instruction for it. These used to be hand-written
# in pd_libSystem_compat.c because no prebuilt libclang_rt.builtins existed for
# this cross target; it is cross-built now, so use the real thing.
#
# Linked as a plain archive, deliberately NOT force_load. The export list
# already generates a -u root for every symbol below, which pulls exactly the
# members that provide them. force_load would instead drag in every member,
# including os_version_check.c.o - whose __isPlatformVersionAtLeast calls
# _availability_version_check, which this libSystem does not implement.
if(PUREDARWIN_COMPILER_RT_PREFIX)
    set(_pd_compiler_rt "${PUREDARWIN_COMPILER_RT_PREFIX}/lib/libcompiler_rt.a")
    if(NOT EXISTS "${_pd_compiler_rt}")
        message(FATAL_ERROR
            "PUREDARWIN_COMPILER_RT_PREFIX is set but ${_pd_compiler_rt} does not exist")
    endif()
    if(PUREDARWIN_ARM32)
        # The ARMv6 archive contains the compiler's 32-bit division helpers,
        # but none of those names are in the exported-symbol list. Force-load
        # it so C++ startup code and libc objects can resolve them as well.
        target_link_options(libSystem_B_stub PRIVATE
            -Wl,-force_load,${_pd_compiler_rt})
    else()
        target_link_libraries(libSystem_B_stub PRIVATE "${_pd_compiler_rt}")
    endif()
endif()

# libdispatch's object.m (OS_OBJECT_USE_OBJC=1) references the real objc4
# runtime (objc_msgSend, class refs, etc.), resolved dynamically at runtime
# via dyld's flat-namespace lookup rather than a direct link dependency.
#
# libSystem must NOT gain a real (even weak) load-command dependency on
# libobjc: real Darwin has that edge the other way (objc depends on
# System), and dyld enforces that libSystem's own initializer runs before
# ANY other image's - if libobjc were a dependency of libSystem, its static
# initializers (objc4 has real ones - see __init_offsets) would run first
# during libSystem's own dependency walk and dyld panics with "initializer
# in image (...) that does not link with libSystem.dylib". libobjc instead
# gets loaded as an independent DYLD_INSERT_LIBRARIES root (see
# XPC/launchd/pd_launchd_boot.c and kern_exec.c's load_init_program_at_path,
# which seed that env var for pid 1 so every descendant process inherits
# it) - that puts it in the correct init order (libobjc depends on System,
# so System still initializes first) without any load-command edge here.
set(_libsystem_objc_undefined
    _class_createInstance
    __objc_atfork_child
    __objc_atfork_parent
    __objc_atfork_prepare
    _objc_autoreleasePoolPop
    _objc_autoreleasePoolPush
    _objc_begin_catch
    _OBJC_CLASS_$_NSObject
    _OBJC_METACLASS_$_NSObject
    _objc_destructInstance
    __objc_empty_cache
    _objc_end_catch
    __objc_init
    _objc_lookUpClass
    _objc_msgSend
    _objc_msgSendSuper2
    ___objc_personality_v0
    _objc_release
    _objc_retain
    _objc_terminate
    _object_getClassName)
set(_libsystem_objc_u_flags)
foreach(_sym ${_libsystem_objc_undefined})
    list(APPEND _libsystem_objc_u_flags "-Wl,-U,${_sym}")
endforeach()

set(LIBDISPATCH_ORDER
    ${CMAKE_SOURCE_DIR}/src/Libraries/libSystem/libdispatch/xcodeconfig/libdispatch.order)
set_property(TARGET libSystem_B_stub APPEND PROPERTY LINK_DEPENDS ${LIBDISPATCH_ORDER})
target_link_options(libSystem_B_stub PRIVATE
    ${_libsystem_u_flags}
    ${_libsystem_objc_u_flags}
    -Wl,-order_file,${LIBDISPATCH_ORDER}
    # libdispatch.aliases: the munmap destructor is the vm_deallocate one under mach
    -Wl,-alias,__dispatch_data_destructor_vm_deallocate,__dispatch_data_destructor_munmap
    -Wl,-dead_strip
    -Wl,-fixup_chains
    -Wl,-exported_symbols_list,${_libsystem_exports_for_link})
if(PUREDARWIN_USE_LD64_LLD)
    # ld64.lld diagnoses duplicate archive members before ordinary dead_strip
    # can discard them; Apple's ld64 accepts this link. Keep the compatibility
    # switch scoped to the Nix/LLVM linker path.
    target_link_options(libSystem_B_stub PRIVATE -Wl,--dead-strip-duplicates)
endif()
set_property(TARGET libSystem_B_stub APPEND PROPERTY LINK_DEPENDS ${LIBSYSTEM_EXPORTS})

add_dependencies(libSystem_B_stub libdyld)
target_link_libraries(libSystem_B_stub PRIVATE $<TARGET_FILE:libdyld>)
target_link_options(libSystem_B_stub PRIVATE
    -Wl,-reexport_library,$<TARGET_FILE:libdyld>)

install(TARGETS libSystem_B_stub LIBRARY DESTINATION usr/lib COMPONENT BaseSystem)
install_symlink(usr/lib/libSystem.dylib libSystem.B.dylib COMPONENT BaseSystem)
install_symlink(usr/lib/libc.dylib libSystem.B.dylib COMPONENT BaseSystem)
install_symlink(usr/lib/libm.dylib libSystem.B.dylib COMPONENT BaseSystem)
