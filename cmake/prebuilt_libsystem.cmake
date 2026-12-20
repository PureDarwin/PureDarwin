set(_puredarwin_prebuilt_libsystem_root "${PUREDARWIN_PREBUILT_LIBSYSTEM_ROOT}")

set(_puredarwin_prebuilt_libsystem_b "${_puredarwin_prebuilt_libsystem_root}/usr/lib/libSystem.B.dylib")
set(_puredarwin_prebuilt_libsystem "${_puredarwin_prebuilt_libsystem_root}/usr/lib/libSystem.dylib")
# a link-only root (libsystem-link.nix) holds just the flat libSystem.tbd, no dylibs and no dyld
set(_puredarwin_prebuilt_link_only FALSE)
if(NOT EXISTS "${_puredarwin_prebuilt_libsystem_b}")
    set(_puredarwin_prebuilt_link_only TRUE)
endif()
# an umbrella libSystem ships a flat stub to link against, its re-exports only resolve on the target
if(EXISTS "${_puredarwin_prebuilt_libsystem_root}/usr/lib/libSystem.tbd")
    set(_puredarwin_prebuilt_libsystem_b "${_puredarwin_prebuilt_libsystem_root}/usr/lib/libSystem.tbd")
    set(_puredarwin_prebuilt_libsystem "${_puredarwin_prebuilt_libsystem_b}")
endif()
set(_puredarwin_prebuilt_libdyld "${_puredarwin_prebuilt_libsystem_root}/usr/lib/system/libdyld.dylib")
set(_puredarwin_prebuilt_libsystem_kernel "${_puredarwin_prebuilt_libsystem_root}/usr/lib/system/libsystem_kernel.a")
set(_puredarwin_prebuilt_libsyscall_traps "${_puredarwin_prebuilt_libsystem_root}/usr/lib/system/syscalls.a")
set(_puredarwin_prebuilt_dyld "${_puredarwin_prebuilt_libsystem_root}/usr/lib/dyld")

set(_puredarwin_prebuilt_required
    "${_puredarwin_prebuilt_libsystem_b}"
    "${_puredarwin_prebuilt_libsystem}")
if(NOT _puredarwin_prebuilt_link_only)
    list(APPEND _puredarwin_prebuilt_required
        "${_puredarwin_prebuilt_libdyld}"
        "${_puredarwin_prebuilt_dyld}")
    # libSystem.B.dylib reexports /usr/lib/system/libdyld.dylib. When linking
    # against a prebuilt libSystem with an SDK sysroot, ld otherwise resolves
    # that install name to the SDK's arm64/x86_64 TBD stub instead of the
    # architecture-matched dyld built alongside libSystem.
    add_link_options(
        "-Wl,-L,${_puredarwin_prebuilt_libsystem_root}/usr/lib/system"
        "-Wl,-dylib_file,/usr/lib/system/libdyld.dylib:${_puredarwin_prebuilt_libdyld}")
endif()

foreach(_puredarwin_prebuilt_path ${_puredarwin_prebuilt_required})
    if(NOT EXISTS "${_puredarwin_prebuilt_path}")
        message(FATAL_ERROR "Missing prebuilt libSystem artifact: ${_puredarwin_prebuilt_path}")
    endif()
endforeach()

add_library(libSystem_B_stub SHARED IMPORTED GLOBAL)
set_target_properties(libSystem_B_stub PROPERTIES
    IMPORTED_LOCATION "${_puredarwin_prebuilt_libsystem_b}")

if(_puredarwin_prebuilt_link_only)
    # the flat stub already holds libdyld's symbols. Targets name dyld only to be
    # ordered after it, and nothing built against a link-only root runs it.
    add_custom_target(dyld)
else()
    add_library(libdyld SHARED IMPORTED GLOBAL)
    set_target_properties(libdyld PROPERTIES
        IMPORTED_LOCATION "${_puredarwin_prebuilt_libdyld}")

    add_executable(dyld IMPORTED GLOBAL)
    set_target_properties(dyld PROPERTIES
        IMPORTED_LOCATION "${_puredarwin_prebuilt_dyld}")
endif()

# the headers-only src/Libraries defines libsystem_kernel_static itself, for its MIG headers
if(NOT PUREDARWIN_LIBSYSTEM_HEADERS_ONLY)
    if(EXISTS "${_puredarwin_prebuilt_libsystem_kernel}")
        add_library(libsystem_kernel_static STATIC IMPORTED GLOBAL)
        set_target_properties(libsystem_kernel_static PROPERTIES
            IMPORTED_LOCATION "${_puredarwin_prebuilt_libsystem_kernel}")
    endif()

    if(EXISTS "${_puredarwin_prebuilt_libsyscall_traps}")
        add_library(libsyscall_traps STATIC IMPORTED GLOBAL)
        set_target_properties(libsyscall_traps PROPERTIES
            IMPORTED_LOCATION "${_puredarwin_prebuilt_libsyscall_traps}")
    endif()
endif()
