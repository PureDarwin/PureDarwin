#!/bin/sh
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# pd-rebuild-kc - rebuild the boot kernel collection from the kernel and kexts installed on this system
# usage: pd-rebuild-kc [OUTPUT]   write it to OUTPUT, /var/tmp/kernel without one
#        pd-rebuild-kc -i         build it and make it the kernel of the next boot, off for now
# -i makes a system generation of its own: the untouched system with this kernel, which pd-update boot installs as it
# does any other. So the untouched system stays as previous, a panic at the first start goes back to it, pd-update
# rollback does too, and the next pd-update switch puts the release's kernel in its place
# /usr/share/kc/kexts lists what the system's own collection is built from. The image build runs this on its files and
# compares, and -i does it again first: a tool that can not make the kernel the system came with installs none
set -u
PATH=/usr/sbin:/usr/bin:/sbin:/bin:$PATH

helper=/usr/libexec/pdupdatehelper
work=

say() { echo "pd-rebuild-kc: $*"; }
cleanup() { [ -z "$work" ] || rm -rf "$work"; }
die() {
  echo "pd-rebuild-kc: $*" >&2
  cleanup
  exit 1
}
trap 'cleanup; exit 1' INT TERM

# build FILE ROOT: the collection of the files under ROOT, beside FILE first, so FILE is never half of one
build() {
  kexts=$2/System/Library/Extensions
  list=$2/usr/share/kc/kexts
  kernel=$(ls "$2"/System/Library/Kernels/kernel* 2>/dev/null | head -n 1)
  [ -n "$kernel" ] || die "no kernel in $2/System/Library/Kernels"
  [ -s "$list" ] || die "no $list, which names the kexts to build in"
  out=$1
  set -- -kernel "$kernel"
  # no name in the list has a space
  for k in $(cat "$list"); do
    [ -d "$kexts/$k" ] || die "$kexts/$k is missing"
    set -- "$@" -kext "$kexts/$k"
  done
  # these name the kernel's own interfaces. Without them corecrypto, pthread and the rest do not load for want of
  # com.apple.kpi.bsd, and the kernel panics early at start
  [ -d "$kexts/System.kext/PlugIns" ] || die "$kexts/System.kext is missing"
  for p in "$kexts"/System.kext/PlugIns/*.kext; do
    set -- "$@" -codeless "$p"
  done
  say "building from $kernel"
  kc-builder "$@" -o "$out.new" && mv -f "$out.new" "$out" ||
    { rm -f "$out.new"; die "the kernel collection could not be built"; }
}

install_kernel() {
  # stays off until a rebuilt kernel was started and rolled back in a VM, PD_REBUILD_KC_TEST=1 is for that test
  [ -n "${PD_REBUILD_KC_TEST:-}" ] ||
    die "-i is off for now, installing a rebuilt kernel is not tested yet. pd-rebuild-kc FILE writes it to a file"
  [ "$(id -u)" = 0 ] || die "-i needs root"
  system=$(readlink /run/current-system 2>/dev/null)
  [ -n "$system" ] && [ -x "$system/install-boot" ] && [ -x "$helper" ] &&
    command -v pd-update > /dev/null && command -v nix-build > /dev/null ||
    die "this system does not keep its kernel in the store, pd-update can not install one. pd-rebuild-kc FILE writes it to a file"
  "$helper" esp > /dev/null || die "the disk with this system has no EFI system partition to install a kernel on"
  # there the new kernel would take the place of the only one that is known to start
  pdbless order > /dev/null 2>&1 ||
    die "the firmware has no boot entries (BIOS or 32-bit UEFI), so nothing could start if this kernel does not. Not installed, pd-rebuild-kc FILE writes it to a file"

  # a kernel built on a system that has one already belongs to the same untouched system
  base=$system
  [ ! -L "$system/untouched" ] || base=$(readlink "$system/untouched")
  work=$(mktemp -d /var/tmp/pd-rebuild-kc.XXXXXX) || die "no room in /var/tmp"
  build "$work/control" "$base/sw"
  cmp -s "$work/control" "$base/kernel" ||
    die "built from the untouched files the kernel is not the one $base came with, so one of your own could not be trusted to start. Not installed"
  rm -f "$work/control"
  build "$work/kernel" ""
  if cmp -s "$work/kernel" "$system/kernel"; then
    say "it is the kernel $system has already, nothing to install"
    cleanup
    return 0
  fi
  if cmp -s "$work/kernel" "$base/kernel"; then
    cleanup
    die "it is the untouched kernel, pd-update switch $base installs that one"
  fi

  cat > "$work/system.nix" <<'NIX'
{ base, kernel }:
let
  b = builtins.storePath base;
in
derivation {
  name = "puredarwin-system-own-kernel";
  system = builtins.currentSystem;
  builder = "${b}/sw/bin/sh";
  PATH = "${b}/sw/bin:${b}/sw/usr/bin";
  base = b;
  kernel = builtins.path { path = kernel; name = "puredarwin-own-kernel"; };
  allowSubstitutes = false;
  preferLocalBuild = true;
  args = [ "-c" ''
    set -e
    mkdir "$out"
    for f in "$base"/*; do
      case ''${f##*/} in activate|install-boot|kernel) ;; *) ln -s "$f" "$out/" ;; esac
    done
    ln -s "$kernel" "$out/kernel"
    ln -s "$base" "$out/untouched"
    # these two name the generation they belong to
    for f in activate install-boot; do
      sed "s|^system=.*|system=$out|" "$base/$f" > "$out/$f"
      grep -qxF "system=$out" "$out/$f"
      chmod 555 "$out/$f"
    done
  '' ];
}
NIX
  nix-build "$work/system.nix" --argstr base "$base" --argstr kernel "$work/kernel" -o "$work/result" > /dev/null ||
    die "the generation with this kernel could not be made, nothing was changed"
  pd-update boot "$(readlink "$work/result")" || die "the kernel was not installed"
  cleanup
  [ ! -e "$base/sw/Library/KernelCollections/AuxiliaryKernelExtensions.kc" ] ||
    say "the add-on drivers (graphics and wireless) were linked against the untouched kernel and do not load with this one"
  say "restart to try it. If it panics the machine starts $(booted) again, after a hang press the reset button"
  say "pd-update rollback goes back to the system before it. The next pd-update switch replaces this kernel with the release's, run pd-rebuild-kc -i again after it to have your own"
}
# the generation that is up now, which install-boot keeps as previous
booted() {
  b=$(sysctl -n kern.bootargs 2>/dev/null | tr ' ' '\n' | sed -n 's/^pd_system=//p' | tail -n 1)
  echo "${b:-$system}"
}

case ${1:-} in
  -i|--install) install_kernel ;;
  -*) sed -n 's/^# *\(usage: \)\{0,1\}\(pd-rebuild-kc [[-].*\)/\2/p' "$0" >&2; exit 2 ;;
  *)
    out=${1:-/var/tmp/kernel}
    build "$out" "${PD_ROOT:-}"
    say "wrote $out"
    ;;
esac
