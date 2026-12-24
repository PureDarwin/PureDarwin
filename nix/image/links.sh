# links.sh - toybox's applets, /bin/sh, and the /usr/bin names macOS scripts expect
# shellcheck shell=bash

for applet in \
  awk \
  chmod \
  clear \
  cmp \
  cp \
  date \
  dd \
  df \
  diff \
  du \
  env \
  expr \
  find \
  grep \
  gunzip \
  gzip \
  id \
  ln \
  ls \
  mkdir \
  mknod \
  more \
  mv \
  netcat \
  patch \
  printf \
  readlink \
  realpath \
  reset \
  rm \
  rmdir \
  sed \
  sort \
  stat \
  tar \
  touch \
  truncate \
  tty \
  which \
  whoami \
  xargs
do
  # /bin comes first in PATH, a toybox link there would hide the real command in /usr/bin
  [ -e "$staging/bin/$applet" ] || [ -e "$staging/usr/bin/$applet" ] || ln -s toybox "$staging/bin/$applet"
done
# the rest of the configured toybox applets, only where no real command of that name is installed,
# applets.txt also names config switches (toybox_fork) that are no commands
for applet in \
  basename cat cksum cut dirname echo false head hostname kill md5sum pwd seq sha1sum sha256sum sha512sum \
  sleep tail test timeout tr true uname uniq vi wc yes \
  $(grep -v '^toybox' "$staging/applets.txt" 2>/dev/null)
do
  [ -e "$staging/bin/toybox" ] || break
  if [ ! -e "$staging/bin/$applet" ] && [ ! -e "$staging/usr/bin/$applet" ] &&
     [ ! -e "$staging/sbin/$applet" ] && [ ! -e "$staging/usr/sbin/$applet" ]; then
    ln -s toybox "$staging/bin/$applet"
  fi
done
ln -s toybox "$staging/usr/bin/env"
# /bin/sh is the userland launcher, it runs the shell /private/var/select/sh names, bash as on macOS
mkdir -p "$staging/private/var/select"
if [ -x "$staging/bin/bash" ]; then
  ln -sfn /bin/bash "$staging/private/var/select/sh"
else
  ln -sfn /bin/zsh "$staging/private/var/select/sh"
fi
[ -e "$staging/bin/sh" ] || ln -sf zsh "$staging/bin/sh"

# Scripts widely assume `#!/usr/bin/env foo` works, not just `/bin/foo`.
ln -sf ../../bin/env "$staging/usr/bin/env"

# macOS keeps these in /usr/bin (and chown, sysctl in /usr/sbin) where the image puts them in /bin, installers
# and scripts such as Homebrew's name the /usr/bin path (/usr/bin/uname -m, /usr/bin/curl), so leave the link
for tool in awk basename bc bzip2 cpio cut dc diff dirname false file find grep gzip head id install mktemp od openssl patch \
  printenv printf readlink realpath scp sed sftp sort ssh ssh-add ssh-agent ssh-keygen ssh-keyscan stat stty strings \
  sw_vers tail tee touch tr true uname uniq unlink unzip wc which xargs xz zip
do
  if [ -e "$staging/bin/$tool" ] && [ ! -e "$staging/usr/bin/$tool" ]; then
    ln -s "../../bin/$tool" "$staging/usr/bin/$tool"
  fi
done
for tool in chown sysctl; do
  if [ -e "$staging/bin/$tool" ] && [ ! -e "$staging/usr/sbin/$tool" ]; then
    mkdir -p "$staging/usr/sbin"
    ln -s "../../bin/$tool" "$staging/usr/sbin/$tool"
  fi
done

# Create a cc compat for the image clang
if [ -e "$staging/usr/bin/clang" ]; then
  ln -sf clang "$staging/usr/bin/cc"
else
  ln -sf ../../bin/clang "$staging/usr/bin/cc"
fi
# and c++ for clang++, as on macOS
if [ -e "$staging/usr/bin/clang++" ] && [ ! -e "$staging/usr/bin/c++" ]; then
  ln -s clang++ "$staging/usr/bin/c++"
fi
