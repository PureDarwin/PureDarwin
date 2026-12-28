# headers.sh - /usr/include for compilers in the guest
# shellcheck shell=bash

# System C headers for in-guest compilers (tcc): staged by the libsystem
# build under pd-guest-headers/ (see build.nix) so cross-built ports never
# see them, the guest gets them at /usr/include.
if [ -d "$staging/pd-guest-headers" ]; then
  mkdir -p "$staging/usr/include"
  # Copy via an independent intermediate so this can't hit a "same file"
  # error when a staged package left usr/include hardlinked to the
  # pd-guest-headers inode (happens for the userland+stripped base combo),
  # the intermediate has fresh inodes, so the final copy always overwrites
  # cleanly. Result is identical to a plain cp for every image.
  rm -rf "$staging/.pd-guest-headers-tmp"
  cp -a "$staging/pd-guest-headers" "$staging/.pd-guest-headers-tmp"
  cp -a "$staging/.pd-guest-headers-tmp"/. "$staging/usr/include/"
  rm -rf "$staging/.pd-guest-headers-tmp" "$staging/pd-guest-headers"
  sdkInclude=$PD_APPLE_SDK/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk
  # the Mach userland headers as the build's SDK has them, the MIG interfaces (task.h, clock.h, ...) and
  # libsystem_kernel's own (vm_page_size.h, mach_init.h), over the raw xnu ones
  cp -RL "$sdkInclude/usr/include/mach/." "$staging/usr/include/mach/"
  chmod -R u+w "$staging/usr/include/mach"
  # our own clang predefines the platform cdefs.h looks for. With any other compiler the 64-bit calls got
  # $UNIX2003 names, which libSystem does not have. The SDK's copy starts with the same line
  chmod u+w "$staging/usr/include/sys" "$staging/usr/include/sys/cdefs.h"
  sed -i '1i #define __DARWIN_ONLY_UNIX_CONFORMANCE 1' "$staging/usr/include/sys/cdefs.h"
  # the rest of what the SDK has that frameworks compile against, so a guest clang needs no sysroot
  for h in libproc.h ptrcheck.h; do
    cp -L "$sdkInclude/usr/include/$h" "$staging/usr/include/"
  done
  if [ -d "$staging/System/Library/Frameworks/IOKit.framework/Versions/A/Headers/graphics" ]; then
    cp -L "$sdkInclude/System/Library/Frameworks/IOKit.framework/Headers/graphics/IOGraphicsTypes.h" \
      "$staging/System/Library/Frameworks/IOKit.framework/Versions/A/Headers/graphics/"
  fi
fi
# libxpc's public headers, the build's copy stays in /pd-xpc-dev for the private ones
if [ -d "$staging/pd-xpc-dev/include/xpc" ]; then
  mkdir -p "$staging/usr/include/servers"
  cp -RL "$staging/pd-xpc-dev/include/xpc" "$staging/usr/include/"
  cp -L "$staging/pd-xpc-dev/include/servers/bootstrap.h" "$staging/usr/include/servers/"
  for h in bootstrap.h launch.h vproc.h; do
    cp -L "$staging/pd-xpc-dev/include/$h" "$staging/usr/include/"
  done
  chmod -R u+w "$staging/usr/include"
fi
