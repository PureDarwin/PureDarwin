# launchd.sh - PD's own boot jobs: the hostname, the kernel log saver, D-Bus and the hfs root remount
# shellcheck shell=bash

mkdir -p $staging/System/Library/LaunchDaemons $staging/usr/libexec

cat > $staging/usr/libexec/pd-set-hostname <<'EOF'
#!/bin/sh
if test -x /bin/hostname; then
    /bin/hostname puredarwin
fi
EOF
cat > $staging/System/Library/LaunchDaemons/org.puredarwin.hostname.plist <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>Label</key>
	<string>org.puredarwin.hostname</string>
	<key>ProgramArguments</key>
	<array>
		<string>/usr/libexec/pd-set-hostname</string>
	</array>
	<key>RunAtLoad</key>
	<true/>
	<key>StandardOutPath</key>
	<string>/dev/console</string>
	<key>StandardErrorPath</key>
	<string>/dev/console</string>
</dict>
</plist>
EOF

# the kernel log saver comes from the userland build, /etc/no-dmesg-save or pdlogsave=0 turn it off
cat > $staging/System/Library/LaunchDaemons/org.puredarwin.dmesg-save.plist <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>Label</key>
	<string>org.puredarwin.dmesg-save</string>
	<key>ProgramArguments</key>
	<array>
		<string>/usr/libexec/pd-dmesg-save</string>
	</array>
	<key>RunAtLoad</key>
	<true/>
</dict>
</plist>
EOF

cat > $staging/usr/libexec/pd-dbus-launch <<'EOF'
#!/bin/sh
# launchctl's system bootstrap empties /var/run at boot (empty_dir(_PATH_VARRUN)),
# so the /var/run/dbus dir created in the image is gone by the time we run and
# dbus-daemon fails to bind /var/run/dbus/system_bus_socket. Recreate it here.
# 1777 (sticky, world-writable) matches the image staging perms: dbus-daemon
# --system drops to the messagebus user after binding and needs to write its
# pidfile/socket here, and this project has no per-file chown yet. mkdir(2)
# drops the sticky bit like on macOS, so chmod sets it afterwards.
/bin/mkdir -p /var/run/dbus
/bin/chmod 1777 /var/run/dbus
# the per-user runtime directories: loginwindow makes one for a desktop session, a console or ssh login
# makes its own (/etc/zprofile), so the parent is sticky like /tmp
/bin/mkdir -p /var/run/user
/bin/chmod 1777 /var/run/user
# D-Bus refuses to spawn a bus without a machine ID, and glib looks for it at
# /etc/machine-id or the compiled-in $prefix/var/lib/dbus/machine-id - which for a
# store-prefixed glib is a path that does not exist in the guest. Without one
# every GTK client that touches D-Bus fails with "Cannot spawn a message bus
# without a machine-id", which is what broke xfconf init for xfwm4, xfce4-panel,
# xfdesktop and xfce4-appfinder. Generate it once, on first boot.
if ! test -s /etc/machine-id; then
    if test -x /bin/dbus-uuidgen; then
        /bin/dbus-uuidgen > /etc/machine-id
    fi
fi
/bin/mkdir -p /var/lib/dbus
if test -s /etc/machine-id && ! test -s /var/lib/dbus/machine-id; then
    /bin/cp /etc/machine-id /var/lib/dbus/machine-id
fi
if test -x /bin/dbus-daemon; then
    exec /bin/dbus-daemon --config-file=/share/dbus-1/system.conf
fi
exit 0
EOF
cat > $staging/System/Library/LaunchDaemons/org.puredarwin.dbus.plist <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>Label</key>
	<string>org.puredarwin.dbus</string>
	<key>ProgramArguments</key>
	<array>
		<string>/usr/libexec/pd-dbus-launch</string>
	</array>
	<key>RunAtLoad</key>
	<true/>
	<key>StandardOutPath</key>
	<string>/dev/console</string>
	<key>StandardErrorPath</key>
	<string>/dev/console</string>
</dict>
</plist>
EOF

if [ "$PD_ROOT_FS_TYPE" = hfs ]; then
cat > $staging/usr/libexec/pd-root-remount <<'EOF'
#!/bin/sh
# The kernel mounts the root volume read-only and hfs.kext honors that
# (ext4.kext force-clears MNT_RDONLY instead, which is why the ext4 image
# never needed this). Classic Darwin does mount -uw / from /etc/rc.
# IOMediaBSDClient may not have published /dev/disk0s2 yet when this runs,
# so retry until the node shows up.
if test -x /bin/mount; then
    n=0
    while test ! -c /dev/disk0s2 -a ! -b /dev/disk0s2 -a $n -lt 50; do
        /bin/sleep 0.2
        n=$((n+1))
    done
    /bin/mount -t hfs -o update,rw /dev/disk0s2 /
fi
EOF
cat > $staging/System/Library/LaunchDaemons/org.puredarwin.root-remount.plist <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>Label</key>
	<string>org.puredarwin.root-remount</string>
	<key>ProgramArguments</key>
	<array>
		<string>/usr/libexec/pd-root-remount</string>
	</array>
	<key>RunAtLoad</key>
	<true/>
	<key>StandardOutPath</key>
	<string>/dev/console</string>
	<key>StandardErrorPath</key>
	<string>/dev/console</string>
</dict>
</plist>
EOF
fi

chmod 755 \
  $staging/usr/libexec/pd-set-hostname \
  $staging/usr/libexec/pd-dbus-launch
if [ "$PD_ROOT_FS_TYPE" = hfs ]; then
  chmod 755 $staging/usr/libexec/pd-root-remount
fi
