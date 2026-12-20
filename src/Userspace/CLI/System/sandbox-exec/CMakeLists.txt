# sandbox-exec(1): compiles the profile strictly with libsandbox's SBPL compiler, built in
# so libSystem's sandbox_init() stays as it is, and runs the command under Sandbox.kext
add_darwin_executable(sandbox-exec MACOSX_VERSION_MIN 26.5)

get_target_property(_sandbox_exec_opts sandbox-exec COMPILE_OPTIONS)
if(_sandbox_exec_opts)
    list(REMOVE_ITEM _sandbox_exec_opts -nostdinc)
    set_target_properties(sandbox-exec PROPERTIES COMPILE_OPTIONS "${_sandbox_exec_opts}")
endif()

set(_libsandbox_dir ${CMAKE_CURRENT_SOURCE_DIR}/../../../../Libraries/libsandbox)
target_sources(sandbox-exec PRIVATE
    sandbox-exec.c
    ${_libsandbox_dir}/sbpl.c
)
target_include_directories(sandbox-exec PRIVATE ${_libsandbox_dir})
target_compile_options(sandbox-exec PRIVATE
    -isysroot ${PUREDARWIN_MACOSX_SDK}
    -fno-builtin
    -fno-stack-protector
)
target_link_options(sandbox-exec PRIVATE
    -nostdlib
    -Wl,-L,$<TARGET_FILE_DIR:libSystem_B_stub>
    -Wl,-dylinker_install_name,/usr/lib/dyld
    -Wl,-platform_version,macos,26.5,26.5
    -lSystem
)
add_dependencies(sandbox-exec libSystem_B_stub dyld)
install(TARGETS sandbox-exec DESTINATION usr/bin COMPONENT BaseSystem)
