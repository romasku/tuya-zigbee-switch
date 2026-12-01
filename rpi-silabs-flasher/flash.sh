#!/bin/bash
# Pi3 Silabs flasher: backup, erase, flash bootloader + app
# usage: ./flash.sh <app.s37> [bootloader.s37]
set -e
APP=${1:?usage: ./flash.sh app.s37 [bootloader.s37]}
BOOT=${2:-efr32mg21_bootloader_generic.s37}

to_hex() { # $1 in.s37 -> prints out.hex
  local in=$1 out=$2
  if command -v srec_cat >/dev/null; then
    srec_cat "$in" -o "$out" -Intel
  else
    arm-none-eabi-objcopy -I srec -O ihex "$in" "$out"
  fi
}

to_hex "$APP" /tmp/app.hex
if [ -f "$BOOT" ]; then to_hex "$BOOT" /tmp/boot.hex; fi

echo "== backup 1MB to backup.bin =="
sudo openocd -f openocd.cfg -c "init; reset halt; flash read_bank 0 backup.bin 0 0x100000; reset run; shutdown" || true

echo "== erase + flash =="
if [ -f /tmp/boot.hex ]; then
  sudo openocd -f openocd.cfg -c "init; reset halt; flash write_image erase /tmp/boot.hex; reset halt; flash write_image /tmp/app.hex; verify_image /tmp/app.hex; reset run; shutdown"
else
  sudo openocd -f openocd.cfg -c "init; reset halt; flash write_image erase /tmp/app.hex; verify_image /tmp/app.hex; reset run; shutdown"
fi
echo OK - power-cycle, LED should blink for pairing
