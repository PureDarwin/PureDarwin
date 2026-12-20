# mbr-legacy.sh - the legacy BIOS loader's stages in the MBR and the gap before the ESP
# shellcheck shell=bash

stage=$PD_LEGACY_BOOT/usr/standalone/i386
stage2_sectors=$((($(stat -c %s "$stage/stage2.bin") + 511) / 512))
payload_sectors=$((($(stat -c %s "$stage/payload.bin") + 511) / 512))
test $((34 + stage2_sectors + payload_sectors)) -le 2048

# Preserve sgdisk's protective partition entry and signature at bytes
# 446-511. The remaining loader stages fit between the GPT array and ESP.
dd if="$stage/stage1.bin" of=$img \
  bs=1 count=446 conv=notrunc status=none
dd if="$stage/stage2.bin" of=$img \
  bs=512 seek=34 conv=notrunc status=none
dd if="$stage/payload.bin" of=$img \
  bs=512 seek=$((34 + stage2_sectors)) conv=notrunc status=none
