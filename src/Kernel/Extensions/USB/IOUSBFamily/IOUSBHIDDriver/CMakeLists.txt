add_kext_bundle(IOUSBHIDDriver.kext KERNEL_PRIVATE INFO_PLIST Info.plist
    BUNDLE_IDENTIFIER org.puredarwin.driver.IOUSBHIDDriver BUNDLE_VERSION 1.0.0)
set_property(TARGET IOUSBHIDDriver.kext PROPERTY OUTPUT_NAME IOUSBHIDDriver)

target_sources(IOUSBHIDDriver.kext PRIVATE
    IOUSBHIDKeyboard.cpp
    IOUSBHIDMouse.cpp
    PDUSBHIDDevice.cpp
)

target_include_directories(IOUSBHIDDriver.kext PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../Input/IOHIDFamily/IOHIDSystem
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../Input/IOHIDFamily/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../Input/IOHIDFamily/IOHIDFamily
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../Input/IOHIDFamily
)
target_link_libraries(IOUSBHIDDriver.kext PRIVATE IOUSBFamilyHeaders xnu_kernel_private_headers)
target_compile_options(IOUSBHIDDriver.kext PRIVATE
    "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/../../../Input/IOHIDFamily/include/pd_hid_compat.h"
    -Wno-sign-conversion -Wno-implicit-int-conversion -Wno-shorten-64-to-32)
set_property(TARGET IOUSBHIDDriver.kext PROPERTY CXX_STANDARD 14)
install(TARGETS IOUSBHIDDriver.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
