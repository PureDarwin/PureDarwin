# CMakeLists.txt - cpu frequency control over scmi and the cpucp mailbox of the x1e80100
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
add_kext_bundle(PDQcomSCMI.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.kext.PDQcomSCMI BUNDLE_VERSION 1.0.0)
set_property(TARGET PDQcomSCMI.kext PROPERTY OUTPUT_NAME PDQcomSCMI)
target_sources(PDQcomSCMI.kext PRIVATE PDQcomSCMI.cpp)
target_link_libraries(PDQcomSCMI.kext PRIVATE xnu_kernel_private_headers)
set_property(TARGET PDQcomSCMI.kext PROPERTY CXX_STANDARD 14)
install(TARGETS PDQcomSCMI.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
