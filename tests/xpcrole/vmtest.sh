#!/bin/sh
# vmtest.sh - the xpcrole security tests, run as root by a LaunchDaemon on a real PureDarwin VM (not pdlinux:
# pdlinux has no privilege boundary). Everything goes to the console, which is the serial port.
# Users: padmin (admin, password adminpw), pnon (not admin, password nonpw).
exec >/dev/console 2>&1
echo "=== XPCROLE TESTS BEGIN"
# what is installed in this VM, to compare with the build's store paths on the host
for f in /sbin/launchd /usr/lib/system/libxpc.dylib /System/Library/Frameworks/Security.framework/Versions/A/Security \
    /usr/libexec/pdauthd /System/Library/CoreServices/SecurityAgent.app/Contents/MacOS/SecurityAgent \
    /usr/local/bin/roleattack /usr/local/share/xpcrole/RoleTest.app/Contents/MacOS/roleclient \
    /usr/local/share/xpcrole/RoleTest.app/Contents/XPCServices/org.puredarwin.roletest.xpc/Contents/MacOS/org.puredarwin.roletest \
    /usr/local/share/xpcrole/vmtest.sh; do echo "GUESTSUM $(sha256sum < $f | cut -c1-64) $f"; done
S=/usr/local/share/xpcrole
A=/Applications/RoleTest.app
C=$A/Contents/MacOS/roleclient
SVC=$A/Contents/XPCServices/org.puredarwin.roletest.xpc
AS=/usr/local/bin/roleattack
REC=/Library/Preferences/org.puredarwin.roletest.plist
sleep 20
# images from e1342acb3 on ship /Applications 0755; this base image is older, so tighten it here
ls -ld /Applications; chmod 755 /Applications; ls -ld /Applications
# the dialog's own account; images from this branch carry it (image.nix), this older base image gets it here
grep -q "^_securityagent:" /etc/passwd || {
  echo "_securityagent:*:92:92:SecurityAgent:/var/empty:/usr/bin/false" >> /etc/passwd
  echo "_securityagent:*:92:92::0:0:SecurityAgent:/var/empty:/usr/bin/false" >> /etc/master.passwd
  echo "_securityagent:*:92:" >> /etc/group; }
id _securityagent
/usr/sbin/dsuser add padmin -p adminpw -a
/usr/sbin/dsuser add pnon -p nonpw
id padmin; id pnon
# the app, root-owned under /Applications, plus the bad copies
rm -rf $A /Applications/RoleTestW.app /Applications/RoleTestA.app /Applications/LinkTest.app /Library/RoleCopy.app
cp -R $S/RoleTest.app $A; chown -R root:wheel $A; chmod -R go-w $A
cp -R $A /Applications/RoleTestW.app; mkdir -p /Applications/RoleTestW.app/Contents/Resources
chmod 775 /Applications/RoleTestW.app/Contents/Resources
cp -R $A /Applications/RoleTestA.app; chmod 775 /Applications/RoleTestA.app/Contents/XPCServices
cp -R $A /Library/RoleCopy.app; ln -s /Library/RoleCopy.app /Applications/LinkTest.app
cp $AS /tmp/roleattack; chmod 755 /tmp/roleattack
t() { echo; echo "--- $*"; }
run() { u=$1; shift; $AS -as $u "$@"; }
rm -f $REC

t "P1 admin password, sent by a root caller (the only one pdauthd takes a password from), service root writes"
$C -u padmin -p adminpw; ls -l $REC; cat $REC; rm -f $REC
t "R1a non-root caller sends padmin's name and password: Security drops them, no prompt possible here"
run pnon $C -u padmin -p adminpw; ls -l $REC 2>&1
t "R1b non-root caller sends them to pdauthd directly (roleclient would not): pdauthd refuses"
run pnon $AS -rawpass padmin adminpw
t "A1 no authorization"
run pnon $C -n; ls -l $REC 2>&1
t "A2 forged external form"
run pnon $C -f; ls -l $REC 2>&1
t "A3 replay: a root client's form, used once by its own service, then sent by pnon"
$C -u padmin -p adminpw -s /tmp/form.bin; rm -f $REC; chmod 644 /tmp/form.bin
run pnon $C -l /tmp/form.bin; ls -l $REC 2>&1
t "A3b replay by root from another process"
$C -l /tmp/form.bin; ls -l $REC 2>&1
t "R6 the same form checked by pnon itself: only root redeems"
run pnon $AS -check /tmp/form.bin
t "A4 non-admin name and password (root caller)"
$C -u pnon -p nonpw; ls -l $REC 2>&1
t "A4b admin name, wrong password"
sleep 3; $C -u padmin -p wrong; ls -l $REC 2>&1
t "R2a a right name with a newline is refused before anything is shown"
$C -u padmin -p adminpw -R "$(printf 'harmless\nfake text')"; ls -l $REC 2>&1
t "R2b a right name with a control character"
$C -u padmin -p adminpw -R "$(printf 'bad\033right')"
t "R4b backoff: padmin2 wrong once, the right password at once is refused, then after the wait granted"
/usr/sbin/dsuser add padmin2 -p admin2pw -a
$C -u padmin2 -p wrong > /dev/null; $C -u padmin2 -p admin2pw; ls -l $REC 2>&1; sleep 4
$C -u padmin2 -p admin2pw; ls -l $REC 2>&1; rm -f $REC
t "R4a a client trickling bytes to pdauthd does not hold up others"
run pnon $AS -trickle 40 > /tmp/trickle.out & sleep 2
date +%s; $C -u padmin -p adminpw; date +%s; rm -f $REC; wait; cat /tmp/trickle.out
t "R3a the root job goes away when its client exits"
run pnon $AS -hold $SVC 4 & sleep 2; echo while-alive:; launchctl list | grep -c "roletest.root"; wait; sleep 3; echo after:; launchctl list | grep -c "roletest.root"
t "R3b caps: 10 live requests from pnon, at most 8 get a root job"
i=0; while [ $i -lt 10 ]; do run pnon $AS -hold $SVC 20 > /tmp/cap.$i & i=$((i+1)); done; sleep 6
cat /tmp/cap.*; launchctl list | grep -c "roletest.root"; wait; sleep 3; echo after:; launchctl list | grep -c "roletest.root"
t "A5 DYLD_INSERT_LIBRARIES on the client: service environment stays clean"
run pnon /usr/bin/env DYLD_INSERT_LIBRARIES=/usr/lib/libz.1.dylib DYLD_LIBRARY_PATH=/tmp MallocStackLogging=1 $C -n
t "A5b DYLD_INSERT_LIBRARIES on a root client with an admin password: service still clean, grant works"
/usr/bin/env DYLD_INSERT_LIBRARIES=/usr/lib/libz.1.dylib $C -u padmin -p adminpw; rm -f $REC
t "A6 closed stdout and stderr on the client (service fds should be 0-2 on /dev/null)"
run pnon /bin/sh -c "$C -n 1>&- 2>&- 3>&- ; echo client-exit \$?" ; run pnon /bin/sh -c "$C -n > /tmp/a6.out 1>&-; true"
/bin/sh -c "exec 1>&-; exec $C -u padmin -p adminpw" ; cat $REC; rm -f $REC
t "A7 app copy in /tmp, run by pnon (launchd must refuse, service runs as pnon)"
run pnon /bin/sh -c "rm -rf /tmp/RT.app; cp -R $A /tmp/RT.app; /tmp/RT.app/Contents/MacOS/roleclient -n"; ls -l $REC 2>&1
t "A7b same with the copy chowned to root in /tmp"
chown -R root:wheel /tmp/RT.app; run pnon /tmp/RT.app/Contents/MacOS/roleclient -n
t "A8 app copy in ~pnon"
run pnon /bin/sh -c "rm -rf ~/RT.app; cp -R $A ~/RT.app; ~/RT.app/Contents/MacOS/roleclient -n"
t "A9 symlinked ancestor: /Applications/LinkTest.app -> /Library/RoleCopy.app"
run pnon /Applications/LinkTest.app/Contents/MacOS/roleclient -n
run pnon /tmp/roleattack /Applications/LinkTest.app/Contents/XPCServices/org.puredarwin.roletest.xpc
t "A10 group-writable folder in the bundle (not an ancestor of the service)"
run pnon /Applications/RoleTestW.app/Contents/MacOS/roleclient -n
t "A10b group-writable ancestor (XPCServices)"
run pnon /Applications/RoleTestA.app/Contents/MacOS/roleclient -n
t "A11 caller claims another pid (1): the job is named for the real caller"
run pnon /tmp/roleattack $SVC 1; echo "my shell pid $$"
t "A0 /Applications group-writable again, client pnon: launchd must refuse, nothing runs as root"
chmod 775 /Applications; run pnon $C -n; ls -l $REC 2>&1; chmod 755 /Applications
t "A12 lookup of a root instance by name"
run padmin /bin/sh -c "$C -n -w > /tmp/a12.out & sleep 6; cat /tmp/a12.out"
N=$(ls /var/run 2>/dev/null >/dev/null; launchctl list 2>/dev/null | awk '/org.puredarwin.roletest.root/ {print $3; exit}')
echo "root job: $N"; [ -n "$N" ] && run pnon /tmp/roleattack -L "$N"
t "A13 path tricks sent straight to launchd"
for p in /Applications/../tmp/RT.app/Contents/XPCServices/org.puredarwin.roletest.xpc \
         /tmp/RT.app/Contents/XPCServices/org.puredarwin.roletest.xpc \
         /Applications/RoleTest.app/Contents/XPCServices/org.puredarwin.roletest.xpc/ \
         Applications/RoleTest.app/Contents/XPCServices/org.puredarwin.roletest.xpc \
         /Applications/RoleTest.app ; do run pnon /tmp/roleattack "$p"; done
t "T1 one client, two root services (two apps): both jobs go when it exits"
rm -rf /Applications/RoleTest2.app; cp -R $A /Applications/RoleTest2.app; chown -R root:wheel /Applications/RoleTest2.app; chmod -R go-w /Applications/RoleTest2.app
echo before:; launchctl list | grep -c "roletest.root"
run pnon $AS -two $SVC /Applications/RoleTest2.app/Contents/XPCServices/org.puredarwin.roletest.xpc 6 & sleep 3
echo while-alive:; launchctl list | grep -c "roletest.root"; wait; sleep 3; echo after:; launchctl list | grep -c "roletest.root"
t "D1 a client that is itself a LaunchDaemon (UserName pnon): launchd still reaps it, its root job goes too"
cat > /tmp/org.puredarwin.roledaemon.plist <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict><key>Label</key><string>org.puredarwin.roledaemon</string>
<key>UserName</key><string>pnon</string>
<key>ProgramArguments</key><array><string>$AS</string><string>-hold</string><string>$SVC</string><string>4</string></array>
<key>RunAtLoad</key><true/></dict></plist>
EOF
launchctl load /tmp/org.puredarwin.roledaemon.plist; sleep 2; echo while-alive:; launchctl list | grep -E "roledaemon|roletest.root"
sleep 8; echo after:; launchctl list | grep -E "roledaemon|roletest.root"; launchctl unload /tmp/org.puredarwin.roledaemon.plist
t "S1 pnon opens 8 pdauthd connections at once: 4 are served, the rest refused; padmin and root still get answers"
i=0; while [ $i -lt 8 ]; do run pnon $AS -trickle 9 > /tmp/slot.$i & i=$((i+1)); done; sleep 2
run pnon $AS -create; run padmin $AS -create; $AS -create; wait; cat /tmp/slot.*
t "G1 the dialog in the logged-in user's session: the host types 'sh /tmp/g1' into the VM's Terminal, then the password"
/usr/sbin/dsuser passwd user -p userpw; echo PASSWD=$?; rm -f $REC /tmp/g1.out
echo "dslocal admin group:"; tr -d '\t' < /var/db/dslocal/nodes/Default/groups/admin.plist | grep -A6 "<key>users</key>" | grep "<string>"
printf '%s\n' '#!/bin/sh' "$C -i -R org.puredarwin.roletest.second > /tmp/g1.out 2>&1" > /tmp/g1; chmod 755 /tmp/g1
echo "G1 READY"; i=0; while [ $i -lt 30 ] && ! grep -q reply /tmp/g1.out 2>/dev/null; do sleep 5; i=$((i+1)); done
cat /tmp/g1.out; ls -l $REC 2>&1; cat $REC 2>&1
t "C1 nobody answers the dialog (pnon, no session of its own: it goes to the console session): cancelled after 90 s"
run pnon $C -i; ls -l $REC 2>&1
t "L1 concurrent guessing by one requester (root, env path): one PBKDF2 per backoff window"
i=0; while [ $i -lt 8 ]; do $C -u padmin -p wrong$i > /dev/null 2>&1 & i=$((i+1)); done; wait
t "L2 ten failures lock out the requester (root) for padmin; the right password is then refused"
for w in 1 2 4 8 16 30 30 30 30; do sleep $((w + 1)); $C -u padmin -p wrongagain > /dev/null 2>&1; done
sleep 31; $C -u padmin -p adminpw; ls -l $REC 2>&1
t "H1 hostile client (pnon) points DISPLAY, WAYLAND_DISPLAY, XDG_RUNTIME_DIR at its own socket and swaps its bootstrap port; the host types padmin's password (padmin is locked out for root only)"
rm -f $REC; run pnon $AS -evilui > /tmp/h1.out 2>&1 &
# the client is slow to ask: with its bootstrap port swapped, its own lookups have to time out first
i=0; while [ $i -lt 40 ] && ! ps -ax | grep -q "[S]ecurityAgent"; do sleep 3; i=$((i+1)); done; sleep 8
echo "dialog process (uid pid command):"; ps -ax -o uid,pid,command | grep "[S]ecurityAgent" | cut -c1-120
SA=$(ps -ax -o pid,command | grep "[S]ecurityAgent" | awk '{print $1}' | head -n 1)
[ -n "$SA" ] && { run pnon $AS -taskfor $SA; run user $AS -taskfor $SA; }
echo "a second dialog from pnon meanwhile:"; run pnon $C -i 2>&1 | head -n 1
echo "H1 READY"; wait; cat /tmp/h1.out
t "launchd and pdauthd log"
grep -hE "root XPC|Root XPC|Refused" /var/log/*.log 2>/dev/null | tail -n 40
echo "=== XPCROLE TESTS END"
