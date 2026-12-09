# PDUSBVideo: USB Video Class cameras, from the USB-IF Video Device Class 1.5 specification and its payload specifications
add_kext_bundle(PDUSBVideo.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDUSBVideo BUNDLE_VERSION 1.0.0)
set_property(TARGET PDUSBVideo.kext PROPERTY OUTPUT_NAME PDUSBVideo)

target_sources(PDUSBVideo.kext PRIVATE
    PDUSBVideo.cpp
    UVCCore.c
)

target_include_directories(PDUSBVideo.kext PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(PDUSBVideo.kext PRIVATE IOUSBFamilyHeaders xnu_kernel_private_headers)
target_compile_definitions(PDUSBVideo.kext PRIVATE __PRIVATE_SPI__)
target_compile_options(PDUSBVideo.kext PRIVATE
    -Wno-sign-conversion -Wno-implicit-int-conversion -Wno-shorten-64-to-32
    -Wno-unused-variable -Wno-unused-function -Wno-cast-qual -Wno-deprecated-declarations)
set_property(TARGET PDUSBVideo.kext PROPERTY CXX_STANDARD 14)
install(TARGETS PDUSBVideo.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
