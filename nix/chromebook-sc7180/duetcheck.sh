#!/bin/sh
# duetcheck.sh - the SC7180 Chromebook's boot check. With pdduetcheck=1 among the boot-args it reports the
# system and its GPU on the console, which on this board is the DRAM log, then reboots, so the system on
# the internal disk can read the report back. Without it, it does nothing.
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
case " $(sysctl -n kern.bootargs 2>/dev/null) " in
*" pdduetcheck=1 "*) ;;
*) exit 0 ;;
esac

# a copy on the root as well, flushed after each step, for when a reset loses the DRAM log
log=/var/log/duetcheck.log
: > "$log"
say() { echo "duetcheck: [$(date +%s)] $*" | tee -a "$log"; sync; }
# each step gets a minute, so a hung GPU test still ends in the reboot that hands the log back
run() {
    say "\$ $*"
    if command -v timeout >/dev/null 2>&1; then timeout 60 "$@"; else "$@"; fi > /tmp/duetcheck.out 2>&1
    rc=$?
    tee -a "$log" < /tmp/duetcheck.out
    say "exit $rc"
}

say "start"
# launchd's other jobs first
sleep 5
run sw_vers
run uname -a
run mount
run ls -l /dev/dri
run /usr/sbin/pdgltri
for icd in /usr/share/vulkan/icd.d/freedreno_icd.*.json; do
    [ -e "$icd" ] || continue
    export VK_DRIVER_FILES="$icd"
done
run /usr/bin/vulkaninfo --summary
run /usr/bin/pdvktri
# with a desktop on the root: what runs, how the compositor started, and pictures of the screen
if [ -x /usr/libexec/argon-session ]; then
    export XDG_RUNTIME_DIR=/var/run/user/0 WAYLAND_DISPLAY=wayland-0
    run /bin/swcsnap image /var/log/duetdesk1.ppm
    sleep 45
    run ps -A -o pid,stat,time,comm
    run /bin/swcsnap image /var/log/duetdesk2.ppm
    run tail -n 40 /var/log/neuswc.log
    run tail -n 40 /var/log/argon.log
    dmesg > /var/log/duetdmesg.txt 2>&1
fi
run /usr/sbin/msmsync /dev/dri/renderD128 100
sync
say "done, rebooting"
reboot
