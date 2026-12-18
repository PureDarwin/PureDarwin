# SPDX-License-Identifier: BSD-2-Clause
# Copyright (c) 2026 The PureDarwin Project
add_darwin_executable(lspci MACOSX_VERSION_MIN 26.5)

get_target_property(_lspci_opts lspci COMPILE_OPTIONS)
if(_lspci_opts)
    list(REMOVE_ITEM _lspci_opts -nostdinc)
    set_target_properties(lspci PROPERTIES COMPILE_OPTIONS "${_lspci_opts}")
endif()

target_sources(lspci PRIVATE lspci.c)

target_compile_options(lspci PRIVATE
    -isysroot ${PUREDARWIN_MACOSX_SDK}
    -fno-builtin
    -fno-stack-protector
)

target_link_options(lspci PRIVATE
    -nostdlib
    -Wl,-L,$<TARGET_FILE_DIR:libSystem_B_stub>
    -Wl,-dylinker_install_name,/usr/lib/dyld
    -Wl,-platform_version,macos,26.5,26.5
    -lSystem
)

add_dependencies(lspci libSystem_B_stub dyld)

install(TARGETS lspci DESTINATION usr/bin COMPONENT BaseSystem)

# the IORegistry: IOKit and CoreFoundation of the SDK
target_link_options(lspci PRIVATE -F${PUREDARWIN_MACOSX_SDK}/System/Library/Frameworks
    -Wl,-framework,IOKit -Wl,-framework,CoreFoundation)
