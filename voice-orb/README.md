# Voice Orb

A talking assistant for the Waveshare ESP32-S3-Touch-AMOLED-1.8 (V1 and V2).
Tap the screen and just talk: it notices when you stop, answers out loud, and
listens again, over one live connection to OpenRouter. Or hold the screen, ask one
question, let go. The words of the answer show on screen.

## Controls

| Do this | What happens |
| --- | --- |
| Tap | Starts a hands-free chat. Tap again to end it |
| Tap while it talks | Stops the answer |
| Hold the screen | Asks one question, for up to 30 seconds. Let go to send. Ends a hands-free chat |
| Hold while it talks | Interrupts it with a new question |
| Swipe up or down | Volume |
| Swipe left | Settings: Wi-Fi, models, voices, clock, history, look, updates, speed |
| Swipe right | History: what you said and what it answered |
| Press PWR briefly | Screen off. Press again for on. The answer to a held question keeps talking, a hands-free chat ends, and touch does nothing while it is off. Then the board sleeps |
| Press BOOT | Starts a new conversation |
| Hold BOOT for 2 seconds | Opens or leaves the setup page |

## Cost and context

Below the clock is what this conversation has cost so far, in US dollars: listening, thinking and
speaking together, as OpenRouter bills them. Below the battery is its context, the number of tokens
(bits of words) that the model read and wrote for the last answer. Both start from zero when you press
BOOT for a new conversation, and at a restart.

- The voice's price is only known a few seconds after it spoke, so the number may still rise a little
  after an answer. A "+" behind it means that OpenRouter would not say what some part cost.
- In a hands-free chat it is OpenRouter's running estimate.
- The orb sends at most the last 20 things said, so the context levels off. In a hands-free chat the
  model remembers the sound as well, and it grows until the chat ends.
- The tests that a list of models makes are not counted. The total for your key is on
  https://openrouter.ai/activity.

## Hands-free chat

The orb is calm and green while it waits for you, and livelier when it hears you.
It cannot hear you while it speaks, because the board has no echo canceller: tap
to cut an answer short. A chat ends by itself after 30 seconds of silence or 15
minutes in all, to save battery and credit, and then shows about what it cost.

The live connection is an early "alpha" service of OpenRouter. If your key may not
use it, or it fails, the board says why and carries on hands-free with the usual
three steps, which answer more slowly. It sets aside $0.50 while a chat is open and
needs about $1 of credit to start.

`openai/gpt-realtime-2.1-mini` costs about 1 to 3 US cents a minute of talking
(December 2026 prices: $10 per million audio tokens in, $20 out). It speaks Cantonese,
Mandarin and English, but its Cantonese accent may be less native than the voice that
hold to talk uses. For that voice hands-free too, choose Standard under Hands-free.

## Settings on the orb

Swipe left, then tap a row to drop its list down. Swipe sideways or tap the title to go
back. Changes are saved at once.

- **Hands-free, Chat, Voice, Voice for Chinese.** Opening a list sends each model a tiny
  test request, and shows those that answered. So it is always the list for your key, its
  privacy rules and the place you are in. The tests cost a small fraction of a cent.
  "Automatic" steps over to another model by itself when one is not available. A model that
  you pick is never swapped: if it is not available, the orb says so, and you pick another.
  (Hands-free then carries on at standard speed.)
- **Clock.** The orb sets it from the internet. Pick your time zone, or "Set by hand". A time
  set by hand stays until you pick a zone again. The clock chip keeps it running while the
  board is off.
- **Look.** The orb, a red camera eye, a pixel fox that naps when nothing happens, or a hologram:
  a baby's head or a gorilla's, that looks at you, blinks and talks. A new look shows at once.
  See `looks.png`.
- **History.** On, off, or "Clear now", which takes a second tap.
- **Updates.** Shows the version, and gets the next one over Wi-Fi: see below.
- **Speed.** What the orb measured about itself since it started: see "Speed".

## Updates over Wi-Fi

Once a day, and when you open Updates, the orb looks in this repository on GitHub for a newer
version. If there is one, the orb says "Update ready". Nothing is installed until you tap "Update
now". That needs 30% battery or a cable, and takes about a minute. Your Wi-Fi, key, models and
history stay.

- **Only genuine versions.** Each version is signed, and the orb refuses a file whose signature or
  checksum is wrong. GitHub is not sent your key.
- **A power cut or lost Wi-Fi does no harm.** The new version goes to a second slot while the old
  one keeps running. A dropped download goes on where it stopped.
- **It goes back by itself.** A new version is on trial until the screen has run, the touch chip
  has answered and it has reached GitHub. If it crashes, hangs, loses power or does not manage that
  within 4 minutes, the orb starts the old version again and says so.

## Speed

Settings, Speed, at the bottom of the list. "(5)" is how many times something was measured; the
number shown is the middle one of the last nine. Answers count from the end of your words, or from
letting go of the screen, to the first sound. The battery rates count from when the cable was last
pulled out, and need a drop of 2% before they show. All of it starts again at a restart.

## History

The last 120 things said are kept on the board, through restarts and updates. They are
stored unencrypted, so anyone who has the board can read them. In a hands-free chat the
live model does not write down your words, so the orb has them written down by the speech to
text model as well, which costs a little extra. With History off it does not.

## Wi-Fi

It knows up to 8 networks and joins whichever is in reach, the strongest first. It looks
again when one drops, and after sleeping.

To choose one yourself, swipe left and tap Wi-Fi. The list shows the networks in reach, how strong
they are, and what went wrong with any that failed. Tap one to join it now and to try it first from
then on; the others you saved still step in when it is out of reach. "Automatic" goes back to the
strongest. A new network needs its password once: the orb then opens its setup page, with the name
filled in, for you to type it on your phone. You can also add and remove networks there.

When it can't connect, the screen says why: a wrong password, no known network in reach, a router
that gave no address, or a network without internet. Tap the screen to open the list. The orb can't
open the log-in page that some hotels and cafes use.

## Battery

The battery percentage is in the upper right corner, with a bolt while it charges.
On USB, a ring around the idle orb shows the charge, with light running along it, and
turns green when full. The line below says how long until it is full, once the
percentage has risen a few times. It tells you when the battery drops to 15% and 5%.

The screen dims after 45 seconds and goes off after 3 minutes on battery or 10 on USB. Then
the screen and the sound chip sleep. On battery the Wi-Fi goes off too and the chip sleeps,
looking four times a second whether you pressed PWR. PWR or BOOT wakes it, and so does a
touch if it fell asleep by itself. The Wi-Fi needs a second or two after that; you can
already talk. After 4 hours asleep on battery it switches off completely: press PWR to start
it. If it ever does not wake, hold PWR until it is off, then press it again. On USB the chip
stays awake, so that you can flash it. If a computer does not see it, hold BOOT while you
plug in the cable. The firmware does not change the board's own charging settings.

## What you need

- A computer with Chrome or Edge and a USB-C data cable, once, to flash the board
- One or more 2.4 GHz Wi-Fi networks
- An OpenRouter key with some credit: https://openrouter.ai/settings/keys.
  Give the key its own credit limit. It is stored unencrypted on the board, so
  anyone who has the board could read it.

## Flash it

This replaces what is on the board, such as the liquid clock.

1. In desktop Chrome or Edge, open https://espressif.github.io/esptool-js/
2. Under Program, press Connect and pick the board's port.
3. Choose `VoiceOrb-merged.bin`, set the flash address to `0x0`, press Program.
4. Unplug the board and plug it in again.

If no port appears, hold BOOT while you plug in the cable. Command line instead:
`esptool --chip esp32s3 write-flash 0x0 VoiceOrb-merged.bin`

**From an older Voice Orb** (one without "Updates" in its settings), once, with a cable:

`esptool --chip esp32s3 write-flash 0x8000 partitions.bin 0xe000 boot_app0.bin 0x10000 VoiceOrb-update.bin`

After that, updates come over Wi-Fi. The same command also repairs an orb that no longer starts.
Always write all three files: after a wireless update the orb may be running from its second slot,
and `boot_app0.bin` points it back to the first.

Your Wi-Fi, key and models stay through restarts and updates. The board keeps a
second copy that even flashing the full file leaves alone. Only erasing the whole
flash (`erase-flash`, or Erase Flash on the web page) removes them, or "Erase my
settings" on the setup page. Use that before you give the board away.

## Set it up

1. Scan the code on the board's screen with your phone's camera and join.
   The setup network keeps the same password, so your phone can remember it.
2. A page opens. If not, scan the second code or open http://192.168.4.1
3. Fill in your Wi-Fi, its password and the OpenRouter key, then save.
   More networks go under "Add more Wi-Fi networks".
4. When the screen says "Tap to chat", it is ready.

## Models

Pick them on the orb, or type any other on the setup page, under "Models and personality".

| Job | Default |
| --- | --- |
| Hands-free | `openai/gpt-realtime-2.1-mini`, voice `marin` |
| Speech to text | `qwen/qwen3-asr-1.7b`; ElevenLabs Scribe or Whisper steps in |
| Chat | `google/gemini-3.5-flash-lite`; Qwen3 Next or DeepSeek steps in |
| Voice | `google/gemini-3.8-flash-lite-tts`, voice `Kore`; Kokoro steps in |
| Voice for Chinese text | the same; Eleven v4 Turbo steps in |

It answers in the language you speak. Cantonese is answered in spoken Cantonese
and Chinese text always uses the voice for Chinese, whatever the main voice is.

Any OpenRouter chat model works. Fast ones feel best. A voice model must be able
to send PCM sound, and has its own voice names. OpenAI's `gpt-4o-mini-tts` is
not the default because OpenAI switches it off on 6 January 2027.

## If something is off

- The screen shows errors in words, such as a wrong key or no credit.
- No sound: swipe up on the screen. It beeps when you let go. If you hear no beep at full volume,
  suspect the speaker or its connection.
- It does not hear you: raise the mic gain, `w(0x16, 0x03)` in `audio.cpp` (up to `0x07`).
- The voice sounds too slow or too fast: that model does not use 24 kHz. Pick another.
- The screen shows Latin letters, about 11,000 Chinese characters (traditional,
  simplified and written Cantonese) and Japanese kana. Other scripts are spoken only.
- "Standard speed" during a hands-free chat: the live connection was refused. The reason
  shows for a few seconds at the start of the chat. It tries again after 10 minutes.
- It stays in listening, or answers nobody, in a noisy place: fans, taps and clatter should not do
  that, but it cannot tell a television or other people from you. Use hold to talk there.
- Anything else: the serial monitor at 115200 prints how long each step took.

## Build it in the Arduino IDE

Open `VoiceOrb/VoiceOrb.ino` with the esp32 core 3.3.x. No libraries to install.
Board ESP32S3 Dev Module, Flash Size 16MB, Partition Scheme 16M Flash (3MB
APP/9.9MB FATFS), PSRAM OPI PSRAM, USB CDC On Boot Enabled. The IDE takes the real layout, two
slots of 6 MB, from `partitions.csv` next to the sketch.

## Publish a wireless update

1. In `VoiceOrb/version.h`, set `ORB_NAME`, which people see, and raise `ORB_BUILD`, which orbs
   compare. A version that still has to prove itself on a real orb is `v0.4.0.rc-1`, the next try
   `v0.4.0.rc-2`, and the one that works `v0.4.0`. Each of them gets a higher `ORB_BUILD`. Build it.
2. `host/release.py sign KEY.pem app.bin "What is new"` writes `VoiceOrb-update.bin` and the signed
   `VoiceOrb-update.txt`.
3. Commit both, push a tag with exactly the name of the version, then push `main`. Orbs read the
   `.txt` on `main`, which points to the `.bin` at the tag. GitHub may take 5 minutes to show it.
4. Add a GitHub release on that tag with the `.bin` files, marked as a pre-release if it is an `rc`.

The signing key is not in this repository, and must never be. To run your own updates, make your
own key with `host/release.py new-key`, change the address in `update.cpp`, and flash once by cable.

## Files

- `VoiceOrb/` the firmware. `http`, `ws`, `live`, `openrouter`, `speech`, `picker`, `diary` and `ui` are plain C++
- `faces` draws the red eye, the pixel pet and the hologram. To add a look, see `Face` in `ui.h` and the last list in `picker.cpp`
- `host/test.cpp` tests those against `host/mock.js`, a stand-in for OpenRouter
- `usage.h` adds up the cost and the context
- `host/release.py` signs a version for wireless updates; `update`, `release.h` and `perf.h` are the orb's side
- `host/build.sh` builds without the IDE, and `QEMU=1` builds for the emulator
- `head_baby` and `head_gorilla` hold the pictures of the holograms: computer-made heads that show nobody, shaped from the
  average face of ICT-FaceKit (MIT licence, `head_LICENSE.txt`) and rendered by `host/hologram/`
- The fonts are Inter and Noto Sans CJK HK, both under the SIL Open Font License
  1.1. `host/makefont.py` and `host/makehan.py` render them. The audio chip and
  display start-up follow Espressif's and Waveshare's published drivers.
