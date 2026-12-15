function(add_adv_cmd name)
    add_darwin_executable(${name} MACOSX_VERSION_MIN 26.5)

    get_target_property(_adv_cmd_opts ${name} COMPILE_OPTIONS)
    if(_adv_cmd_opts)
        list(REMOVE_ITEM _adv_cmd_opts -nostdinc)
        set_target_properties(${name} PROPERTIES COMPILE_OPTIONS "${_adv_cmd_opts}")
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

# from Apple's adv_cmds. PureDarwin keeps no wtmpx log yet, so finger reports no past logins
add_adv_cmd(finger finger/finger.c finger/lprint.c finger/net.c finger/sprint.c finger/util.c finger/pd_wtmp.c)
target_include_directories(finger PRIVATE finger)
