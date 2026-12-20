# CMakeLists.txt - the Qualcomm video decoder: a chip-independent core and the sc8280xp backend, clean room from spec/
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
add_kext_bundle(PDQcomIris.kext INFO_PLIST Info.plist KERNEL_PRIVATE
    BUNDLE_IDENTIFIER org.puredarwin.PDQcomIris BUNDLE_VERSION 1.0.0)
set_property(TARGET PDQcomIris.kext PROPERTY OUTPUT_NAME PDQcomIris)

target_sources(PDQcomIris.kext PRIVATE
    PDQcomIris.cpp
    PDQcomIrisCore.cpp
    PDQcomIrisSmmu.cpp
    PDQcomIrisSc8280xp.cpp
    PDQcomIrisSc8280xpPower.cpp
    PDQcomIrisSc8280xpHfi.cpp
    PDQcomIrisSc8280xpStream.cpp
)

target_link_libraries(PDQcomIris.kext PRIVATE xnu_kernel_private_headers)
# sizes from the firmware go through arithmetic: narrowing and sign changes are reported
target_compile_options(PDQcomIris.kext PRIVATE -Wshorten-64-to-32 -Wsign-conversion)
set_property(TARGET PDQcomIris.kext PROPERTY CXX_STANDARD 14)
install(TARGETS PDQcomIris.kext DESTINATION System/Library/Extensions COMPONENT BaseSystem)
