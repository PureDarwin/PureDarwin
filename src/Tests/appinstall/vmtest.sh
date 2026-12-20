#!/bin/sh
# vmtest.sh - the install helper tests, run as root by a LaunchDaemon on a real PureDarwin VM.
# Everything goes to the console, which is the serial port. Users: user (admin, the session's), padmin (admin,
# adminpw), pnon (not admin, nonpw). Part 1 needs no dialog (a root caller may hand pdauthd a name and password);
# part 2 is driven through the session's Terminal and the dialogs by tests/appinstall/drive.py on the host.
exec >/dev/console 2>&1
echo "=== APPINSTALL TESTS BEGIN"
for f in /sbin/launchd /usr/lib/system/libxpc.dylib /System/Library/Frameworks/Security.framework/Versions/A/Security \
    /usr/libexec/pdauthd /System/Library/CoreServices/SecurityAgent.app/Contents/MacOS/SecurityAgent \
    /System/Library/CoreServices/Finder.app/Contents/MacOS/Finder /usr/bin/xip \
    "/System/Library/CoreServices/Applications/Archive Utility.app/Contents/MacOS/Archive Utility" \
    /Applications/.PDAppInstall.app/Contents/MacOS/pdappinstall \
    /Applications/.PDAppInstall.app/Contents/XPCServices/org.puredarwin.appinstall.xpc/Contents/MacOS/org.puredarwin.appinstall \
    /Applications/.PDAppInstall.app/Contents/XPCServices/org.puredarwin.appinstall.xpc/Contents/Info.plist \
    /usr/local/bin/pdaitest /usr/local/share/appinstall/TestX.xip /usr/local/share/appinstall/TestZ.zip /usr/local/bin/roleattack /usr/local/share/appinstall/vmtest.sh; do
  echo "GUESTSUM $(sha256sum < "$f" | cut -c1-64) $f"; done
AS=/usr/local/bin/roleattack
T=/usr/local/bin/pdaitest
RELAY=/Applications/.PDAppInstall.app/Contents/MacOS/pdappinstall
sleep 20
# the base image may be older than e1342acb3: /Applications must be root:admin 0755 for launchd to start root services there
ls -ld /Applications; chown root:admin /Applications; chmod 755 /Applications; ls -ld /Applications
grep -q "^_securityagent:" /etc/passwd || {
  echo "_securityagent:*:92:92:SecurityAgent:/var/empty:/usr/bin/false" >> /etc/passwd
  echo "_securityagent:*:92:92::0:0:SecurityAgent:/var/empty:/usr/bin/false" >> /etc/master.passwd
  echo "_securityagent:*:92:" >> /etc/group; }
/usr/sbin/dsuser add padmin -p adminpw -a
/usr/sbin/dsuser add pnon -p nonpw
/usr/sbin/dsuser passwd user -p userpw
id user; id padmin; id pnon
echo "helper in the image:"; ls -lR /Applications/.PDAppInstall.app 2>/dev/null | head -30; ls -ldn /Applications/.PDAppInstall.app

# fixtures: a small app that prints a line, one with links, one nobody but root may read
F=/tmp/ai; rm -rf $F; mkdir -p $F; chmod 755 $F
mkapp() { d=$1/Contents; mkdir -p $d/MacOS $d/Resources
  printf '%s\n' '#!/bin/sh' "echo \"$(basename $1) launched as uid \$(id -u)\"" > $d/MacOS/$(basename $1 .app); chmod 755 $d/MacOS/$(basename $1 .app)
  echo "data" > $d/Resources/data.txt; chmod 666 $d/Resources/data.txt
  printf '<?xml version="1.0"?><plist version="1.0"><dict><key>CFBundleExecutable</key><string>%s</string></dict></plist>\n' "$(basename $1 .app)" > $d/Info.plist; }
mkapp $F/TestApp.app; chmod 4777 $F/TestApp.app/Contents/MacOS/TestApp          # a setuid bit must not survive
ln -s ../Resources/data.txt $F/TestApp.app/Contents/MacOS/data-link               # a link inside the bundle is fine
mkapp $F/Evil.app; ln -s /etc $F/Evil.app/Contents/Resources/etc
mkapp $F/Evil2.app; ln -s ../../../../.. $F/Evil2.app/Contents/Resources/up
mkapp $F/Evil3.app; mkdir $F/Evil3.app/Contents/Resources/sub; ln -s . $F/Evil3.app/Contents/Resources/sub/self
ln -s sub/self/.. $F/Evil3.app/Contents/Resources/viaself
mkapp $F/Fifo.app; { mkfifo $F/Fifo.app/Contents/Resources/pipe || mknod $F/Fifo.app/Contents/Resources/pipe p; } 2>/dev/null
mkapp /var/root/Secret.app; chmod -R go-rwx /var/root/Secret.app; chmod 700 /var/root
cp /usr/local/share/appinstall/TestZ.zip /Applications/TestZ.zip; chown root:admin /Applications/TestZ.zip; chmod 644 /Applications/TestZ.zip
rm -rf /Applications/TestX.app /Applications/TestZ.app
chown -R user:staff $F/TestApp.app $F/Evil.app $F/Evil2.app $F/Evil3.app $F/Fifo.app
# a few things for the destination tests
rm -rf /Applications/TestApp.app /Applications/.TestApp.app.pdinstall /Applications/Link.app /Applications/Plain.app
mkdir /Applications/Plain.app; ln -s /etc /Applications/Link.app
ETCSUM=$(ls -la /etc | sha256sum | cut -c1-16)
t() { echo; echo "--- $*"; }
ls_app() { ls -ldn "$1"; find "$1" -exec ls -ldn {} \; 2>/dev/null | head -${2:-20}; }
ADM="-u padmin -p adminpw"

t "P1 admin password from a root caller: copy TestApp.app into /Applications"
$T $ADM copy $F/TestApp.app /Applications/TestApp.app
ls_app /Applications/TestApp.app 20
echo "owner/mode of every item (must be uid 0, gid 80, dirs 755, files 755 or 644, no setuid):"
find /Applications/TestApp.app -exec ls -ldn {} \;
find /Applications/TestApp.app \( -perm -4000 -o -perm -2000 \) -print | sed 's/^/SETID FOUND: /'
echo "hidden build folder left behind:"; ls -d /Applications/.*.pdinstall 2>&1
t "P1b the app launches (as user, as pnon)"
/Applications/TestApp.app/Contents/MacOS/TestApp; $AS -as pnon /Applications/TestApp.app/Contents/MacOS/TestApp
cat /Applications/TestApp.app/Contents/MacOS/data-link
t "P2 the same destination again: refused, the first is untouched"
$T $ADM copy $F/TestApp.app /Applications/TestApp.app; ls -ldn /Applications/TestApp.app
t "P3 wrong password for an admin, then a non-admin's own password: refused, nothing copied"
$T -u padmin -p wrongpw copy $F/TestApp.app /Applications/Wrong1.app; ls -d /Applications/Wrong1.app 2>&1
sleep 3
$T -u pnon -p nonpw copy $F/TestApp.app /Applications/Wrong2.app; ls -d /Applications/Wrong2.app 2>&1
t "P4 destinations outside /Applications through the helper: all refused"
sleep 3
$T $ADM copy $F/TestApp.app /System/Library/Evil.app copy $F/TestApp.app /usr/Evil.app copy $F/TestApp.app /usr/bin/Evil.app \
  copy $F/TestApp.app /Applications/.Hidden.app copy $F/TestApp.app /Applications/Sub/Evil.app copy $F/TestApp.app /Applications/NotAnApp \
  copy $F/TestApp.app /Applications/Link.app copy $F/TestApp.app /Applications/Plain.app copy $F/TestApp.app /Applications/../usr/Evil.app \
  copy $F/TestApp.app /private/etc/Evil.app copy $F/TestApp.app /tmp/ai/Out.app
ls -d /System/Library/Evil.app /usr/Evil.app /usr/bin/Evil.app /Applications/.Hidden.app /Applications/Sub /Applications/NotAnApp /tmp/ai/Out.app /private/etc/Evil.app 2>&1
t "P5 bundles with links out, a link through a link, a pipe: refused, nothing left, /etc unchanged"
$T $ADM copy $F/Evil.app /Applications/Evil.app copy $F/Evil2.app /Applications/Evil2.app copy $F/Evil3.app /Applications/Evil3.app \
  copy $F/Fifo.app /Applications/Fifo.app
ls -da /Applications/*Evil* /Applications/*Fifo* /Applications/.*pdinstall 2>&1
[ "$(ls -la /etc | sha256sum | cut -c1-16)" = "$ETCSUM" ] && echo "ETC UNCHANGED" || echo "ETC CHANGED"
t "P6 a source the caller cannot read: copy /var/root/Secret.app as pnon (needs a grant: later), as root it works"
t "P7 remove: /System, /usr, a link, a folder that is not an app, a file: refused; TestApp.app: removed"
$T $ADM remove /System/Library/CoreServices remove /usr/bin remove /Applications/Link.app remove /Applications remove /Applications/Plain.app/../Link.app \
  remove /Applications/.PDAppInstall.app remove /Applications/TestApp.app
ls -d /System/Library/CoreServices /usr/bin /Applications/Link.app /Applications/.PDAppInstall.app /Applications/TestApp.app 2>&1
t "P8 relay attacks: no authorization, a forged form, a replayed one (root redeems once per service, its client is pnon)"
rm -f /Applications/Atk.app
printf 'C\0%s\0/Applications/Atk.app\0' $F/TestApp.app > /tmp/ai/cmd
cat > /tmp/ai/relay.sh <<'XEOF'
#!/bin/sh
# usage: relay.sh zero|random
if [ "$1" = zero ]; then dd if=/dev/zero bs=32 count=1 2>/dev/null; else dd if=/dev/urandom bs=32 count=1 2>/dev/null; fi
cat /tmp/ai/cmd
XEOF
chmod 755 /tmp/ai/relay.sh; chmod 644 /tmp/ai/cmd
echo "zero form, as pnon:"; $AS -as pnon /bin/sh -c "/tmp/ai/relay.sh zero | $RELAY"
echo "random form, as pnon:"; $AS -as pnon /bin/sh -c "/tmp/ai/relay.sh random | $RELAY"
ls -d /Applications/Atk.app 2>&1

echo "PART1 DONE"
t "G1 the dialogs in the logged-in user's session: the host types 'sh /tmp/ai-g' into the VM's Terminal, then names and passwords"
cat > /tmp/ai-g <<'XEOF'
#!/bin/sh
T=/usr/local/bin/pdaitest; AS=/usr/local/bin/roleattack; F=/tmp/ai
mark() { echo "$1" > /dev/console; }
{
echo "AI-MARK G0 where the compositor socket and the session directories are"
id; echo "XDG=$XDG_RUNTIME_DIR WAYLAND=$WAYLAND_DISPLAY"
ls -ld /var/run /var/run/user
ls -laR /var/run/user | head -40
ps -axo pid,uid,args | grep -i "argon\|loginwindow\|neuswc" | grep -v grep | head
} > /dev/console 2>&1
mark "AI-MARK A1 admin user, three wrong passwords"
$T copy $F/TestApp.app /Applications/TestApp.app > /tmp/ai-a1.out 2>&1; cat /tmp/ai-a1.out > /dev/console
ls -d /Applications/TestApp.app /Applications/.*.pdinstall > /dev/console 2>&1
mark "AI-MARK A2 admin user, Cancel"
$T copy $F/TestApp.app /Applications/TestApp.app > /tmp/ai-a2.out 2>&1; cat /tmp/ai-a2.out > /dev/console
ls -d /Applications/TestApp.app /Applications/.*.pdinstall > /dev/console 2>&1
mark "AI-MARK A3 admin user, the right password"
$T copy $F/TestApp.app /Applications/TestApp.app > /tmp/ai-a3.out 2>&1; cat /tmp/ai-a3.out > /dev/console
ls -ldn /Applications/TestApp.app > /dev/console 2>&1
find /Applications/TestApp.app -exec ls -ldn {} \; > /dev/console 2>&1
/Applications/TestApp.app/Contents/MacOS/TestApp > /dev/console 2>&1
mark "AI-MARK A4 admin user, xip --expand in /Applications, the right password"
( cd /Applications && /usr/bin/xip --expand /usr/local/share/appinstall/TestX.xip ) > /tmp/ai-a4.out 2>&1; cat /tmp/ai-a4.out > /dev/console
ls -ldn /Applications/TestX.app > /dev/console 2>&1
find /Applications/TestX.app -exec ls -ldn {} \; > /dev/console 2>&1
/Applications/TestX.app/Contents/MacOS/TestX > /dev/console 2>&1
mark "AI-MARK A5 admin user, Archive Utility on /Applications/TestZ.zip, the right password"
"/System/Library/CoreServices/Applications/Archive Utility.app/Contents/MacOS/Archive Utility" /Applications/TestZ.zip > /tmp/ai-a5.out 2>&1; cat /tmp/ai-a5.out > /dev/console
ls -ldn /Applications/TestZ.app > /dev/console 2>&1
find /Applications/TestZ.app -exec ls -ldn {} \; > /dev/console 2>&1
/Applications/TestZ.app/Contents/MacOS/TestZ > /dev/console 2>&1
touch /tmp/ai-done-a
XEOF
chmod 755 /tmp/ai-g
echo "G1 READY"
i=0; while [ $i -lt 600 ] && [ ! -e /tmp/ai-done-a ]; do sleep 5; i=$((i+1)); done
# non-admin pnon, started here (it has no session of its own: its dialogs go to the console session)
mark() { echo "$1" > /dev/console; }
mark "AI-MARK N1 non-admin pnon, its own password three times"
$AS -as pnon $T copy $F/TestApp.app /Applications/PnonOwn.app > /tmp/ai-n1.out 2>&1; cat /tmp/ai-n1.out > /dev/console
ls -d /Applications/PnonOwn.app /Applications/.*.pdinstall > /dev/console 2>&1
mark "AI-MARK N2 non-admin pnon, an admin's name and password, copies TestApp then tries Secret.app then removes"
$AS -as pnon $T copy $F/TestApp.app /Applications/PnonApp.app copy /var/root/Secret.app /Applications/Secret.app \
  copy $F/TestApp.app /usr/PnonEvil.app remove /Applications/PnonApp.app > /tmp/ai-n2.out 2>&1; cat /tmp/ai-n2.out > /dev/console
ls -d /Applications/PnonApp.app /Applications/Secret.app /usr/PnonEvil.app /Applications/.*.pdinstall > /dev/console 2>&1
mark "AI-MARK DONE"
sleep 10
t "final state of /Applications"
ls -lan /Applications
echo "=== APPINSTALL TESTS END"
