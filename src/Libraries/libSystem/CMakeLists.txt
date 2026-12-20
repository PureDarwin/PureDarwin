# against a prebuilt libSystem only the header targets are configured, from the dirs that define them
if(PUREDARWIN_LIBSYSTEM_HEADERS_ONLY)
    foreach(_puredarwin_libsystem_dir libsystem_kernel libc libplatform libmalloc pthread)
        add_subdirectory("${_puredarwin_libsystem_dir}")
    endforeach()
    return()
endif()
# user-space corecrypto comes from the external corecrypto tree, as Security.framework's private copy does
if(PD_CORECRYPTO_DIR)
    include(${PD_CORECRYPTO_DIR}/pd/libsystem.cmake)
endif()
foreach(_puredarwin_libsystem_dir
    libsystem_kernel
    libc
    libplatform
    libmalloc
    pthread
    libdispatch
    libdyld
    stub
)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_puredarwin_libsystem_dir}/CMakeLists.txt")
        add_subdirectory("${_puredarwin_libsystem_dir}")
    endif()
endforeach()
