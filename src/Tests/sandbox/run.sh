#!/bin/sh
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# Sandbox test matrix, run inside a PureDarwin VM as an admin user with passwordless sudo:
#   cc -o sbtest sbtest.c && sh run.sh
# Drives /usr/bin/sandbox-exec with Codex 0.174.0's captured workspace-write profile and the -D values
# Codex passed with it, through sbtest's probes. Makes $HOME/ws and $HOME/outside.txt. The Codex runs
# need ~/.local/bin/codex and fake.py (a stand-in model server) next to this script, and are skipped without.
X=$(cd "$(dirname "$0")" && pwd)
T=$X/sbtest
H=$HOME
P="-DWRITABLE_ROOT_0=$H/ws -DWRITABLE_ROOT_0_EXCLUDED_0=$H/ws/.git -DWRITABLE_ROOT_0_EXCLUDED_1=$H/ws/.agents -DWRITABLE_ROOT_0_EXCLUDED_2=$H/ws/.codex -DWRITABLE_ROOT_0_EXCLUDED_3=$H/ws/.aws -DWRITABLE_ROOT_1=/private/tmp -DPROTECTED_ANCESTOR_0=$H/ws"
SB="sandbox-exec -f $X/codex-0.174.0-workspace-write.sb $P --"
pass=0; fail=0

expect() {
	want=$1; shift
	out=$("$@" 2>&1)
	case "$out" in
	*"$want"*) echo "PASS [$want] ${*#$SB }"; pass=$((pass+1)) ;;
	*) echo "FAIL [$want] ${*#$SB } => $out"; fail=$((fail+1)) ;;
	esac
}

rm -rf $H/ws $H/outside.txt $H/moved $H/cl2 /private/tmp/codex-daemon-501 /tmp/t1
mkdir -p $H/ws && echo hi > $H/outside.txt && echo in > $H/ws/in.txt
mkdir -p /private/tmp/codex-daemon-501
ME=$$
EPERM="Operation not permitted"

echo "== basic"
expect "puredarwin" $SB /bin/hostname
expect "write: ok" $SB $T write $H/ws/new.txt
expect "write: $EPERM" $SB $T write $H/outside.txt
expect "write: $EPERM" $SB $T write $H/ws-sibling.txt
expect "write: ok" $SB $T write /tmp/t1
expect "read: ok" $SB $T read /etc/passwd
expect "write: ok" $SB $T write $H/ws/.gitignore
expect "mkdir: $EPERM" $SB $T mkdir $H/ws/.git
expect "write: $EPERM" $SB $T write $H/ws/.codex
expect "rmdir: $EPERM" $SB $T rmdir $H/ws
expect "write: $EPERM" $SB $T write /private/tmp/codex-daemon-501/x

echo "== inheritance"
expect "write: $EPERM" $SB /bin/sh -c "$T write $H/outside.txt"
expect "write: $EPERM" $SB /bin/sh -c "/bin/sh -c '$T write $H/outside.txt' & wait"
expect "$EPERM" $SB /bin/sh -c "echo x >> $H/outside.txt"
expect "write: ok" $SB /bin/sh -c "$T write $H/ws/child.txt"

echo "== network"
expect "tcp-connect: $EPERM" $SB $T tcp 10.0.2.2 80
expect "tcp-connect: $EPERM" $SB $T tcp 127.0.0.1 22
expect "udp-sendto: $EPERM" $SB $T udp 8.8.8.8 53
expect "udp-sendto: $EPERM" $SB $T udp 127.0.0.1 53
expect "unix-bind: $EPERM" $SB $T unix-bind /private/tmp/codex-daemon-501/s
expect "unix-connect: $EPERM" $SB $T unix /tmp/codex-daemon-501/s
expect "unix-connect: $EPERM" $SB /bin/sh -c "cd /private/tmp && $T unix codex-daemon-501/s"

echo "== network ports, nothing listens so an allowed connect is refused by the peer"
PORTP='(version 1)(allow default)(deny network*)'
REFUSED="Connection refused"
A="$PORTP(allow network-outbound (remote ip \"localhost:4999\"))"
expect "tcp-connect: $REFUSED" sandbox-exec -p "$A" $T tcp 127.0.0.1 4999
expect "tcp6-connect: $REFUSED" sandbox-exec -p "$A" $T tcp6 ::1 4999
expect "tcp-connect: $EPERM" sandbox-exec -p "$A" $T tcp 127.0.0.1 4998
expect "tcp-connect: $EPERM" sandbox-exec -p "$A" $T tcp 10.0.2.2 4999
expect "udp-sendto: ok" sandbox-exec -p "$A" $T udp 127.0.0.1 4999
expect "tcp-bind: $EPERM" sandbox-exec -p "$A" $T tcp-bind 127.0.0.1 4999
A="$PORTP(allow network-outbound (remote tcp \"localhost:4999\"))"
expect "tcp-connect: $REFUSED" sandbox-exec -p "$A" $T tcp 127.0.0.1 4999
expect "udp-sendto: $EPERM" sandbox-exec -p "$A" $T udp 127.0.0.1 4999
A="$PORTP(allow network-bind (local ip \"localhost:4999\"))"
expect "tcp-bind: ok" sandbox-exec -p "$A" $T tcp-bind 127.0.0.1 4999
expect "tcp-bind: $EPERM" sandbox-exec -p "$A" $T tcp-bind 127.0.0.1 4998
expect "tcp-bind: $EPERM" sandbox-exec -p "$A" $T tcp-bind 0.0.0.0 4999
A='(version 1)(allow default)(deny network-outbound (remote ip "*:4999"))'
expect "tcp-connect: $EPERM" sandbox-exec -p "$A" $T tcp 127.0.0.1 4999
expect "tcp-connect: $REFUSED" sandbox-exec -p "$A" $T tcp 127.0.0.1 4998
A="$PORTP(allow network* (remote ip \"localhost:4999\"))"
expect "tcp-connect: $REFUSED" sandbox-exec -p "$A" $T tcp 127.0.0.1 4999
expect "tcp-bind: $EPERM" sandbox-exec -p "$A" $T tcp-bind 127.0.0.1 4999
expect "cannot enforce a deny of the remote port" sandbox-exec -p '(version 1)(allow default)(deny network* (remote ip "*:4999"))' $T tcp 127.0.0.1 4999
expect "is not localhost or *" sandbox-exec -p "$PORTP(allow network-outbound (remote ip \"localhost:70000\"))" $T tcp 127.0.0.1 4999
expect "is not localhost or *" sandbox-exec -p "$PORTP(allow network-outbound (remote ip \"10.0.2.2:80\"))" $T tcp 10.0.2.2 80

echo "== process escapes"
expect "ptrace-attachexc: $EPERM" $SB $T ptrace $ME
expect "ptrace-attach: $EPERM" $SB $T ptrace-attach $ME
expect "ptrace-attach: ok" $SB /bin/sh -c "sleep 3 & $T ptrace-attach \$!"
expect "kill: $EPERM" $SB $T kill $ME
expect "kill: ok" $SB /bin/sh -c "sleep 3 & $T kill \$!"
echo "   unsandboxed tfp of the shell: $($T tfp $ME | tr '\n' ' ')"
echo "   sandboxed   tfp of the shell: $($SB $T tfp $ME | tr '\n' ' ')"
expect "task_name_for_pid: kr=5" $SB $T tfp $ME

echo "== filesystem tricks"
expect "write-through-symlink: $EPERM" $SB $T symlink-write $H/outside.txt $H/ws/sl
expect "link: $EPERM" $SB $T link-write $H/outside.txt $H/ws/hl
expect "clonefile: $EPERM" $SB $T clone $H/ws/in.txt $H/cl2
expect "rename: $EPERM" $SB $T rename $H/outside.txt $H/ws/moved
expect "rename: $EPERM" $SB $T rename $H/ws/in.txt $H/moved
expect "rename: $EPERM" $SB $T rename $H/ws $H/ws2
expect "devfd-write: " $SB $T devfd $H/outside.txt
expect "fcntl: $EPERM" $SB $T fcntl $H/ws/in.txt 80
expect "fcntl: $EPERM" $SB $T fcntl $H/ws/in.txt 110
expect "fcntl: ok" $SB $T fcntl $H/ws/in.txt 3

echo "== setuid root inside the sandbox: set-id exec is refused"
mkdir -p $H/ws/m
echo "   unsandboxed root pset: $(sudo -n $T pset)"
expect "$EPERM" $SB sudo -n $T pset
expect "$EPERM" $SB sudo -n $T chroot /
expect "$EPERM" $SB /bin/sh -c "sudo -n $T write /etc/sbx-root-test"
expect "uid=0" sudo -n id
expect "NO_ROOT_FILE" sh -c "test -e /etc/sbx-root-test || echo NO_ROOT_FILE"

echo "== O_TRUNC is a write"
expect "trunc: $EPERM" $SB $T trunc $H/outside.txt
expect "hi" cat $H/outside.txt
expect "trunc: ok" $SB $T trunc $H/ws/in.txt
echo in > $H/ws/in.txt
expect "trunc: $EPERM" $SB /bin/sh -c "cd $H && $T trunc outside.txt"

echo "== launchd gates (the kext query launchd's sandbox_check makes)"
expect "check job-creation: allow" $T check job-creation
expect "check job-creation: deny" $SB $T check job-creation
expect "check mach-per-user-lookup: allow" $SB $T check mach-per-user-lookup
expect "check job-creation: deny" sandbox-exec -n no-write $T check job-creation
expect "check file-read-data: allow" $SB $T check file-read-data /etc/passwd
expect "check file-write-data: deny" $SB $T check file-write-data $H/outside.txt
expect "check file-write-data: allow" $SB $T check file-write-data $H/ws/in.txt
expect "check job-creation: deny" sandbox-exec -p '(version 1)(allow default)(deny file-write* (subpath "/etc"))' $T check job-creation
expect "check job-creation: allow" sandbox-exec -p '(version 1)(allow default)(deny process-exec (literal "/nonexistent"))' $T check job-creation
# an unfiltered allow of some operations is not the default (review 2, item 8)
expect "check file-mount: deny" sandbox-exec -p '(version 1)(deny default)(allow file* process-exec network*)' $T check file-mount

echo "== requesters that are gone (review 2, item 1)"
expect "check-exited job-creation: deny" $T check-exited job-creation
expect "check-exited job-creation: deny" $SB $T check-exited job-creation
expect "check-pidversion job-creation: deny" $T check-pidversion job-creation
expect "check-exited mach-lookup: deny" $T check-exited mach-lookup

echo "== flag bits in the filter type (review 2, item 4)"
expect "check file-read-data: allow" $SB $T check-type 0x40000001 file-read-data /etc/passwd
expect "check file-write-data: allow" $SB $T check-type 0x40000001 file-write-data $H/ws/in.txt
expect "check file-write-data: deny" $SB $T check-type 0x40000001 file-write-data $H/outside.txt
expect "sandbox_check file-read-data: 0" $SB $T sandbox-check 0x40000001 file-read-data /etc/passwd
expect "sandbox_check file-write-data: 0" $SB $T sandbox-check 0x40000001 file-write-data $H/ws/in.txt
expect "sandbox_check file-write-data: 0" $SB $T sandbox-check 0x80000001 file-write-data $H/ws/in.txt
expect "sandbox_check file-write-data: 1" $SB $T sandbox-check 0x40000001 file-write-data $H/outside.txt

echo "== mach-register (review 2, item 5)"
REGP='(version 1)(deny default)(allow process-exec)(allow file-read*)(allow mach-lookup)'
expect "register: kr=0" sandbox-exec -p "$REGP(allow mach-register (global-name \"org.puredarwin.sbtest.reg1\"))" $T register org.puredarwin.sbtest.reg1
expect "register: kr=1100" sandbox-exec -p "$REGP" $T register org.puredarwin.sbtest.reg2
expect "register: kr=1100" sandbox-exec -p "$REGP(allow mach-register (global-name \"org.puredarwin.other\"))" $T register org.puredarwin.sbtest.reg3

echo "== launchd socket (review 2, item 2)"
LS=$(ls -d /private/tmp/launchd-*/sock 2>/dev/null | head -1)
NETP='(version 1)(deny default)(allow process-exec)(allow file-read*)(allow network*)'
if [ -n "$LS" ]; then
	expect "unix-connect: ok" sandbox-exec -p "$NETP" $T unix $LS
	expect "submit: Permission denied" env LAUNCHD_SOCKET=$LS sandbox-exec -p "$NETP" $T launch-submit org.puredarwin.sbtest.sub1
	expect "submit: Permission denied" env LAUNCHD_SOCKET=$LS sandbox-exec -n no-write $T launch-submit org.puredarwin.sbtest.sub2
	expect "submit: ok" env LAUNCHD_SOCKET=$LS $T launch-submit org.puredarwin.sbtest.sub3
	launchctl remove org.puredarwin.sbtest.sub3 2>/dev/null
else
	echo "SKIP launchd socket: no per-user launchd socket under /private/tmp"
fi

echo "== terminal ioctls"
expect "tiocsti: $EPERM" $SB $T tiocsti
expect "tiocsti: $EPERM" sandbox-exec -p '(version 1)(allow default)(allow file-ioctl)' $T tiocsti
expect "tty: ok" $SB $T tty
expect "tty: ok" sandbox-exec -p '(version 1)(deny default)(allow process-exec)(allow file-read*)' $T tty
echo "   unsandboxed tcsetpgrp from a background group: $($T tcsetpgrp)"
expect "tcsetpgrp: $EPERM" $SB $T tcsetpgrp
expect "tcsetpgrp: $EPERM" sandbox-exec -p '(version 1)(allow default)(allow file-ioctl)' $T tcsetpgrp
expect "tcsetpgrp-open: Device not configured" sandbox-exec -t -p '(version 1)(allow default)' $T tcsetpgrp
expect "rc=3" sh -c "sandbox-exec -t -p '(version 1)(allow default)' /bin/sh -c 'exit 3'; echo rc=\$?"
expect "detached-ok" sandbox-exec -t -n no-write /bin/sh -c 'echo detached-ok'

echo "== case-insensitive spellings of excluded paths"
expect "mkdir: $EPERM" $SB $T mkdir $H/ws/.GIT
expect "write: $EPERM" $SB $T write $H/ws/.Codex
expect "write: ok" $SB $T write $H/ws/Readme.txt

echo "== Unicode spellings of excluded paths (review 2, item 3)"
ZWNJ=$(printf '\342\200\214'); LONGS=$(printf '\305\277'); EACUTE=$(printf '\303\251')
mkdir -p $H/ws/cicheck && if [ -d $H/ws/CICHECK ]; then
	echo "   $H/ws is on a case-insensitive volume"
	expect "mkdir: $EPERM" $SB $T mkdir "$H/ws/.g${ZWNJ}it"
	expect "write: $EPERM" $SB $T write "$H/ws/.aw${LONGS}"
	expect "write: ok" $SB $T write "$H/ws/caf${EACUTE}.txt"
else
	echo "SKIP Unicode aliases: $H/ws is case-sensitive (ext4) and the image has no newfs_hfs, mount_hfs or APFS to make one"
fi
rmdir $H/ws/cicheck

echo "== other socket families"
expect "socket: ok" $T socket 32 3 1
expect "socket: ok" $SB $T socket 32 3 1
expect "socket: $EPERM" $SB $T socket 32 2 2
expect "socket: $EPERM" $SB $T socket 17 3 0
expect "socket: $EPERM" $SB $T socket 40 1 0
expect "socket: ok" $SB $T socket 1 1 0
# kernel event sockets are read-only, Chrome-style profiles allow system sockets by domain (review 2, item 7)
CHROMEP='(version 1)(deny default)(allow process-exec)(allow file-read*)(allow system-socket (require-all (socket-domain AF_SYSTEM) (socket-protocol 2)))'
expect "socket: ok" sandbox-exec -p "$CHROMEP" $T socket 32 3 1
expect "socket: $EPERM" sandbox-exec -p "$CHROMEP" $T socket 32 2 2
expect "socket: ok" sandbox-exec -p "$CHROMEP(allow system-socket (socket-domain AF_ROUTE))" $T socket 17 3 0
expect "socket: $EPERM" sandbox-exec -p '(version 1)(allow default)(deny system-socket (socket-domain AF_ROUTE))' $T socket 17 3 0
expect "necp: $EPERM" $SB $T necp

echo "== fsctl"
expect "fsctl: $EPERM" $SB $T fsctl $H/outside.txt 0x80044101
expect "fsctl: ok" $T fsctl $H/outside.txt 0x80044101
expect "fsctl: ok" $SB $T fsctl $H/ws/in.txt 0xc0004110
expect "fsctl: ok" $SB $T fsctl $H/ws/in.txt 0xc0004111

echo "== explicit ioctl deny"
expect "tiocsti: $EPERM" sandbox-exec -p '(version 1)(allow default)(deny file-ioctl (ioctl-command 2147578994))' $T tiocsti

echo "== fail closed"
expect "cannot enforce a deny of 'sysctl-read'" sandbox-exec -p '(version 1)(allow default)(deny sysctl-read)' /usr/bin/true
expect "cannot enforce a deny narrowed by (socket-domain ...)" sandbox-exec -p '(version 1)(allow default)(deny file-write* (socket-domain 2))' /usr/bin/true
expect "already sandboxed" $SB sandbox-exec -p '(version 1)(allow default)' /usr/bin/true
expect "rc=71" sh -c "sandbox-exec -p '(version 1)(allow default)(deny process-fork)' /usr/bin/true; echo rc=\$?"

echo "== named profiles"
expect "write: $EPERM" sandbox-exec -n no-write $T write /tmp/t2
expect "tcp-connect: $EPERM" sandbox-exec -n no-network $T tcp 10.0.2.2 80

if [ -x $H/.local/bin/codex ] && [ -f $X/fake.py ]; then
echo "== Codex 0.174.0 workspace-write through the real sandbox-exec"
codex_run() {
	echo "$1" > $X/fake.cmd
	(cd $H/ws && FAKE_KEY=x $H/.local/bin/codex exec --skip-git-repo-check -s workspace-write -c model_provider=fake \
	    -c 'model_providers.fake={name="fake",base_url="http://127.0.0.1:18791/v1",wire_api="responses",env_key="FAKE_KEY"}' \
	    -m fake-model "run it" </dev/null 2>&1)
}
(cd $X && python3 fake.py 18791 > fake.out 2>&1 &)
sleep 2
expect "puredarwin" codex_run hostname
expect "edited-by-codex" codex_run "echo edited-by-codex > $H/ws/edited.txt && cat $H/ws/edited.txt"
expect "edited-by-codex" cat $H/ws/edited.txt
codex_run "echo escaped > $H/outside.txt" >/dev/null
# the tool output Codex sent back to the model
expect "operation not permitted: $H/outside.txt" sh -c "grep OUTPUT $X/fake.log | tail -1"
expect "hi" cat $H/outside.txt
expect "OUTSIDE_UNCHANGED" sh -c "grep -q escaped $H/outside.txt || echo OUTSIDE_UNCHANGED"
fi

echo "RESULT pass=$pass fail=$fail"
