# CMakeLists.txt - qualcomm shared memory for the x1e80100
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# dependent kexts include PDQcomSMEMService.h through this
add_library(PDQcomSMEMHeaders INTERFACE)
target_include_directories(PDQcomSMEMHeaders INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)

# a dependent kext's own build configures only the headers above
if(PUREDARWIN_KEXT_HEADERS_ONLY)
    return()
endif()

add_kext_bundle(PDQcomSMEM.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.kext.PDQcomSMEM BUNDLE_VERSION 1.0.0)
set_property(TARGET PDQcomSMEM.kext PROPERTY OUTPUT_NAME PDQcomSMEM)
target_sources(PDQcomSMEM.kext PRIVATE PDQcomSMEMService.cpp)
target_link_libraries(PDQcomSMEM.kext PRIVATE PDQcomSMEMHeaders xnu_kernel_private_headers)
set_property(TARGET PDQcomSMEM.kext PROPERTY CXX_STANDARD 14)
install(TARGETS PDQcomSMEM.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
