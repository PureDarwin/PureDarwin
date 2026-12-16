# CMakeLists.txt - spmi pmic arbiter and pmic adc of the x1e80100
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
add_kext_bundle(PDQcomSPMI.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.kext.PDQcomSPMI BUNDLE_VERSION 1.0.0)
set_property(TARGET PDQcomSPMI.kext PROPERTY OUTPUT_NAME PDQcomSPMI)
target_sources(PDQcomSPMI.kext PRIVATE PDQcomSPMI.cpp PDQcomSPMIArbiter.cpp)
target_link_libraries(PDQcomSPMI.kext PRIVATE xnu_kernel_private_headers)
set_property(TARGET PDQcomSPMI.kext PROPERTY CXX_STANDARD 14)
install(TARGETS PDQcomSPMI.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
