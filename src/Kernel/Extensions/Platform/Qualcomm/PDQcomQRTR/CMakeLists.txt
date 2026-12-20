# CMakeLists.txt - qrtr, qmi and protection domain support for the adsp of the x1e80100
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# dependent kexts include PDQcomQRTR.h and PDQcomQMI.h through this
add_library(PDQcomQRTRHeaders INTERFACE)
target_include_directories(PDQcomQRTRHeaders INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)

# a dependent kext's own build configures only the headers above
if(PUREDARWIN_KEXT_HEADERS_ONLY)
    return()
endif()

add_kext_bundle(PDQcomQRTR.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.kext.PDQcomQRTR BUNDLE_VERSION 1.0.0)
set_property(TARGET PDQcomQRTR.kext PROPERTY OUTPUT_NAME PDQcomQRTR)
target_sources(PDQcomQRTR.kext PRIVATE PDQcomQRTR.cpp PDQcomQMI.cpp PDQcomPDR.cpp)
target_link_libraries(PDQcomQRTR.kext PRIVATE PDQcomQRTRHeaders PDQcomGlinkHeaders xnu_kernel_private_headers)
set_property(TARGET PDQcomQRTR.kext PROPERTY CXX_STANDARD 14)
install(TARGETS PDQcomQRTR.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
