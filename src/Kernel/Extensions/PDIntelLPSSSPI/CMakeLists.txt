add_kext_bundle(PDIntelLPSSSPI.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDIntelLPSSSPI BUNDLE_VERSION 1.0.0)
set_property(TARGET PDIntelLPSSSPI.kext PROPERTY OUTPUT_NAME PDIntelLPSSSPI)
set_property(TARGET PDIntelLPSSSPI.kext PROPERTY CXX_STANDARD 14)

target_sources(PDIntelLPSSSPI.kext PRIVATE PDIntelLPSSSPI.cpp)
target_link_libraries(PDIntelLPSSSPI.kext PRIVATE IOPCIFamilyHeaders PDSPIFamilyHeaders xnu_kernel_private_headers)


install(TARGETS PDIntelLPSSSPI.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
