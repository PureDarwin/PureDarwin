# SPDX-License-Identifier: BSD-2-Clause
# Copyright (c) 2026 The PureDarwin Project
add_darwin_executable(ip MACOSX_VERSION_MIN 26.5)

get_target_property(_ip_opts ip COMPILE_OPTIONS)
if(_ip_opts)
    list(REMOVE_ITEM _ip_opts -nostdinc)
    set_target_properties(ip PROPERTIES COMPILE_OPTIONS "${_ip_opts}")
endif()

target_sources(ip PRIVATE ip.c)

target_compile_options(ip PRIVATE
    -isysroot ${PUREDARWIN_MACOSX_SDK}
    -fno-builtin
    -fno-stack-protector
)

target_link_options(ip PRIVATE
    -nostdlib
    -Wl,-L,$<TARGET_FILE_DIR:libSystem_B_stub>
    -Wl,-dylinker_install_name,/usr/lib/dyld
    -Wl,-platform_version,macos,26.5,26.5
    -lSystem
)

add_dependencies(ip libSystem_B_stub dyld)

install(TARGETS ip DESTINATION usr/bin COMPONENT BaseSystem)
