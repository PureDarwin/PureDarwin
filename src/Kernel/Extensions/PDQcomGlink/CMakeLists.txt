# CMakeLists.txt - smp2p and glink over smem for the adsp of the x1e80100
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# dependent kexts include PDQcomGlink.h through this
add_library(PDQcomGlinkHeaders INTERFACE)
target_include_directories(PDQcomGlinkHeaders INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)

# a dependent kext's own build configures only the headers above
if(PUREDARWIN_KEXT_HEADERS_ONLY)
    return()
endif()

add_kext_bundle(PDQcomGlink.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.kext.PDQcomGlink BUNDLE_VERSION 1.0.0)
set_property(TARGET PDQcomGlink.kext PROPERTY OUTPUT_NAME PDQcomGlink)
target_sources(PDQcomGlink.kext PRIVATE PDQcomGlink.cpp)
target_link_libraries(PDQcomGlink.kext PRIVATE PDQcomGlinkHeaders PDQcomSMEMHeaders xnu_kernel_private_headers)
set_property(TARGET PDQcomGlink.kext PROPERTY CXX_STANDARD 14)
install(TARGETS PDQcomGlink.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
