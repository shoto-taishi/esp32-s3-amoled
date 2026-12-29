# ESP32-S3 AMOLED firmware

Two firmwares for the Waveshare ESP32-S3-Touch-AMOLED-1.8 (V1 and V2).

- [`voice-orb/`](voice-orb/README.md): the main one, a voice chatbot that uses OpenRouter
- [`liquid-clock/`](liquid-clock/README.md): an earlier one, a tilting liquid clock

Each folder has its source, desktop tests, a README with flashing and build steps,
and a ready-made `.bin` file. Only one firmware fits on the board at a time.

## Keep out of this repository

Wi-Fi passwords and the OpenRouter key are entered on the board's setup page and are
not in the source. A full backup of the board's flash contains them and the chat history, so never commit
one. `.gitignore` blocks every `.bin` except the three firmware files built here.

## Third-party parts

Fonts and libraries keep their own licences: see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
