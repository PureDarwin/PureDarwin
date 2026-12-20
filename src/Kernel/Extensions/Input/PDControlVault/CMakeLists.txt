# SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# Copyright (c) 2026 The PureDarwin Project
# PDControlVault: the command interface of a ControlVault fingerprint device, handed to cvfpd through a user client
add_kext_bundle(PDControlVault.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDControlVault BUNDLE_VERSION 1.0.0)
set_property(TARGET PDControlVault.kext PROPERTY OUTPUT_NAME PDControlVault)

target_sources(PDControlVault.kext PRIVATE
    PDControlVault.cpp
)

target_include_directories(PDControlVault.kext PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../xnu/EXTERNAL_HEADERS)
target_link_libraries(PDControlVault.kext PRIVATE IOUSBFamilyHeaders xnu_kernel_private_headers)
target_compile_definitions(PDControlVault.kext PRIVATE __PRIVATE_SPI__)
target_compile_options(PDControlVault.kext PRIVATE
    -Wno-sign-conversion -Wno-implicit-int-conversion -Wno-shorten-64-to-32
    -Wno-deprecated-declarations)
set_property(TARGET PDControlVault.kext PROPERTY CXX_STANDARD 14)
install(TARGETS PDControlVault.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
