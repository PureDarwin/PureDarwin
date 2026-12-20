add_kext_bundle(PDAppleSPITopcase.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDAppleSPITopcase BUNDLE_VERSION 1.0.0)
set_property(TARGET PDAppleSPITopcase.kext PROPERTY OUTPUT_NAME PDAppleSPITopcase)
set_property(TARGET PDAppleSPITopcase.kext PROPERTY CXX_STANDARD 14)

target_sources(PDAppleSPITopcase.kext PRIVATE PDAppleSPITopcase.cpp PDAppleSPITopcaseHID.cpp PDTopcaseTrackpad.cpp)
target_include_directories(PDAppleSPITopcase.kext PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../IOHIDFamily/IOHIDSystem
    ${CMAKE_CURRENT_SOURCE_DIR}/../IOHIDFamily/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../IOHIDFamily/IOHIDFamily
    ${CMAKE_CURRENT_SOURCE_DIR}/../IOHIDFamily
)
target_link_libraries(PDAppleSPITopcase.kext PRIVATE PDSPIFamilyHeaders xnu_kernel_private_headers)
target_compile_options(PDAppleSPITopcase.kext PRIVATE
    "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/../IOHIDFamily/include/pd_hid_compat.h")

install(TARGETS PDAppleSPITopcase.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
