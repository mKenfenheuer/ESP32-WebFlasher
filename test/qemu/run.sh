#!/bin/bash
# Runs src/EspLoader.cpp on this computer against a chip emulated by
# Espressif's QEMU fork, started in download mode. Checks connect, chip
# detection, flash writes, MD5 verification and the resulting flash image.
#
# usage: QEMU_DIR=/path/to/qemu test/qemu/run.sh <machine> [strap]
#   machine: esp32 esp32s3 esp32c3 esp32c5 esp32c6 esp32h2 ...
#   QEMU_DIR: extracted release from https://github.com/espressif/qemu/releases
#             (needs bin/qemu-system-xtensa and/or bin/qemu-system-riscv32)
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$HERE/../../src
: "${QEMU_DIR:?set QEMU_DIR to the extracted Espressif QEMU folder}"
M=${1:?machine, e.g. esp32c3}
PORT=${PORT:-5555}

case $M in
  esp32) BIN=$QEMU_DIR/bin/qemu-system-xtensa; STRAP=${2:-0x0f}
         # The emulated ESP32 ROM stops answering after CHANGE_BAUDRATE
         # (esptool stalls there too), so keep 115200 for this machine.
         export NOBAUD=1 ;;
  esp32s3) BIN=$QEMU_DIR/bin/qemu-system-xtensa; STRAP=${2:-0x00} ;;
  *) BIN=$QEMU_DIR/bin/qemu-system-riscv32; STRAP=${2:-0x02} ;;
esac

OUT=$(mktemp -d)
trap 'rm -rf "$OUT"' EXIT
c++ -std=c++17 -Wall -Wextra -Wno-unused-parameter -I"$HERE/mock" -I"$SRC" \
  "$HERE/loader_test.cpp" "$SRC/EspLoader.cpp" -o "$OUT/loader_test" || exit 1

python3 -c "open('$OUT/flash.bin','wb').write(b'\xff'*4*1024*1024)"
"$BIN" -nographic -machine "$M" -drive file="$OUT/flash.bin",if=mtd,format=raw \
  -global driver=$M.gpio,property=strap_mode,value=$STRAP \
  -serial tcp::$PORT,server,nowait -monitor none > "$OUT/qemu.log" 2>&1 &
QPID=$!
sleep 2
perl -e 'alarm shift; exec @ARGV' 120 "$OUT/loader_test" "$PORT" "$OUT"
RC=$?
kill $QPID 2>/dev/null; wait $QPID 2>/dev/null

python3 - "$OUT" <<'PY' || RC=1
import glob, os, sys
d = sys.argv[1]
flash = open(f"{d}/flash.bin", "rb").read()
ok = True
for p in sorted(glob.glob(f"{d}/img_*.bin")):
    off = int(os.path.basename(p)[4:-4], 16)
    img = open(p, "rb").read()
    same = flash[off:off + len(img)] == img
    end = (off + len(img) + 0x3FF) & ~0x3FF
    pad = all(b == 0xFF for b in flash[off + len(img):end])
    print(f"  emulated flash @0x{off:05x}: {'identical' if same else 'DIFFERENT'}, padding {'ok' if pad else 'BAD'}")
    ok &= same and pad
sys.exit(0 if ok else 1)
PY
[ $RC -eq 0 ] && echo "PASS ($M)" || echo "FAIL ($M)"
exit $RC
