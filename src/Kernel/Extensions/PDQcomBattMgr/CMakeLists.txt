# CMakeLists.txt - battery and power source over glink for the x1e80100
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
add_kext_bundle(PDQcomBattMgr.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.kext.PDQcomBattMgr BUNDLE_VERSION 1.0.0)
set_property(TARGET PDQcomBattMgr.kext PROPERTY OUTPUT_NAME PDQcomBattMgr)
target_sources(PDQcomBattMgr.kext PRIVATE PDQcomBattMgr.cpp)
target_link_libraries(PDQcomBattMgr.kext PRIVATE PDQcomGlinkHeaders xnu_kernel_private_headers)
set_property(TARGET PDQcomBattMgr.kext PROPERTY CXX_STANDARD 14)
install(TARGETS PDQcomBattMgr.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
