add_kext_bundle(PDPrecisionTouchpad.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.kext.PDPrecisionTouchpad BUNDLE_VERSION 1.0.0)
set_property(TARGET PDPrecisionTouchpad.kext PROPERTY OUTPUT_NAME PDPrecisionTouchpad)
set_property(TARGET PDPrecisionTouchpad.kext PROPERTY CXX_STANDARD 14)

target_sources(PDPrecisionTouchpad.kext PRIVATE PDPrecisionTouchpad.cpp)
target_include_directories(PDPrecisionTouchpad.kext PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../IOHIDFamily
    ${CMAKE_CURRENT_SOURCE_DIR}/../IOHIDFamily/IOHIDFamily
    ${CMAKE_CURRENT_SOURCE_DIR}/../IOHIDFamily/IOHIDSystem
    ${CMAKE_CURRENT_SOURCE_DIR}/../IOHIDFamily/include
)
target_link_libraries(PDPrecisionTouchpad.kext PRIVATE xnu_kernel_private_headers)
target_compile_options(PDPrecisionTouchpad.kext PRIVATE
    "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/../IOHIDFamily/include/pd_hid_compat.h"
    -Wno-sign-conversion -Wno-implicit-int-conversion -Wno-shorten-64-to-32)
install(TARGETS PDPrecisionTouchpad.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
