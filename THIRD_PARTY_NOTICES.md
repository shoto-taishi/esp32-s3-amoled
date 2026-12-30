# Third-party notices

The full licence texts are in [`licenses/`](licenses/).

## Fonts, in the Voice Orb source and firmware files

- **Inter**, Copyright (c) 2016 The Inter Project Authors (https://github.com/rsms/inter),
  SIL Open Font License 1.1. Rendered to bitmaps in `voice-orb/VoiceOrb/font.h`.
- **Noto Sans CJK HK**, Copyright 2014-2021 Adobe (http://www.adobe.com/), SIL Open Font
  License 1.1. Rendered to bitmaps in `voice-orb/VoiceOrb/font_han.h`. Noto is a trademark
  of Google Inc.

The rendered font data stays under the SIL Open Font License.

## 3D head, in the Voice Orb source and firmware files

- **ICT-FaceKit**, Copyright (c) 2020 USC Institute for Creative Technologies
  (https://github.com/USC-ICT/ICT-FaceKit), MIT License. The holograms' heads are reshaped from its
  average face and rendered to the pictures in `head_baby.cpp` and `head_gorilla.cpp` in `voice-orb/VoiceOrb/`.

## Libraries in the ready-made `.bin` files

- **arduino-esp32 3.3.11** (https://github.com/espressif/arduino-esp32/tree/3.3.11), LGPL 2.1.
  To use a changed version of it, rebuild from the source here with `host/build.sh` or the
  Arduino IDE, as each README describes.
- **ESP-IDF 5.5** (https://github.com/espressif/esp-idf), Copyright Espressif Systems, Apache
  License 2.0. It includes FreeRTOS (MIT), lwIP, newlib and wpa_supplicant (BSD), Mbed TLS
  (Apache 2.0) and others, listed in `licenses/ESP-IDF-COPYRIGHT.rst`.
- Root certificates from Mozilla's list, Mozilla Public License 2.0.

## Hardware start-up sequences

The display, audio and power chip settings follow the published examples from Waveshare
(https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.8) and drivers from Espressif, both
under the Apache License 2.0.
