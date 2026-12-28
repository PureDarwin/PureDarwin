add_kext_bundle(PDACPIPlatform KERNEL_PRIVATE INFO_PLIST Info.plist
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDACPIPlatform BUNDLE_VERSION 1.0.0)

file(GLOB PDACPI_UACPI_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/uacpi/source/*.c)

target_sources(PDACPIPlatform PRIVATE
    PDACPIPlatformExpert.cpp
    PDEFINVRAM.cpp
    PDEFIVariables.cpp
    PDACPIGlue.cpp
    PDACPIKernel.cpp
    PDACPIPower.cpp
    PDACPII2C.cpp
    PDACPISPI.cpp
    PDACPIEC.cpp
    PDACPIBattery.cpp
    PDACPIGPIO.cpp
    PDACPIVideo.cpp
    PDACPITables.cpp
    AppleI386CPU.cpp
    ${PDACPI_UACPI_SOURCES}
)

target_include_directories(PDACPIPlatform PRIVATE uacpi/include)

# uACPI is freestanding C: no libc, and the kernel has no <stdint.h> of the
# hosted kind. Full mode: the aml interpreter, sci, events and sleep states.
set_source_files_properties(${PDACPI_UACPI_SOURCES} PROPERTIES
    COMPILE_OPTIONS "-std=c11;-ffreestanding")

# PDACPISPI.cpp publishes SPI devices with the property names PDSPIFamily defines
target_link_libraries(PDACPIPlatform PRIVATE IOACPIFamilyHeaders PDSPIFamilyHeaders)
target_compile_options(PDACPIPlatform PRIVATE -Wno-implicit-int-conversion -Wno-sign-conversion)
install(TARGETS PDACPIPlatform DESTINATION System/Library/Extensions COMPONENT BaseSystem)
