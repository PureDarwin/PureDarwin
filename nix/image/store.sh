# store.sh - the system closure in the image's /nix/store, the Apple paths linked through /run/current-system
# shellcheck shell=bash

# the closure goes into /nix/store, registered so nix-store and the collector know it
mkdir -p "$staging/nix/store" "$staging/nix/var/nix/profiles" "$staging/run"
while read -r p; do
  cp -a "$p" "$staging/nix/store/"
done < "$PD_SYSTEM_CLOSURE/store-paths"
HOME=$TMPDIR nix-store --store "local?root=$staging" --option build-users-group "" \
  --load-db < "$PD_SYSTEM_CLOSURE/registration"

# generation 1 of the system profile, pd-update adds the next ones
ln -s "$PD_SYSTEM" "$staging/nix/var/nix/profiles/system-1-link"
ln -s system-1-link "$staging/nix/var/nix/profiles/system"

# the rest is the system's own activation, the same one pd-update runs on a booted system: /run/current-system,
# the system entries that become links (what is not the system's stays real and writable), /etc, the accounts
# and the setuid programs' copies, made setuid with the ownership below
sh "$PD_SYSTEM/activate" --image "$staging"
