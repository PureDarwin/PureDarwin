# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
{ runCommand
, binutils
, sbsigntool
, mtools
, shim
, shimIa32
}:

# the Secure Boot twin of a PureDarwin image, shim as EFI/BOOT/BOOTX64.EFI loads the xnu-loader as grubx64.efi
# the first boot shows MokManager, which enrolls EFI/BOOT/PUREDARWIN.cer from the disk.
# With key, a directory holding MOK.key, MOK.pem and MOK.cer, the loaders are signed here. Without it the
# image is complete but its loaders are unsigned, and cert (the public MOK.cer) is what goes on the disk:
# the release key lives on a hardware token the build cannot reach, and tools/release/tag-release.sh sign-sb
# signs the loaders on the machine the token is plugged into
{ image, key ? null, cert ? null }:

assert key != null || cert != null;

let
  signed = key != null;
  certFile = if signed then "${key}/MOK.cer" else cert;
  # sign one loader into its final name, or keep it unsigned for the token to sign later
  signStep = src: dst: if signed then ''
    sbsign --key ${key}/MOK.key --cert ${key}/MOK.pem --output ${dst} ${src}
    sbverify --cert ${key}/MOK.pem ${dst}
  '' else "cp ${src} ${dst}";
in
runCommand "${image.name}-secureboot${if signed then "" else "-unsigned"}" {
  nativeBuildInputs = [ binutils sbsigntool mtools ];
} ''
  ${if signed then ''
  if [ ! -r ${key}/MOK.key ] || [ ! -r ${key}/MOK.pem ] || [ ! -r ${key}/MOK.cer ]; then
    echo "no PureDarwin MOK key, see nix/secureboot/no-key/README" >&2
    exit 1
  fi
  '' else ""}
  mkdir -p $out
  for img in ${image}/*.img; do
    name=$(basename "$img" .img)
    out_img=$out/$name-sb.img
    cp "$img" "$out_img"
    chmod u+w "$out_img"
    # the ESP is the first partition, at 1 MiB in every PureDarwin image
    esp="$out_img@@1048576"
    mcopy -n -i "$esp" ::/EFI/BOOT/BOOTX64.EFI loader.efi

    # shim refuses an image without SBAT data, the section goes at the end of the image
    end=$(objdump -p loader.efi | awk '/^SizeOfImage/ {print $2}')
    objcopy --target=efi-app-x86_64 \
      --add-section .sbat=${../secureboot/sbat.csv} \
      --set-section-flags .sbat=contents,alloc,load,readonly,data \
      --change-section-vma .sbat=0x$end \
      loader.efi loader-sbat.efi
    ${signStep "loader-sbat.efi" "grubx64.efi"}

    mcopy -o -i "$esp" grubx64.efi ::/EFI/BOOT/grubx64.efi
    mcopy -o -i "$esp" ${shim}/efi/shimx64.efi ::/EFI/BOOT/BOOTX64.EFI
    mcopy -o -i "$esp" ${shim}/efi/mmx64.efi ::/EFI/BOOT/mmx64.efi
    mcopy -o -i "$esp" ${certFile} ::/EFI/BOOT/PUREDARWIN.cer
    rm -f loader.efi loader-sbat.efi grubx64.efi

    # the same chain for 32-bit uefi when the image carries BOOTIA32.EFI, through Debian's signed ia32 shim
    if mcopy -n -i "$esp" ::/EFI/BOOT/BOOTIA32.EFI loader32.efi 2>/dev/null; then
      end=$(objdump -p loader32.efi | awk '/^SizeOfImage/ {print $2}')
      objcopy --target=efi-app-ia32 \
        --add-section .sbat=${../secureboot/sbat.csv} \
        --set-section-flags .sbat=contents,alloc,load,readonly,data \
        --change-section-vma .sbat=0x$end \
        loader32.efi loader32-sbat.efi
      ${signStep "loader32-sbat.efi" "grubia32.efi"}
      mcopy -o -i "$esp" grubia32.efi ::/EFI/BOOT/grubia32.efi
      mcopy -o -i "$esp" ${shimIa32}/efi/shimia32.efi ::/EFI/BOOT/BOOTIA32.EFI
      mcopy -o -i "$esp" ${shimIa32}/efi/mmia32.efi ::/EFI/BOOT/mmia32.efi
      rm -f loader32.efi loader32-sbat.efi grubia32.efi
    fi
  done
''
