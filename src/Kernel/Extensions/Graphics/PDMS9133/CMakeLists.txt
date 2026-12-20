# CMakeLists.txt - the MacroSilicon MS9133 USB 3.0 to HDMI adapter as a display, not in any boot KC
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
add_kext_bundle(PDMS9133.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDMS9133 BUNDLE_VERSION 1.0.0)
set_property(TARGET PDMS9133.kext PROPERTY OUTPUT_NAME PDMS9133)

target_sources(PDMS9133.kext PRIVATE
    PDMS9133.cpp
)

target_include_directories(PDMS9133.kext PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../IOGraphicsFamily
    ${CMAKE_CURRENT_SOURCE_DIR}/../../Input/IOHIDFamily/IOHIDSystem)
target_link_libraries(PDMS9133.kext PRIVATE IOUSBFamilyHeaders xnu_kernel_private_headers)
target_compile_options(PDMS9133.kext PRIVATE
    -Wno-sign-conversion -Wno-implicit-int-conversion -Wno-shorten-64-to-32
    -Wno-deprecated-declarations -Wno-unused-parameter)
set_property(TARGET PDMS9133.kext PROPERTY CXX_STANDARD 14)
install(TARGETS PDMS9133.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
