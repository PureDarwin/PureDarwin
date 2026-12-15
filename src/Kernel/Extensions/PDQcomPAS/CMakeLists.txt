# CMakeLists.txt - adsp boot for the x1e80100
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# the headers of PDQcomSCM and PDQcomSMEM come in through their own header targets
add_kext_bundle(PDQcomPAS.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.kext.PDQcomPAS BUNDLE_VERSION 1.0.0)
set_property(TARGET PDQcomPAS.kext PROPERTY OUTPUT_NAME PDQcomPAS)
target_sources(PDQcomPAS.kext PRIVATE PDQcomPAS.cpp)
target_link_libraries(PDQcomPAS.kext PRIVATE PDQcomSCMHeaders PDQcomSMEMHeaders xnu_kernel_private_headers)
set_property(TARGET PDQcomPAS.kext PROPERTY CXX_STANDARD 14)
install(TARGETS PDQcomPAS.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
