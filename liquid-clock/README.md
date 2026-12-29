# Liquid Clock

For the Waveshare ESP32-S3-Touch-AMOLED-1.8. One firmware covers both board
revisions: V1 (SH8601 display, FT3168 touch) and V2 (CO5300, CST820). It tells
them apart by the touch chip's address at start-up.

## Controls

| Do this | What happens |
| --- | --- |
| Tilt or shake | The liquid pours and splashes around the digits |
| Lie it flat | The liquid goes weightless and swirls slowly |
| Drag | Push the liquid |
| Double tap, or press BOOT | Next colour |
| Hold still for 1 s | Set the time. Drag up or down on the top half for hours, the bottom half for minutes. Double tap switches 12/24 h. Hold again to save |

The screen dims after 1 minute without movement. On battery it turns off after
5 minutes, and moving or touching the board wakes it. A red mark at the top
means the battery is at 12% or less.

## Flash the ready-made file

You need a computer and a USB-C data cable. This replaces what is on the board.

1. In desktop Chrome or Edge, open https://espressif.github.io/esptool-js/
2. Under Program, press Connect and pick the board's port.
3. Choose `LiquidClock-merged.bin`, set the flash address to `0x0`, press Program.
4. Unplug the board and plug it in again.

If no port appears, hold BOOT while you plug in the cable.

Command line instead: `pip install esptool`, then
`esptool --chip esp32s3 write-flash 0x0 LiquidClock-merged.bin`

To go back, flash Waveshare's factory image for your revision:
https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.8/tree/main/firmware

## Build it in the Arduino IDE

Open `LiquidClock/LiquidClock.ino` with the esp32 core 3.3.x. No libraries to
install. Tools menu:

- Board: ESP32S3 Dev Module
- Flash Size: 16MB
- Partition Scheme: 16M Flash (3MB APP/9.9MB FATFS)
- PSRAM: OPI PSRAM
- USB CDC On Boot: Enabled

## If something is off

- Liquid falls the wrong way: change `SWAP_AXES`, `SIGN_X` or `SIGN_Y` at the
  top of `LiquidClock.ino`.
- Anything else: open the serial monitor at 115200. It prints the detected
  revision, which chips answered, and the frame rate every 5 seconds.
- Too slow: lower `MAX_PARTICLES` in `liquid.h` or `PRESSURE_STEPS` in `liquid.cpp`.

## Files

- `LiquidClock/liquid.*` simulation, digits, gestures and drawing (plain C++)
- `LiquidClock/board.*` display, touch, motion, clock and power chips
- `host/` desktop tests, emulator build and the build script used here
- `web/` the browser preview
