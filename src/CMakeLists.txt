# This warning is emitted by Clang for no good reason, given that it doesn't
# impact compilation in any way, and produces a lot of log spam.
add_compile_options(-Wno-undef-prefix)

add_definitions(-DTARGET_OS_MACOSX=1)

if(PUREDARWIN_ENABLE_KERNEL)
    add_subdirectory(Kernel)
endif()

# The prebuilt case is handled at the top level, before tools/ is added. Against a
# prebuilt libSystem, Libraries is only configured in its headers-only mode.
if(PUREDARWIN_ENABLE_LIBRARIES AND (NOT PUREDARWIN_PREBUILT_LIBSYSTEM_ROOT OR PUREDARWIN_LIBSYSTEM_HEADERS_ONLY))
    add_subdirectory(Libraries)
endif()

if(PUREDARWIN_ENABLE_USERSPACE)
    add_subdirectory(Userspace)
endif()
