# CMakeLists.txt - on-die temperature sensors of the x1e80100
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
add_kext_bundle(PDQcomTsens.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.kext.PDQcomTsens BUNDLE_VERSION 1.0.0)
set_property(TARGET PDQcomTsens.kext PROPERTY OUTPUT_NAME PDQcomTsens)
target_sources(PDQcomTsens.kext PRIVATE PDQcomTsens.cpp)
target_link_libraries(PDQcomTsens.kext PRIVATE xnu_kernel_private_headers)
set_property(TARGET PDQcomTsens.kext PROPERTY CXX_STANDARD 14)
install(TARGETS PDQcomTsens.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
