# Samsung Galaxy J2 Pro 2018 (SM-J250, MSM8917)

The Argon desktop on the phone's own eMMC, software rendered on the framebuffer Samsung's bootloader leaves.

Chain: Samsung aboot (unlocked) -> lk2nd (msm8952, flashed to the BOOT partition) -> `fastboot boot` RAM-boots
`bootimg-msm8917-j2y18lte` (xnu-loader, the kernel collection and the boot-args in its cpio) -> the root on userdata
(`rd=disk0s48`).

    nix build .#bootimg-msm8917-j2y18lte
    nix build .#image-msm8917-j2y18lte-userdata

With the phone in lk2nd's fastboot:

    fastboot -S 32M flash userdata userdata-sparse.img   # the last write takes about 90 s
    fastboot boot boot.img

Notes on what the port relies on:

* The device tree is this port's own, `dt/j2y18lte-puredarwin.dts`, and compiles with `dtc` alone (see
  `nix/msm8917-j2y18lte.nix`): no Linux tree is read or included. It holds only what PureDarwin reads: the cpus, psci,
  memory and GIC the loader builds its own nodes from, the timer, the firmware carve-outs, the eMMC and the
  framebuffer.
* The loader only reads a `simple-framebuffer` node that is a direct child of the root, and parses its `reg` with the
  root's cell sizes, so the framebuffer node sits at the root and `/chosen` stays 2/2 like the root. lk2nd fills the
  node in and converts Samsung's 24 bit splash buffer to 32 bit with `lk2nd.pass-simplefb=autorefresh,xrgb8888`. The
  tree has no `qcom,board-id`, so lk2nd matches it on the MSM8917's SoC id alone.
* The eMMC node is in that tree, PDQcomSDHCI takes the eMMC from there. userdata is GPT entry 48, so `disk0s48`, and
  `pdemmcwritefrom=8036352` is its first block in Samsung's PIT, which keeps the kernel from writing the bootloaders,
  modem and efs.
* The stick's kernel collection leaves IOGOPFramebuffer out for room, so this board has its own (`kc-arm64-j2y18lte`).
  Without it neuswc finds no IOFramebuffer.
* The msm mesa libraries have absolute install names that the packages do not put in place (`/usr/lib/libGL.1.dylib`,
  `/lib/libdrm.2.dylib`, `/usr/lib/libLLVM.dylib`, `/lib/libwayland-*.dylib`), the `config` derivation does.
* lk2nd forces the ramdisk to 0x83600000, in Samsung's debug carve-out for anything over a few MB, which is why the
  root is on the eMMC and the boot image carries none.
* The RAM log is at 0xa9000000, the one place this phone's bootloader chain leaves alone across a warm reset. After a
  reset, `fastboot oem debug readl` / `readq` from lk2nd read it.

Not done: touch, Wi-Fi, audio, a GPU (the Adreno 308 is not driven, everything is software), power off.
