# libignition: the steps PID 1 runs on the boot volume before launchd starts
# any job. PD has no sealed system volume or cryptexes, so this is devfs, the
# /var skeleton and the published OS version.
add_darwin_static_library(XPC_libignition_static)
target_sources(XPC_libignition_static PRIVATE
    ignition.c
)

target_compile_definitions(XPC_libignition_static PRIVATE __DARWIN_ONLY_UNIX_CONFORMANCE=1)

target_include_directories(XPC_libignition_static PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libSystem/libc/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libSystem/libc/darwin
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libSystem/pthread/include/pthread
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libSystem/libsystem_kernel/private_include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libSystem/libsystem_kernel/include
    ${CMAKE_BINARY_DIR}/src/Libraries/libSystem/libc/include/${PUREDARWIN_ARCH}
)

target_link_libraries(XPC_libignition_static PRIVATE
    AvailabilityHeaders
    clang_bootstrap_headers
    libc_public_headers
    libc_features
    pthread_common_headers
    xnu_headers
    xnu_private_headers
)
add_dependencies(XPC_libignition_static libc_features)
