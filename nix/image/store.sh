# store.sh - the system closure in the image's /nix/store, the Apple paths linked through /run/current-system
# shellcheck shell=bash

# the closure goes into /nix/store, registered so nix-store and the collector know it
mkdir -p "$staging/nix/store" "$staging/nix/var/nix/profiles" "$staging/run"
while read -r p; do
  cp -a "$p" "$staging/nix/store/"
done < "$PD_SYSTEM_CLOSURE/store-paths"
HOME=$TMPDIR nix-store --store "local?root=$staging" --option build-users-group "" \
  --load-db < "$PD_SYSTEM_CLOSURE/registration"

ln -s "$PD_SYSTEM" "$staging/nix/var/nix/profiles/system-1-link"
ln -s system-1-link "$staging/nix/var/nix/profiles/system"
ln -s /nix/var/nix/profiles/system "$staging/run/current-system"

# whole directories become links, the rest of the root stays real and writable
for d in usr/lib usr/bin usr/sbin usr/libexec usr/share bin sbin \
         System/Library/Frameworks System/Library/PrivateFrameworks System/Library/CoreServices \
         System/Library/LaunchDaemons System/Library/LaunchAgents System/Applications; do
  [ -e "$PD_SYSTEM_TREE/$d" ] || continue
  rm -rf "$staging/$d"
  ln -s "/run/current-system/sw/$d" "$staging/$d"
done
# the store keeps no setuid bit, so sudo gets a real copy outside it, made setuid with the ownership below
if [ -e "$PD_SYSTEM_TREE/usr/bin/sudo" ]; then
  mkdir -p "$staging/usr/local/bin"
  cp "$PD_SYSTEM_TREE/usr/bin/sudo" "$staging/usr/local/bin/sudo"
fi
