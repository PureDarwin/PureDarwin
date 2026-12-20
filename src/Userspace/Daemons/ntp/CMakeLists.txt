# SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# Copyright (c) 2026 The PureDarwin Project
# ntp - ntp.org's ntp 4.2.8p18 (COPYRIGHT, the NTP licence): ntpd, ntpq and sntp, packaged the way
# macOS packaged them (org.ntp.ntpd, a wrapper that steps the clock with sntp, then ntpd -g).
# The source lists are the files upstream's own build compiles on macOS with --disable-all-clocks
# --without-crypto, and config.h, sntp/config.h and libevent's config headers come from running
# upstream's configure on macOS 15. libopts is used under its BSD licence (sntp/libopts/COPYING.mbsd),
# ntpd/ntp_parser.[ch] are Bison output under the Bison exception.

set(_ntp_link
    -nostdlib
    -Wl,-L,$<TARGET_FILE_DIR:libSystem_B_stub>
    -Wl,-dylinker_install_name,/usr/lib/dyld
    -Wl,-platform_version,macos,26.5,26.5
    -lSystem)

set(N ${CMAKE_CURRENT_SOURCE_DIR})
set(_ntp_inc ${N} ${N}/include ${N}/libntp/lib/isc/include ${N}/libntp/lib/isc/nothreads/include
    ${N}/libntp/lib/isc/unix/include ${N}/sntp/libevent/include ${N}/sntp/libopts)

# what every ntp target shares: the sdk sysroot, upstream's defines, the arm64 abi names
function(ntp_target name)
    get_target_property(_opts ${name} COMPILE_OPTIONS)
    if(_opts)
        list(REMOVE_ITEM _opts -nostdinc)
        set_target_properties(${name} PROPERTIES COMPILE_OPTIONS "${_opts}")
    endif()
    target_compile_definitions(${name} PRIVATE HAVE_CONFIG_H _P1003_1B_VISIBLE __DARWIN_ONLY_UNIX_CONFORMANCE=1)
    if(PUREDARWIN_ARCH STREQUAL "arm64" OR PUREDARWIN_ARCH STREQUAL "riscv64")
        target_compile_definitions(${name} PRIVATE __DARWIN_ONLY_VERS_1050=1 __DARWIN_ONLY_64_BIT_INO_T=1)
    endif()
    target_compile_options(${name} PRIVATE -isysroot ${PUREDARWIN_MACOSX_SDK} -w -fno-stack-protector)
endfunction()

function(ntp_executable name)
    add_darwin_executable(${name} MACOSX_VERSION_MIN 26.5)
    ntp_target(${name})
    target_link_options(${name} PRIVATE ${_ntp_link})
    add_dependencies(${name} libSystem_B_stub dyld)
endfunction()

# libntp with the isc pieces, compiled against the top-level config.h as upstream does
add_darwin_static_library(ntp_libntp MACOSX_VERSION_MIN 26.5)
ntp_target(ntp_libntp)
target_include_directories(ntp_libntp PRIVATE ${N}/libntp ${_ntp_inc})
target_sources(ntp_libntp PRIVATE
    libntp/a_md5encrypt.c
    libntp/adjtime.c
    libntp/atoint.c
    libntp/atolfp.c
    libntp/atouint.c
    libntp/audio.c
    libntp/authkeys.c
    libntp/authreadkeys.c
    libntp/authusekey.c
    libntp/bsd_strerror.c
    libntp/buftvtots.c
    libntp/caljulian.c
    libntp/caltontp.c
    libntp/calyearstart.c
    libntp/clocktime.c
    libntp/clocktypes.c
    libntp/decodenetnum.c
    libntp/dofptoa.c
    libntp/dolfptoa.c
    libntp/emalloc.c
    libntp/findconfig.c
    libntp/getopt.c
    libntp/hextoint.c
    libntp/hextolfp.c
    libntp/humandate.c
    libntp/icom.c
    libntp/iosignal.c
    libntp/is_ip_address.c
    libntp/lib/isc/assertions.c
    libntp/lib/isc/backtrace-emptytbl.c
    libntp/lib/isc/backtrace.c
    libntp/lib/isc/buffer.c
    libntp/lib/isc/error.c
    libntp/lib/isc/event.c
    libntp/lib/isc/inet_ntop.c
    libntp/lib/isc/inet_pton.c
    libntp/lib/isc/lib.c
    libntp/lib/isc/log.c
    libntp/lib/isc/md5.c
    libntp/lib/isc/netaddr.c
    libntp/lib/isc/netscope.c
    libntp/lib/isc/ondestroy.c
    libntp/lib/isc/random.c
    libntp/lib/isc/result.c
    libntp/lib/isc/sha1.c
    libntp/lib/isc/sockaddr.c
    libntp/lib/isc/task.c
    libntp/lib/isc/tsmemcmp.c
    libntp/lib/isc/nls/msgcat.c
    libntp/lib/isc/nothreads/condition.c
    libntp/lib/isc/nothreads/thread.c
    libntp/lib/isc/unix/dir.c
    libntp/lib/isc/unix/errno2result.c
    libntp/lib/isc/unix/file.c
    libntp/lib/isc/unix/interfaceiter.c
    libntp/lib/isc/unix/net.c
    libntp/lib/isc/unix/stdio.c
    libntp/lib/isc/unix/stdtime.c
    libntp/lib/isc/unix/strerror.c
    libntp/lib/isc/unix/time.c
    libntp/lib_strbuf.c
    libntp/libssl_compat.c
    libntp/machines.c
    libntp/mktime.c
    libntp/modetoa.c
    libntp/mstolfp.c
    libntp/msyslog.c
    libntp/netof.c
    libntp/ntp_calendar.c
    libntp/ntp_calgps.c
    libntp/ntp_crypto_rnd.c
    libntp/ntp_intres.c
    libntp/ntp_libopts.c
    libntp/ntp_lineedit.c
    libntp/ntp_random.c
    libntp/ntp_realpath.c
    libntp/ntp_rfc2553.c
    libntp/ntp_worker.c
    libntp/numtoa.c
    libntp/octtoint.c
    libntp/prettydate.c
    libntp/recvbuff.c
    libntp/refidsmear.c
    libntp/refnumtoa.c
    libntp/snprintf.c
    libntp/socket.c
    libntp/socktoa.c
    libntp/socktohost.c
    libntp/ssl_init.c
    libntp/statestr.c
    libntp/strdup.c
    libntp/strl_obsd.c
    libntp/syssignal.c
    libntp/systime.c
    libntp/timespecops.c
    libntp/timetoa.c
    libntp/timevalops.c
    libntp/timexsup.c
    libntp/uglydate.c
    libntp/vint64ops.c
    libntp/work_fork.c
    libntp/work_thread.c
    libntp/xsbprintf.c
    libntp/ymd2yd.c
)

# libopts (AutoOpts) as one amalgamated file
add_darwin_static_library(ntp_libopts MACOSX_VERSION_MIN 26.5)
ntp_target(ntp_libopts)
target_include_directories(ntp_libopts PRIVATE ${N}/sntp/libopts ${_ntp_inc})
target_sources(ntp_libopts PRIVATE sntp/libopts/libopts.c)

# libevent core and pthreads, against its own config.h, for sntp
add_darwin_static_library(ntp_libevent MACOSX_VERSION_MIN 26.5)
ntp_target(ntp_libevent)
target_compile_definitions(ntp_libevent PRIVATE _THREAD_SAFE)
target_include_directories(ntp_libevent PRIVATE ${N}/sntp/libevent ${N}/sntp/libevent/compat ${N}/sntp/libevent/include)
target_sources(ntp_libevent PRIVATE
    sntp/libevent/buffer.c
    sntp/libevent/bufferevent.c
    sntp/libevent/bufferevent_filter.c
    sntp/libevent/bufferevent_pair.c
    sntp/libevent/bufferevent_ratelim.c
    sntp/libevent/bufferevent_sock.c
    sntp/libevent/event.c
    sntp/libevent/evmap.c
    sntp/libevent/evthread.c
    sntp/libevent/evthread_pthread.c
    sntp/libevent/evutil.c
    sntp/libevent/evutil_rand.c
    sntp/libevent/evutil_time.c
    sntp/libevent/kqueue.c
    sntp/libevent/listener.c
    sntp/libevent/log.c
    sntp/libevent/poll.c
    sntp/libevent/select.c
    sntp/libevent/signal.c
)

ntp_executable(ntpd)
target_include_directories(ntpd PRIVATE ${N}/ntpd ${N}/libjsmn ${_ntp_inc})
target_sources(ntpd PRIVATE
    ntpd/cmd_args.c
    ntpd/ntp_clockdev.c
    ntpd/ntp_config.c
    ntpd/ntp_control.c
    ntpd/ntp_crypto.c
    ntpd/ntp_filegen.c
    ntpd/ntp_io.c
    ntpd/ntp_leapsec.c
    ntpd/ntp_loopfilter.c
    ntpd/ntp_monitor.c
    ntpd/ntp_parser.c
    ntpd/ntp_peer.c
    ntpd/ntp_ppsdev.c
    ntpd/ntp_proto.c
    ntpd/ntp_refclock.c
    ntpd/ntp_request.c
    ntpd/ntp_restrict.c
    ntpd/ntp_scanner.c
    ntpd/ntp_signd.c
    ntpd/ntp_timer.c
    ntpd/ntp_util.c
    ntpd/ntpd-opts.c
    ntpd/ntpd-version.c
    ntpd/ntpd.c
    ntpd/rc_cmdlength.c
    ntpd/refclock_acts.c
    ntpd/refclock_arbiter.c
    ntpd/refclock_arc.c
    ntpd/refclock_as2201.c
    ntpd/refclock_atom.c
    ntpd/refclock_bancomm.c
    ntpd/refclock_chronolog.c
    ntpd/refclock_chu.c
    ntpd/refclock_conf.c
    ntpd/refclock_datum.c
    ntpd/refclock_dumbclock.c
    ntpd/refclock_fg.c
    ntpd/refclock_gpsdjson.c
    ntpd/refclock_gpsvme.c
    ntpd/refclock_heath.c
    ntpd/refclock_hopfpci.c
    ntpd/refclock_hopfser.c
    ntpd/refclock_hpgps.c
    ntpd/refclock_irig.c
    ntpd/refclock_jjy.c
    ntpd/refclock_jupiter.c
    ntpd/refclock_leitch.c
    ntpd/refclock_local.c
    ntpd/refclock_mx4200.c
    ntpd/refclock_neoclock4x.c
    ntpd/refclock_nmea.c
    ntpd/refclock_oncore.c
    ntpd/refclock_palisade.c
    ntpd/refclock_parse.c
    ntpd/refclock_pcf.c
    ntpd/refclock_pst.c
    ntpd/refclock_ripencc.c
    ntpd/refclock_shm.c
    ntpd/refclock_tpro.c
    ntpd/refclock_true.c
    ntpd/refclock_tsyncpci.c
    ntpd/refclock_tt560.c
    ntpd/refclock_ulink.c
    ntpd/refclock_wwv.c
    ntpd/refclock_wwvb.c
    ntpd/refclock_zyfer.c
)
target_link_libraries(ntpd PRIVATE ntp_libntp ntp_libopts)

ntp_executable(ntpq)
target_include_directories(ntpq PRIVATE ${N}/ntpq ${_ntp_inc})
target_sources(ntpq PRIVATE
    ntpq/ntpq-opts.c
    ntpq/ntpq-subs.c
    ntpq/ntpq.c
    ntpq/version.c
)
target_link_libraries(ntpq PRIVATE ntp_libntp ntp_libopts)

# sntp keeps its own config.h, which has to come first on its include path
ntp_executable(sntp)
target_include_directories(sntp PRIVATE ${N}/sntp ${N}/sntp/libevent/include ${N}/sntp/libopts ${N}/include
    ${N}/libntp/lib/isc/include ${N}/libntp/lib/isc/nothreads/include ${N}/libntp/lib/isc/unix/include)
target_sources(sntp PRIVATE sntp/sntp.c sntp/crypto.c sntp/kod_management.c sntp/log.c sntp/main.c
    sntp/networking.c sntp/sntp-opts.c sntp/utilities.c sntp/version.c)
target_link_libraries(sntp PRIVATE ntp_libntp ntp_libopts ntp_libevent)

install(TARGETS ntpd DESTINATION usr/sbin COMPONENT BaseSystem)
install(TARGETS ntpq DESTINATION usr/bin COMPONENT BaseSystem)
install(TARGETS sntp DESTINATION usr/bin COMPONENT BaseSystem)

# the macOS packaging: the launchd job, its wrapper and the configuration
# not executable in the tree, or build.nix patches its #!/bin/sh into a store path, install(PROGRAMS) sets the mode
install(PROGRAMS pd/ntpd-wrapper DESTINATION usr/libexec COMPONENT BaseSystem)
install(FILES pd/org.ntp.ntpd.plist DESTINATION System/Library/LaunchDaemons COMPONENT BaseSystem)
install(FILES pd/ntp.conf pd/ntp-restrict.conf DESTINATION etc COMPONENT BaseSystem)
