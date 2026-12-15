function(add_misc_cmd name)
    add_darwin_executable(${name} MACOSX_VERSION_MIN 26.5)

    get_target_property(_misc_cmd_opts ${name} COMPILE_OPTIONS)
    if(_misc_cmd_opts)
        list(REMOVE_ITEM _misc_cmd_opts -nostdinc)
        set_target_properties(${name} PROPERTIES COMPILE_OPTIONS "${_misc_cmd_opts}")
    endif()

    target_sources(${name} PRIVATE ${ARGN})
    target_compile_options(${name} PRIVATE
        -isysroot ${PUREDARWIN_MACOSX_SDK}
        -fno-builtin
        -fno-stack-protector
    )
    target_link_options(${name} PRIVATE
        -nostdlib
        -Wl,-L,$<TARGET_FILE_DIR:libSystem_B_stub>
        -Wl,-dylinker_install_name,/usr/lib/dyld
        -Wl,-platform_version,macos,26.5,26.5
        -lSystem
    )
    add_dependencies(${name} libSystem_B_stub dyld)
    install(TARGETS ${name} DESTINATION bin COMPONENT BaseSystem)
endfunction()

# from Apple's misc_cmds. units reads its table from /usr/share/misc/units.lib, histedit.h stands in for libedit
add_misc_cmd(units units/units.c)
target_include_directories(units PRIVATE units)
install(FILES units/units.lib DESTINATION usr/share/misc COMPONENT BaseSystem)
