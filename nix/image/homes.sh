# homes.sh - root's and the first person's shell files, the login window's auto login and sudoers
# shellcheck shell=bash

cat > $staging/var/root/.profile <<'EOF'
test -r /etc/profile && . /etc/profile
EOF
cat > $staging/var/root/.zprofile <<'EOF'
test -r /etc/zprofile && . /etc/zprofile
EOF
cat > $staging/var/root/.zshrc <<'EOF'
test -r /etc/zshrc && . /etc/zshrc
EOF
if [ -f "$staging/etc/i3/config.keycodes" ]; then
  mkdir -p "$staging/var/root/.config/i3"
  cp "$staging/etc/i3/config.keycodes" "$staging/var/root/.config/i3/config"
  chmod 755 "$staging/var/root/.config" "$staging/var/root/.config/i3"
  chmod 644 "$staging/var/root/.config/i3/config"
elif [ -f "$staging/etc/i3/config" ]; then
  mkdir -p "$staging/var/root/.config/i3"
  cp "$staging/etc/i3/config" "$staging/var/root/.config/i3/config"
  chmod 755 "$staging/var/root/.config" "$staging/var/root/.config/i3"
  chmod 644 "$staging/var/root/.config/i3/config"
fi
if [ -n "$PD_USER_NAME" ]; then
  # the first home starts from root's shell files, PD has no User Template
  home="$staging/Users/$PD_USER_NAME"
  mkdir -p "$home/.cache/fontconfig"
  cp $staging/var/root/.profile $staging/var/root/.zprofile $staging/var/root/.zshrc "$home/"
  [ ! -d "$staging/var/root/.config" ] || cp -a "$staging/var/root/.config" "$home/"
  chmod 755 "$home"
  chmod 700 "$home/.cache" "$home/.cache/fontconfig"
fi
if [ -n "$PD_AUTO_LOGIN" ]; then
  mkdir -p $staging/Library/Preferences
  cat > $staging/Library/Preferences/com.apple.loginwindow.plist <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>autoLoginUser</key>
	<string>$PD_USER_NAME</string>
</dict>
</plist>
EOF
  chmod 644 $staging/Library/Preferences/com.apple.loginwindow.plist
fi
# admins run anything through sudo without a password
if [ -e "$staging/usr/bin/sudo" ]; then
  mkdir -p $staging/etc/sudoers.d
  printf '%s\n' 'Defaults !lecture, !mail_badpass' 'root ALL=(ALL) ALL' '@includedir /etc/sudoers.d' > $staging/etc/sudoers
  printf '%s\n' '%admin ALL=(ALL) NOPASSWD: ALL' > $staging/etc/sudoers.d/admin
  chmod 440 $staging/etc/sudoers $staging/etc/sudoers.d/admin
  chmod 755 $staging/etc/sudoers.d
fi
# master.passwd stays root-only, as set where it is written
chmod 644 \
  $staging/etc/passwd \
  $staging/etc/group \
  $staging/etc/profile \
  $staging/etc/zshenv \
  $staging/etc/zprofile \
  $staging/etc/zshrc \
  $staging/etc/shells \
  $staging/etc/ttys \
  $staging/etc/gettytab \
  $staging/var/root/.profile \
  $staging/var/root/.zprofile \
  $staging/var/root/.zshrc
