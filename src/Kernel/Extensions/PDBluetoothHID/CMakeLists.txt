# SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# PDBluetoothHID: HID devices whose reports come from the Bluetooth host stack in userland, through /dev/bthid
add_kext_bundle(PDBluetoothHID.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDBluetoothHID BUNDLE_VERSION 1.0.0)
set_property(TARGET PDBluetoothHID.kext PROPERTY OUTPUT_NAME PDBluetoothHID)
target_sources(PDBluetoothHID.kext PRIVATE PDBluetoothHID.cpp)

target_include_directories(PDBluetoothHID.kext PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../IOHIDFamily/IOHIDSystem
    ${CMAKE_CURRENT_SOURCE_DIR}/../IOHIDFamily/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../IOHIDFamily/IOHIDFamily
    ${CMAKE_CURRENT_SOURCE_DIR}/../IOHIDFamily
)
target_link_libraries(PDBluetoothHID.kext PRIVATE xnu_kernel_private_headers)
target_compile_options(PDBluetoothHID.kext PRIVATE
    "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/../IOHIDFamily/include/pd_hid_compat.h"
    -Wno-sign-conversion -Wno-implicit-int-conversion -Wno-shorten-64-to-32)
set_property(TARGET PDBluetoothHID.kext PROPERTY CXX_STANDARD 14)
install(TARGETS PDBluetoothHID.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
