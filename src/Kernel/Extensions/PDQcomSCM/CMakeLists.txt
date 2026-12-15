# CMakeLists.txt - qualcomm secure monitor calls
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# dependent kexts include PDQcomSCM.h through this
add_library(PDQcomSCMHeaders INTERFACE)
target_include_directories(PDQcomSCMHeaders INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)

# a dependent kext's own build configures only the headers above
if(PUREDARWIN_KEXT_HEADERS_ONLY)
    return()
endif()

add_kext_bundle(PDQcomSCM.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.kext.PDQcomSCM BUNDLE_VERSION 1.0.0)
set_property(TARGET PDQcomSCM.kext PROPERTY OUTPUT_NAME PDQcomSCM)
target_sources(PDQcomSCM.kext PRIVATE PDQcomSCM.cpp)
target_link_libraries(PDQcomSCM.kext PRIVATE PDQcomSCMHeaders xnu_kernel_private_headers)
set_property(TARGET PDQcomSCM.kext PROPERTY CXX_STANDARD 14)
install(TARGETS PDQcomSCM.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
