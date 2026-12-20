# SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# Copyright (c) 2026 The PureDarwin Project
# pdbluetoothd - the Bluetooth LE host for HID devices, on Apache NimBLE (Apache-2.0)
# with Mbed TLS (used under Apache-2.0) for the pairing crypto; btutil talks to it.
# PD_NIMBLE_DIR and PD_MBEDTLS_DIR are their source trees, fetched by the flake.
if(NOT PD_NIMBLE_DIR OR NOT PD_MBEDTLS_DIR)
    message(STATUS "pdbluetoothd: no PD_NIMBLE_DIR/PD_MBEDTLS_DIR, not built")
    return()
endif()

set(_pdbt_link
    -nostdlib
    -Wl,-L,$<TARGET_FILE_DIR:libSystem_B_stub>
    -Wl,-dylinker_install_name,/usr/lib/dyld
    -Wl,-platform_version,macos,26.5,26.5
    -lSystem)

function(pdbt_executable name)
    add_darwin_executable(${name} MACOSX_VERSION_MIN 26.5)
    get_target_property(_opts ${name} COMPILE_OPTIONS)
    if(_opts)
        list(REMOVE_ITEM _opts -nostdinc)
        set_target_properties(${name} PROPERTIES COMPILE_OPTIONS "${_opts}")
    endif()
    target_compile_options(${name} PRIVATE -isysroot ${PUREDARWIN_MACOSX_SDK})
    target_link_options(${name} PRIVATE ${_pdbt_link})
    add_dependencies(${name} libSystem_B_stub dyld)
endfunction()

set(_kexts ${CMAKE_CURRENT_SOURCE_DIR}/../../../Kernel/Extensions)
set(N ${PD_NIMBLE_DIR})
set(M ${PD_MBEDTLS_DIR})

# only what the pairing (ble_sm_alg.c) needs: AES, CMAC and P-256 ECDH
# (pdbt_mbedtls_config.h turns on just those)
set(_mbedtls aes bignum bignum_core cipher cipher_wrap cmac constant_time ecdh ecp ecp_curves platform
    platform_util)
list(TRANSFORM _mbedtls PREPEND ${M}/library/)
list(TRANSFORM _mbedtls APPEND .c)

set(_nimble_dirs porting/nimble/src nimble/host/src nimble/host/util/src nimble/host/services/gap/src
    nimble/host/services/gatt/src nimble/host/store/config/src nimble/transport/src)
set(_nimble)
foreach(d ${_nimble_dirs})
    file(GLOB _f ${N}/${d}/*.c)
    list(APPEND _nimble ${_f})
endforeach()
list(FILTER _nimble EXCLUDE REGEX "/(hal_timer|os_cputime|os_cputime_pwr2)\\.c$")

pdbt_executable(pdbluetoothd)
target_sources(pdbluetoothd PRIVATE
    main.c hci_dev.c vendor.c store.c gap.c bondgate.c hogp.c bthid.c ctl.c npl/npl_darwin.c
    ${_nimble} ${_mbedtls})
# our NPL and syscfg come first: syscfg.h includes NimBLE's own after its overrides
target_include_directories(pdbluetoothd PRIVATE
    npl/include .
    ${_kexts}/Wireless/PDUSBBluetooth
    ${N}/nimble/include ${N}/nimble/host/include ${N}/nimble/host/services/gap/include
    ${N}/nimble/host/services/gatt/include ${N}/nimble/host/store/config/include
    ${N}/nimble/host/util/include ${N}/nimble/transport/include ${N}/porting/nimble/include
    ${M}/include ${M}/library)
target_compile_definitions(pdbluetoothd PRIVATE "MBEDTLS_CONFIG_FILE=<pdbt_mbedtls_config.h>")
set_source_files_properties(${_nimble} ${_mbedtls} PROPERTIES COMPILE_OPTIONS "-w")
# the controller's user client and the HID devices: IOKit and CoreFoundation of the SDK
target_link_options(pdbluetoothd PRIVATE -F${PUREDARWIN_MACOSX_SDK}/System/Library/Frameworks
    -Wl,-framework,IOKit -Wl,-framework,CoreFoundation)

pdbt_executable(btutil)
target_sources(btutil PRIVATE btutil.c)

install(TARGETS pdbluetoothd DESTINATION usr/sbin COMPONENT BaseSystem)
install(TARGETS btutil DESTINATION usr/bin COMPONENT BaseSystem)
install(FILES org.puredarwin.pdbluetoothd.plist DESTINATION System/Library/LaunchDaemons COMPONENT BaseSystem)
