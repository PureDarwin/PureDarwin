# CMakeLists.txt - usb-c connector state over ucsi and glink for the x1e80100
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
add_kext_bundle(PDQcomUCSI.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.kext.PDQcomUCSI BUNDLE_VERSION 1.0.0)
set_property(TARGET PDQcomUCSI.kext PROPERTY OUTPUT_NAME PDQcomUCSI)
target_sources(PDQcomUCSI.kext PRIVATE PDQcomUCSI.cpp)
target_link_libraries(PDQcomUCSI.kext PRIVATE PDQcomGlinkHeaders xnu_kernel_private_headers)
set_property(TARGET PDQcomUCSI.kext PROPERTY CXX_STANDARD 14)
install(TARGETS PDQcomUCSI.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
