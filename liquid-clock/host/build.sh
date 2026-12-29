#!/bin/bash
# Builds LiquidClock with the arduino-esp32 3.3.11 core, without the Arduino IDE.
# TC must hold core/ gcc/ libs/ from the official Espressif GitHub releases.
set -e
TC=${TC:-/tmp/tc}; OUT=${OUT:-/tmp/fw}; HERE=$(cd "$(dirname "$0")/.." && pwd)
CORE=$TC/core/esp32-core-3.3.11; SDK=$TC/libs/esp32s3-libs; BIN=$TC/gcc/xtensa-esp-elf/bin/xtensa-esp32s3-elf
[ -x $BIN-g++ ] || BIN=$TC/gcc/xtensa-esp-elf/bin/xtensa-esp-elf
MEM=qio_opi; mkdir -p $OUT/o
DEF="-DF_CPU=240000000L -DARDUINO=10819 -DARDUINO_ESP32S3_DEV -DARDUINO_ARCH_ESP32 -DARDUINO_BOARD=\"ESP32S3_DEV\" -DARDUINO_VARIANT=\"esp32s3\" -DARDUINO_PARTITION_app3M_fat9M_16MB -DARDUINO_HOST_OS=\"linux\" -DARDUINO_FQBN=\"esp32:esp32:esp32s3\" -DESP32=ESP32 -DCORE_DEBUG_LEVEL=0 -DARDUINO_RUNNING_CORE=1 -DARDUINO_EVENT_RUNNING_CORE=1 -DBOARD_HAS_PSRAM -DARDUINO_USB_MODE=1 -DARDUINO_USB_CDC_ON_BOOT=${CDC:-1} -DARDUINO_USB_MSC_ON_BOOT=0 -DARDUINO_USB_DFU_ON_BOOT=0"
[ -z "$QEMU" ] || DEF="$DEF -DLIQUID_PROFILE"
INC="-iprefix $SDK/include/ @$SDK/flags/includes -I$SDK/$MEM/include -I$CORE/cores/esp32 -I$CORE/variants/esp32s3 -I$CORE/libraries/Wire/src -I$CORE/libraries/Preferences/src"
CC="$BIN-gcc -c @$SDK/flags/c_flags -Os @$SDK/flags/defines $DEF $INC"
CXX="$BIN-g++ -c @$SDK/flags/cpp_flags -Os @$SDK/flags/defines $DEF $INC"
ASM="$BIN-gcc -c -x assembler-with-cpp @$SDK/flags/S_flags -Os @$SDK/flags/defines $DEF $INC"
one() { f=$1; o=$OUT/o/$(echo ${f#$CORE/} | tr '/ ' '__').o; [ $o -nt $f ] && return 0
  case $f in *.c) $CC $f -o $o;; *.S) $ASM $f -o $o;; *) $CXX $f -o $o;; esac; }
export -f one; export CC CXX ASM OUT CORE
{ find $CORE/cores/esp32 -name '*.c' -o -name '*.cpp' -o -name '*.S'; ls $CORE/libraries/Wire/src/*.cpp $CORE/libraries/Preferences/src/*.cpp $CORE/variants/esp32s3/*.cpp 2>/dev/null; } | xargs -P 4 -I{} bash -ec 'one {}'
rm -f $OUT/o/app_*; for f in liquid board; do $CXX -Wall -Wextra $HERE/LiquidClock/$f.cpp -o $OUT/o/app_$f.o; done
$CXX -Wall -Wextra -x c++ -include Arduino.h -I$HERE/LiquidClock $HERE/LiquidClock/LiquidClock.ino -o $OUT/o/app_ino.o
EXTRA=; if [ -n "$QEMU" ]; then $CC -w $HERE/host/qemu_shim.c -o $OUT/o/app_shim.o; for w in adc_hal_self_calibration spi_device_polling_transmit spi_device_queue_trans spi_device_get_trans_result; do EXTRA="$EXTRA -Wl,--wrap=$w"; done; fi
$BIN-g++ $EXTRA -Wl,--Map=$OUT/LiquidClock.map -L$SDK/lib -L$SDK/ld -L$SDK/$MEM -Wl,--wrap=esp_panic_handler @$SDK/flags/ld_flags @$SDK/flags/ld_scripts -Wl,--start-group $OUT/o/*.o @$SDK/flags/ld_libs -Wl,--end-group -Wl,-EL -o $OUT/LiquidClock.elf
$BIN-size $OUT/LiquidClock.elf
P="python3 -m esptool --chip esp32s3"
$P elf2image --flash-mode dio --flash-freq 80m --flash-size 16MB --elf-sha256-offset 0xb0 -o $OUT/app.bin $OUT/LiquidClock.elf >/dev/null
$P elf2image --flash-mode dio --flash-freq 80m --flash-size 16MB -o $OUT/bootloader.bin $SDK/bin/bootloader_qio_80m.elf >/dev/null
python3 $CORE/tools/gen_esp32part.py -q $CORE/tools/partitions/app3M_fat9M_16MB.csv $OUT/partitions.bin
$P merge-bin -o $OUT/LiquidClock-merged.bin --flash-mode dio --flash-freq 80m --flash-size 16MB 0x0 $OUT/bootloader.bin 0x8000 $OUT/partitions.bin 0xe000 $CORE/tools/partitions/boot_app0.bin 0x10000 $OUT/app.bin
ls -l $OUT/*.bin
