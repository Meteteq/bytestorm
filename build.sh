#!/usr/bin/env bash
# Build everything: program table, firmware, USB image and the web flasher.
# Needs: pip install platformio esptool
set -euo pipefail
cd "$(dirname "$0")"
python3 tools/gen_programs.py
pio run
B=.pio/build/cardputer-adv
BOOT_APP0=$(find "${PLATFORMIO_CORE_DIR:-$HOME/.platformio}/packages" -name boot_app0.bin | head -n 1)
mkdir -p firmware
cp "$B/firmware.bin" firmware/Bytestorm-ADV.bin
esptool --chip esp32s3 merge-bin -o firmware/bytestorm-adv-merged.bin \
  0x0 "$B/bootloader.bin" 0x8000 "$B/partitions.bin" 0xe000 "$BOOT_APP0" 0x10000 "$B/firmware.bin"
(cd firmware && sha256sum ./*.bin > SHA256SUMS.txt)
python3 tools/build_web.py
