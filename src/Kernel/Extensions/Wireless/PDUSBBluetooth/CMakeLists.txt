# SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# Copyright (c) 2026 The PureDarwin Project
# PDUSBBluetooth: Bluetooth HCI over USB (Bluetooth Core 5.4, Vol 4, Part B), handed to userland through a user client
add_kext_bundle(PDUSBBluetooth.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDUSBBluetooth BUNDLE_VERSION 1.0.0)
set_property(TARGET PDUSBBluetooth.kext PROPERTY OUTPUT_NAME PDUSBBluetooth)

target_sources(PDUSBBluetooth.kext PRIVATE
    PDUSBBluetooth.cpp
)

target_include_directories(PDUSBBluetooth.kext PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../xnu/EXTERNAL_HEADERS)
target_link_libraries(PDUSBBluetooth.kext PRIVATE IOUSBFamilyHeaders xnu_kernel_private_headers)
target_compile_definitions(PDUSBBluetooth.kext PRIVATE __PRIVATE_SPI__)
target_compile_options(PDUSBBluetooth.kext PRIVATE
    -Wno-sign-conversion -Wno-implicit-int-conversion -Wno-shorten-64-to-32
    -Wno-deprecated-declarations)
set_property(TARGET PDUSBBluetooth.kext PROPERTY CXX_STANDARD 14)
install(TARGETS PDUSBBluetooth.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
