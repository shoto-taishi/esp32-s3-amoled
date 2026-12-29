// Microphone and speaker through the ES8311, both at 24 kHz.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>

#include "http.h"

namespace audio {

constexpr size_t MAX_SAMPLES = 16000 * 30;      // longest question: 30 s at 16 kHz

bool begin();                                   // after board::begin(); false if the codec is missing
float micLevel();                               // 0..1

// With `wait`, it keeps listening until somebody has spoken and stopped: see ear().
void startRecording(bool wait = false);
enum class Ear { Waiting, Talking, Done };
Ear ear();
uint32_t lastVoice();                           // when somebody was last heard speaking, in millis()
const int16_t *stopRecording(size_t &samples);  // 16 kHz mono; stays valid for one more recording
size_t recorded();

// The mic as a stream at 24 kHz, for a live conversation. Turning it on forgets older sound.
void stream(bool on);
size_t streamed(int16_t *pcm, size_t n);        // copies up to n samples out
bool sounding();                                // the speaker is on, or was a moment ago

// Playback belongs to a turn. Sound for an older turn is thrown away.
void newTurn(uint32_t turn);                    // silences whatever was playing
bool play(uint32_t turn, const int16_t *pcm, size_t n, const Cancel &c);   // waits while the buffer is full
void mark(uint32_t turn, const std::string &caption);   // the next samples say this
using Captions = std::vector<std::pair<uint32_t, std::string>>;    // from which sample on, and what it says
void script(uint32_t turn, const Captions &c);  // replaces the captions still to come
uint32_t playedMs();
void finish(uint32_t turn);                     // no more samples will come
enum class State { Quiet, Playing, Finished };
State state(std::string &caption, float &level);
void setVolume(int percent);
void tick();                                    // a short beep at the current volume

// Plays a chime, and with `listen` checks through the mic that it could be heard.
// Call after begin() and before start(). The levels are the tone in the mic, 0..32767.
struct Heard { bool ok; int with, without; };    // amplifier on, and off
Heard chime(bool listen);
void rest(bool on);                             // powers the codec and the sound bus down, or up again
void start();                                   // from here on the tasks own the sound

}  // namespace audio
