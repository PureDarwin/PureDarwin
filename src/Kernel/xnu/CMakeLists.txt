find_program(dsymutil_path NAMES dsymutil llvm-dsymutil REQUIRED)
# xnu 12377 derives the Darwin version from an SDK/KDK System.kext PD doesn't ship,
# so this is the version PD advertises (Darwin 25 = macOS 26), not the xnu tag.
set(PUREDARWIN_DARWIN_KERNEL_VERSION "25.5.0" CACHE STRING "Darwin kernel version reported by the build")
# the upstream xnu tag this tree is built from
set(PUREDARWIN_XNU_SOURCE_VERSION "xnu-12377.121.6")


execute_process(
    COMMAND make --version
    OUTPUT_VARIABLE _xnu_make_version_output
    ERROR_QUIET
)
set(XNU_MAKE_OUTPUT_SYNC_FLAG "")
if(_xnu_make_version_output MATCHES "GNU Make ([0-9]+)\\.")
    if(CMAKE_MATCH_1 GREATER_EQUAL 4)
        set(XNU_MAKE_OUTPUT_SYNC_FLAG "--output-sync=recurse")
    endif()
endif()

# XNU build arch. x86_64 installs the i386/ machine headers (machine/types.h
# includes "i386/types.h"); arm64 installs arm/ and needs a MACHINE_CONFIGS.
# ARMv6 has no integer divide and no 64-bit ALU, so the kernel references
# compiler-rt builtins that no 64-bit target needs. -lcc_kext (the default
# LD_KERNEL_LIBS) is Apple's kext-safe runtime, which we do not have; point the
# link at the builtins archive this tree builds instead.
if(PUREDARWIN_KERNEL_COMPILER_RT)
    set(XNU_LD_KERNEL_LIBS "LD_KERNEL_LIBS=${PUREDARWIN_KERNEL_COMPILER_RT}")
else()
    set(XNU_LD_KERNEL_LIBS "")
endif()

if(PUREDARWIN_ARM32)
    # 32-bit ARM has no board at the moment, so the machine config must be given.
    set(XNU_ARCH_CONFIGS ARM)
    if(NOT DEFINED PUREDARWIN_ARM32_MACHINE_CONFIG)
        message(FATAL_ERROR "32-bit ARM needs PUREDARWIN_ARM32_MACHINE_CONFIG")
    endif()
    set(XNU_MACHINE_CONFIGS MACHINE_CONFIGS=${PUREDARWIN_ARM32_MACHINE_CONFIG})
elseif(PUREDARWIN_RISCV64)
    set(XNU_ARCH_CONFIGS RISCV64)
    if(NOT DEFINED PUREDARWIN_RISCV64_MACHINE_CONFIG)
        set(PUREDARWIN_RISCV64_MACHINE_CONFIG VIRT)
    endif()
    set(XNU_MACHINE_CONFIGS MACHINE_CONFIGS=${PUREDARWIN_RISCV64_MACHINE_CONFIG})
elseif(PUREDARWIN_ARM64)
    set(XNU_ARCH_CONFIGS ARM64)
    if(NOT DEFINED PUREDARWIN_ARM64_MACHINE_CONFIG)
        set(PUREDARWIN_ARM64_MACHINE_CONFIG BCM2837)
    endif()
    set(XNU_MACHINE_CONFIGS MACHINE_CONFIGS=${PUREDARWIN_ARM64_MACHINE_CONFIG})
else()
    set(XNU_ARCH_CONFIGS X86_64)
    set(XNU_MACHINE_CONFIGS "")
endif()

if(PUREDARWIN_NIX_TOOLCHAIN)
    # Real cctools ld64 (see the native-ld configure in build.nix), not
    # nixpkgs' ld64.lld - lld's Mach-O port doesn't implement "-kernel
    # -static" kernel-linking mode (drops -kernel silently, mis-parses
    # -platform_version) and never emits a correct entry-point load
    # command, so a kernel linked with it fails to boot ("failed to find
    # entry vmaddr"). Everything else still links fine with lld.
    set(XNU_LD_PATH "$ENV{NIX_NATIVE_LD_PATH}")
    get_filename_component(_nix_native_ld_dir "$ENV{NIX_NATIVE_LD_PATH}" DIRECTORY)
    if(EXISTS "${_nix_native_ld_dir}/strip")
        set(XNU_STRIP_PATH "${_nix_native_ld_dir}/strip")
    else()
        set(XNU_STRIP_PATH "$ENV{NIX_DARWIN_TOOLCHAIN_DIR}/x86_64-apple-darwin20.4-strip")
    endif()
    set(XNU_LIPO_PATH "$ENV{NIX_DARWIN_TOOLCHAIN_DIR}/x86_64-apple-darwin20.4-lipo")
    set(XNU_NM_PATH "$ENV{NIX_DARWIN_TOOLCHAIN_DIR}/x86_64-apple-darwin20.4-nm")
    set(XNU_HOST_CC_PATH "$ENV{NIX_HOST_CC_PATH}")
else()
    if(NOT CMAKE_HOST_APPLE)
        get_filename_component(_xnu_ar_name "${CMAKE_AR}" NAME)
        if(_xnu_ar_name MATCHES "^(.+)-ar$")
            set(_xnu_triple "${CMAKE_MATCH_1}")
            find_program(XNU_NATIVE_LD_EXECUTABLE NAMES "${_xnu_triple}-ld")
            find_program(XNU_NATIVE_STRIP_EXECUTABLE NAMES "${_xnu_triple}-strip")
            find_program(XNU_NATIVE_LIPO_EXECUTABLE NAMES "${_xnu_triple}-lipo")
            find_program(XNU_NATIVE_NM_EXECUTABLE NAMES "${_xnu_triple}-nm")
        endif()
    elseif(PUREDARWIN_HOST_LD)
        # A Darwin host already has a real ld, resolved once in
        # cmake/crosscompile.cmake. Use it: the fallback below is
        # $<TARGET_FILE:host_ld>, and a generator expression naming a target is
        # itself a build dependency on it - so the kernel would pull in the
        # in-tree ld64, which cannot be built from this component at all (ld64
        # needs the CommonCrypto/corecrypto private headers, and the kernel
        # source filter does not ship those directories).
        set(XNU_NATIVE_LD_EXECUTABLE "${PUREDARWIN_HOST_LD}")
    endif()
    if(XNU_NATIVE_LD_EXECUTABLE)
        set(XNU_LD_PATH "${XNU_NATIVE_LD_EXECUTABLE}")
    else()
        set(XNU_LD_PATH "$<TARGET_FILE:host_ld>")
    endif()
    if(XNU_NATIVE_STRIP_EXECUTABLE)
        set(XNU_STRIP_PATH "${XNU_NATIVE_STRIP_EXECUTABLE}")
    else()
        set(XNU_STRIP_PATH "$<TARGET_FILE:host_strip>")
    endif()
    if(XNU_NATIVE_LIPO_EXECUTABLE)
        set(XNU_LIPO_PATH "${XNU_NATIVE_LIPO_EXECUTABLE}")
    else()
        set(XNU_LIPO_PATH "$<TARGET_FILE:host_lipo>")
    endif()
    if(XNU_NATIVE_NM_EXECUTABLE)
        set(XNU_NM_PATH "${XNU_NATIVE_NM_EXECUTABLE}")
    else()
        set(XNU_NM_PATH "$<TARGET_FILE:host_nm>")
    endif()
    set(XNU_HOST_CC_PATH "")
endif()
if(XNU_HOST_CC_PATH)
    set(XNU_HOST_CC_ENV "HOST_CC=${XNU_HOST_CC_PATH}")
else()
    set(XNU_HOST_CC_ENV "")
endif()

# codesign_allocate, the ctf tools, nmedit and libtool built here are Darwin binaries,
# a Linux host takes the cross toolchain's through xcrun, so the kernel doesn't wait on them.
set(_xnu_darwin_host_tools host_codesign_allocate host_ctfconvert host_ctfmerge
    host_ctf_insert host_nmedit host_libtool)
# The nix toolchain takes them from the build environment on a Mac too.
if(CMAKE_HOST_APPLE AND NOT PUREDARWIN_NIX_TOOLCHAIN)
    set(_xnu_build_darwin_host_tools TRUE)
else()
    set(_xnu_build_darwin_host_tools FALSE)
endif()
foreach(_tool IN LISTS _xnu_darwin_host_tools)
    if(_xnu_build_darwin_host_tools)
        set(_xnu_path_${_tool} "$<TARGET_FILE:${_tool}>")
    else()
        set(_xnu_path_${_tool} "")
    endif()
endforeach()

# ctfconvert, ctfmerge and ctf_insert built for the host, given as a directory: the kernel
# then gets a dSYM and its CTF, which dtrace reads kernel types from
set(PUREDARWIN_XNU_CTF_TOOLS "" CACHE PATH "Directory with host ctfconvert, ctfmerge and ctf_insert")
if(PUREDARWIN_XNU_CTF_TOOLS)
    set(_xnu_path_host_ctfconvert ${PUREDARWIN_XNU_CTF_TOOLS}/ctfconvert)
    set(_xnu_path_host_ctfmerge ${PUREDARWIN_XNU_CTF_TOOLS}/ctfmerge)
    set(_xnu_path_host_ctf_insert ${PUREDARWIN_XNU_CTF_TOOLS}/ctf_insert)
    # the dSYM rule runs dsymutil through $(BASH), which nothing else sets here
    find_program(_xnu_bash bash REQUIRED)
    set(_xnu_ctf_flags BUILD_DSYM=1 DO_CTFMERGE=1 BASH=${_xnu_bash})
    # the cross toolchain's xcrun finds them on PATH
    set(_xnu_ctf_env "PATH=${PUREDARWIN_XNU_CTF_TOOLS}:$ENV{PATH}")
else()
    set(_xnu_ctf_flags BUILD_DSYM=0 DO_CTFMERGE=0)
    set(_xnu_ctf_env "")
endif()

set(PUREDARWIN_XNU_KERNEL_CONFIG "RELEASE" CACHE STRING
    "XNU kernel configuration to build: RELEASE, DEVELOPMENT, DEBUG, or KASAN")
set_property(CACHE PUREDARWIN_XNU_KERNEL_CONFIG PROPERTY STRINGS
    RELEASE DEVELOPMENT DEBUG KASAN)
string(TOUPPER "${PUREDARWIN_XNU_KERNEL_CONFIG}" PUREDARWIN_XNU_KERNEL_CONFIG)
if(NOT PUREDARWIN_XNU_KERNEL_CONFIG MATCHES "^(RELEASE|DEVELOPMENT|DEBUG|KASAN)$")
    message(FATAL_ERROR
        "Unsupported PUREDARWIN_XNU_KERNEL_CONFIG='${PUREDARWIN_XNU_KERNEL_CONFIG}'")
endif()

file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/xnu_header_install)
# the built-in corecrypto headers come from the external corecrypto tree, pd_corecrypto fills its gaps
if(NOT PD_CORECRYPTO_DIR)
    message(FATAL_ERROR "xnu needs PD_CORECRYPTO_DIR, the external corecrypto tree")
endif()
set(_xnu_corecrypto_incflags "-I${CMAKE_CURRENT_SOURCE_DIR}/pd_corecrypto/include")
foreach(_dir IN LISTS PD_CORECRYPTO_INCLUDE_DIRS)
    string(APPEND _xnu_corecrypto_incflags " -I${_dir}")
endforeach()
# a prebuilt header install goes where the in-tree one would, so kexts see the same paths
set(PUREDARWIN_PREBUILT_XNU_HEADERS "" CACHE PATH "Prebuilt xnu header install to use instead of building it")
if(PUREDARWIN_PREBUILT_XNU_HEADERS)
    file(COPY ${PUREDARWIN_PREBUILT_XNU_HEADERS}/ DESTINATION ${CMAKE_CURRENT_BINARY_DIR}/xnu_header_install
        NO_SOURCE_PERMISSIONS)
    add_custom_target(xnu_headers.extproj)
else()
externalproject_add(xnu_headers.extproj
    PREFIX ${CMAKE_CURRENT_BINARY_DIR}/xnu_header_build
    SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}
    CONFIGURE_COMMAND "" # disable auto CMake configure
    BUILD_COMMAND
        ${CMAKE_COMMAND}
            -D XNU_SRC=${CMAKE_CURRENT_SOURCE_DIR}
            -D DARWIN_KERNEL_VERSION=${PUREDARWIN_DARWIN_KERNEL_VERSION}
            -D XNU_OBJ=<BINARY_DIR>
            -D CODESIGN_ALLOCATE_PATH=${_xnu_path_host_codesign_allocate}
            -D CTFCONVERT_PATH=${_xnu_path_host_ctfconvert}
            -D CTFMERGE_PATH=${_xnu_path_host_ctfmerge}
            -D CTFINSERT_PATH=${_xnu_path_host_ctf_insert}
            -D AVAILABILITY_PL_PATH=$<TARGET_FILE:availability.pl>
            -D MIG_PATH=${PUREDARWIN_SOURCE_DIR}/tools/mig/mig.sh
            -D MIGCOM_PATH=$<TARGET_FILE:migcom>
            -D STRIP_PATH=${XNU_STRIP_PATH}
            -D LIPO_PATH=${XNU_LIPO_PATH}
            -D NM_PATH=${XNU_NM_PATH}
            -D NMEDIT_PATH=${_xnu_path_host_nmedit}
            -D LIBTOOL_PATH=${_xnu_path_host_libtool}
            -D UNIFDEF_PATH=$<TARGET_FILE:unifdef>
            -D DSYMUTIL_PATH=${dsymutil_path}
            "-DPD_CORECRYPTO_INCFLAGS=${_xnu_corecrypto_incflags}"
            -D PD_CORECRYPTO_DIR=${PD_CORECRYPTO_DIR}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/preprocess_files.cmake
    COMMAND
        # installhdrs builds XNU's SETUP helpers as native Linux host tools.
        # Do not export the Mach-O kernel linker here: native clang will pass
        # ELF linker options (for example --hash-style=gnu), which cctools
        # ld64 correctly rejects.
        ${CMAKE_COMMAND} -E env ${XNU_HOST_CC_ENV} --unset=LD --unset=CC --unset=CXX --unset=STRIP --unset=NM --unset=CTFCONVERT --unset=CTFMERGE --unset=CTFINSERT
        make -C <SOURCE_DIR> installhdrs ARCH_CONFIGS=${XNU_ARCH_CONFIGS} ${XNU_MACHINE_CONFIGS} BUILD_LTO=0
            RC_DARWIN_KERNEL_VERSION=${PUREDARWIN_DARWIN_KERNEL_VERSION}
            BUILD_WERROR=0 BUILD_DSYM=0 PUREDARWIN_SKIP_SYMBOLSETS=1 DO_CTFMERGE=0 KERNEL_CONFIGS=${PUREDARWIN_XNU_KERNEL_CONFIG}
            SRCROOT=${CMAKE_CURRENT_SOURCE_DIR} OBJROOT=<BINARY_DIR>
            DSTROOT=${CMAKE_CURRENT_BINARY_DIR}/xnu_header_install
    INSTALL_COMMAND "" # installed during build
    USES_TERMINAL_CONFIGURE TRUE
    USES_TERMINAL_BUILD TRUE
)
add_dependencies(xnu_headers.extproj migcom unifdef availability.pl)
# the nix toolchain supplies strip, lipo and nm itself (XNU_*_PATH above)
if(NOT PUREDARWIN_NIX_TOOLCHAIN)
    add_dependencies(xnu_headers.extproj host_strip host_lipo host_nm)
endif()
if(_xnu_build_darwin_host_tools)
    add_dependencies(xnu_headers.extproj ${_xnu_darwin_host_tools})
endif()
endif()

add_library(xnu_headers INTERFACE)
add_dependencies(xnu_headers xnu_headers.extproj)
target_include_directories(xnu_headers INTERFACE
    ${CMAKE_CURRENT_BINARY_DIR}/xnu_header_install/usr/include
)
add_library(xnu_private_headers INTERFACE)
add_dependencies(xnu_private_headers xnu_headers.extproj)
target_include_directories(xnu_private_headers INTERFACE
    ${CMAKE_CURRENT_BINARY_DIR}/xnu_header_install/usr/local/include
    ${CMAKE_CURRENT_BINARY_DIR}/xnu_header_install/System/Library/Frameworks/System.framework/Versions/B/PrivateHeaders
)
target_compile_options(xnu_private_headers INTERFACE
    -F${CMAKE_CURRENT_BINARY_DIR}/xnu_header_install/System/Library/Frameworks
)
add_library(xnu_kernel_headers INTERFACE)
add_dependencies(xnu_kernel_headers xnu_headers.extproj)
target_include_directories(xnu_kernel_headers INTERFACE
    ${CMAKE_CURRENT_BINARY_DIR}/xnu_header_install/System/Library/Frameworks/Kernel.framework/Versions/A/Headers
)
add_library(xnu_kernel_private_headers INTERFACE)
add_dependencies(xnu_kernel_private_headers xnu_headers.extproj)
target_include_directories(xnu_kernel_private_headers INTERFACE
    ${CMAKE_CURRENT_BINARY_DIR}/xnu_header_install/System/Library/Frameworks/Kernel.framework/Versions/A/PrivateHeaders
)

# libkern/crypto's installed headers include <corecrypto/*.h>, which only the external tree has
foreach(_target xnu_kernel_headers xnu_kernel_private_headers)
    target_include_directories(${_target} INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/pd_corecrypto/include ${PD_CORECRYPTO_INCLUDE_DIRS})
endforeach()

# a kexts-only build has no kernel to build or install
if(PUREDARWIN_KEXTS_ONLY)
    return()
endif()

externalproject_add(xnu
    PREFIX ${CMAKE_CURRENT_BINARY_DIR}/xnu_build
    SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}
    CONFIGURE_COMMAND "" # disable auto CMake configure
    BUILD_COMMAND
        ${CMAKE_COMMAND}
            -D XNU_SRC=${CMAKE_CURRENT_SOURCE_DIR}
            -D XNU_OBJ=<BINARY_DIR>
            -D CODESIGN_ALLOCATE_PATH=${_xnu_path_host_codesign_allocate}
            -D CTFCONVERT_PATH=${_xnu_path_host_ctfconvert}
            -D CTFMERGE_PATH=${_xnu_path_host_ctfmerge}
            -D CTFINSERT_PATH=${_xnu_path_host_ctf_insert}
            -D AVAILABILITY_PL_PATH=$<TARGET_FILE:availability.pl>
            -D LD_PATH=${XNU_LD_PATH}
            -D MIG_PATH=${PUREDARWIN_SOURCE_DIR}/tools/mig/mig.sh
            -D MIGCOM_PATH=$<TARGET_FILE:migcom>
            -D STRIP_PATH=${XNU_STRIP_PATH}
            -D LIPO_PATH=${XNU_LIPO_PATH}
            -D NM_PATH=${XNU_NM_PATH}
            -D NMEDIT_PATH=${_xnu_path_host_nmedit}
            -D LIBTOOL_PATH=${_xnu_path_host_libtool}
            -D UNIFDEF_PATH=$<TARGET_FILE:unifdef>
            -D DSYMUTIL_PATH=${dsymutil_path}
            -D FIREHOSE_KERNEL_LIBRARY_PATH=$<TARGET_FILE:libfirehose_kernel>
            -D FIREHOSE_KERNEL_HEADER_PATH=$<TARGET_PROPERTY:libfirehose_kernel,INTERFACE_INCLUDE_DIRECTORIES>
            -D PTHREAD_HEADER_PATH=$<TARGET_PROPERTY:pthread_common_headers,INTERFACE_INCLUDE_DIRECTORIES>
            "-DPD_CORECRYPTO_INCFLAGS=${_xnu_corecrypto_incflags}"
            -D PD_CORECRYPTO_DIR=${PD_CORECRYPTO_DIR}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/preprocess_files.cmake
    COMMAND
        # kern.version names the source tag like Apple's builds, xnu-12377.121.6~1/RELEASE_X86_64
        ${CMAKE_COMMAND} -E env LD=${XNU_LD_PATH} STRIP=${XNU_STRIP_PATH} PUREDARWIN_XNU_TAG=${PUREDARWIN_XNU_SOURCE_VERSION}~1 ${XNU_HOST_CC_ENV} ${_xnu_ctf_env} --unset=CC --unset=CXX --unset=NM --unset=CTFCONVERT --unset=CTFMERGE --unset=CTFINSERT
        make ${XNU_MAKE_OUTPUT_SYNC_FLAG} -C <SOURCE_DIR> install ARCH_CONFIGS=${XNU_ARCH_CONFIGS} ${XNU_MACHINE_CONFIGS} ${XNU_LD_KERNEL_LIBS} BUILD_LTO=0
            RC_DARWIN_KERNEL_VERSION=${PUREDARWIN_DARWIN_KERNEL_VERSION}
            BUILD_WERROR=0 ${_xnu_ctf_flags} PUREDARWIN_SKIP_SYMBOLSETS=1 KERNEL_CONFIGS=${PUREDARWIN_XNU_KERNEL_CONFIG}
            SRCROOT=${CMAKE_CURRENT_SOURCE_DIR} OBJROOT=<BINARY_DIR>
            SYMROOT=${CMAKE_CURRENT_BINARY_DIR}/xnu_sym DSTROOT=${CMAKE_CURRENT_BINARY_DIR}/xnu
    INSTALL_COMMAND "" # installed during build
    USES_TERMINAL_CONFIGURE TRUE
    USES_TERMINAL_BUILD TRUE
)
set(_xnu_dependencies
    xnu_headers libfirehose_kernel
    migcom host_strip host_lipo host_nm unifdef availability.pl host_ld
    dyld_availability_headers
)
# host_ld is the in-tree ld64, needed only when nothing else can link Mach-O.
# The nix toolchain supplies NATIVE_LD64_EXECUTABLE and a Darwin host has a real
# ld (see cmake/crosscompile.cmake), so in both cases building it is wasted work
# - and on a Darwin host it cannot be built from this component at all, since
# ld64 needs the CommonCrypto/corecrypto private headers and the kernel source
# filter does not ship those directories.
if(PUREDARWIN_NIX_TOOLCHAIN OR CMAKE_HOST_APPLE)
    list(REMOVE_ITEM _xnu_dependencies host_ld)
endif()
if(PUREDARWIN_NIX_TOOLCHAIN)
    list(REMOVE_ITEM _xnu_dependencies host_strip host_lipo host_nm)
endif()
if(_xnu_build_darwin_host_tools)
    list(APPEND _xnu_dependencies ${_xnu_darwin_host_tools})
endif()
add_dependencies(xnu ${_xnu_dependencies})

install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/xnu/System/Library/Frameworks/Kernel.framework/Versions/A/Resources DESTINATION System/Library/Frameworks/Kernel.framework/Versions/A COMPONENT BaseSystem)
install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/xnu/System/Library/Frameworks/Kernel.framework/Versions/A/Headers DESTINATION System/Library/Frameworks/Kernel.framework/Versions/A COMPONENT DeveloperTools)
install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/xnu/System/Library/Frameworks/Kernel.framework/Versions/A/PrivateHeaders DESTINATION System/Library/Frameworks/Kernel.framework/Versions/A COMPONENT DeveloperInternal)

# Note: This really ought to be associated with a custom build command like 'install_framework_symlinks' or something
install_symlink(System/Library/Frameworks/Kernel.framework/Versions/Current Versions/A COMPONENT BaseSystem)
install_symlink(System/Library/Frameworks/Kernel.framework/Resources Versions/Current/Resources COMPONENT BaseSystem)
install_symlink(System/Library/Frameworks/Kernel.framework/Headers Versions/Current/Headers COMPONENT DeveloperTools)
install_symlink(System/Library/Frameworks/Kernel.framework/PrivateHeaders Versions/Current COMPONENT DeveloperInternal)

install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/xnu/System/Library/Frameworks/System.framework/Versions/B/PrivateHeaders DESTINATION System/Library/Frameworks/System.framework/Versions/B COMPONENT DeveloperInternal)

install_symlink(System/Library/Frameworks/System.framework/Versions/Current Versions/B COMPONENT BaseSystem)
install_symlink(System/Library/Frameworks/System.framework/PrivateHeaders Versions/Current COMPONENT DeveloperInternal)

install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/xnu/System/Library/Frameworks/DriverKit.framework/Versions/A/Headers DESTINATION System/Library/Frameworks/DriverKit.framework/Versions/A COMPONENT DeveloperTools)
install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/xnu/System/Library/Frameworks/DriverKit.framework/Versions/A/PrivateHeaders DESTINATION System/Library/Frameworks/DriverKit.framework/Versions/A COMPONENT DeveloperInternal)

install_symlink(System/Library/Frameworks/DriverKit.framework/Versions/Current Versions/A COMPONENT BaseSystem)
install_symlink(System/Library/Frameworks/DriverKit.framework/Headers Versions/Current/Headers COMPONENT DeveloperTools)
install_symlink(System/Library/Frameworks/DriverKit.framework/PrivateHeaders Versions/Current COMPONENT DeveloperInternal)

install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/xnu/System/Library/Frameworks/IOKit.framework/Versions/A/Headers DESTINATION System/Library/Frameworks/IOKit.framework/Versions/A COMPONENT DeveloperTools)
install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/xnu/System/Library/Frameworks/IOKit.framework/Versions/A/PrivateHeaders DESTINATION System/Library/Frameworks/IOKit.framework/Versions/A COMPONENT DeveloperInternal)

install_symlink(System/Library/Frameworks/IOKit.framework/Versions/Current Versions/A COMPONENT BaseSystem)
install_symlink(System/Library/Frameworks/IOKit.framework/Headers Versions/Current/Headers COMPONENT DeveloperTools)
install_symlink(System/Library/Frameworks/IOKit.framework/PrivateHeaders Versions/Current COMPONENT DeveloperInternal)

install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/xnu/System/Library/Kernels DESTINATION System/Library COMPONENT BaseSystem)
install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/xnu/System/Library/Extensions DESTINATION System/Library COMPONENT BaseSystem)

install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/xnu/usr/include DESTINATION usr COMPONENT DeveloperTools)
install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/xnu/usr/lib DESTINATION usr COMPONENT BaseSystem)
install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/xnu/usr/libexec DESTINATION usr COMPONENT BaseSystem)
install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/xnu/usr/share/man DESTINATION usr/share COMPONENT BaseSystem)
install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/xnu/usr/share/misc DESTINATION usr/share COMPONENT BaseSystem)
install(DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/xnu/usr/local DESTINATION usr COMPONENT DeveloperInternal)
