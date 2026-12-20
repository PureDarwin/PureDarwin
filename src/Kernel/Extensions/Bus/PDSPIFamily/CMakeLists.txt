add_library(PDSPIFamilyHeaders INTERFACE)
target_include_directories(PDSPIFamilyHeaders INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)

if(PUREDARWIN_KEXT_HEADERS_ONLY)
    return()
endif()

add_kext_bundle(PDSPIFamily.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.iokit.PDSPIFamily BUNDLE_VERSION 1.0.0)
set_property(TARGET PDSPIFamily.kext PROPERTY OUTPUT_NAME PDSPIFamily)
set_property(TARGET PDSPIFamily.kext PROPERTY CXX_STANDARD 14)

target_sources(PDSPIFamily.kext PRIVATE PDSPIController.cpp)
target_link_libraries(PDSPIFamily.kext PRIVATE PDSPIFamilyHeaders xnu_kernel_private_headers)


install(TARGETS PDSPIFamily.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
