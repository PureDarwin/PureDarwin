# PDBroadcomFullMAC: Broadcom BCM43602 (14e4:43ba) PCIe 802.11ac on IO80211Family, written after
# OpenBSD's bwfm(4). Firmware is not built in, it loads from
# /Library/Firmware/brcm.
add_kext_bundle(PDBroadcomFullMAC.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.driver.PDBroadcomFullMAC BUNDLE_VERSION 1.0.0)
set_property(TARGET PDBroadcomFullMAC.kext PROPERTY OUTPUT_NAME PDBroadcomFullMAC)
set_property(TARGET PDBroadcomFullMAC.kext PROPERTY CXX_STANDARD 14)

target_sources(PDBroadcomFullMAC.kext PRIVATE
    PDBroadcomFullMAC.cpp
    BroadcomChip.cpp
    BroadcomRings.cpp
    BroadcomWiFi.c)
set_source_files_properties(BroadcomWiFi.c PROPERTIES COMPILE_OPTIONS
    "-include;${CMAKE_CURRENT_SOURCE_DIR}/../IO80211Family/compat/pd80211_compat.h;-Wno-sign-compare;-Wno-unused-parameter;-Wno-unused-function;-Wno-missing-field-initializers;-Wno-shadow;-Wno-cast-qual;-Wno-strict-prototypes")

target_include_directories(PDBroadcomFullMAC.kext PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../IO80211Family
    ${CMAKE_CURRENT_SOURCE_DIR}/../IO80211Family/compat
    ${CMAKE_CURRENT_BINARY_DIR}/../IO80211Family/shim-include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../Platform/IOPCIFamily/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../xnu/EXTERNAL_HEADERS)
target_link_libraries(PDBroadcomFullMAC.kext PRIVATE xnu_kernel_private_headers)
target_compile_definitions(PDBroadcomFullMAC.kext PRIVATE __PRIVATE_SPI__)
target_compile_options(PDBroadcomFullMAC.kext PRIVATE
    -Wno-sign-conversion -Wno-implicit-int-conversion -Wno-shorten-64-to-32)
add_dependencies(PDBroadcomFullMAC.kext IO80211Family.kext)

install(TARGETS PDBroadcomFullMAC.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
