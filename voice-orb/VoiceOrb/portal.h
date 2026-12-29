// Setup from a phone: the board opens its own Wi-Fi and serves one page.
#pragma once
#include "diary.h"
#include "openrouter.h"
#include "ui.h"

namespace portal {

bool load(Settings &s);                         // false if Wi-Fi or the key is missing
Diary::Flash diaryFlash();         // where the history is kept
bool store(const Settings &s);
void forget();
void begin(const Settings &now);
void show(ui::View &v);                         // the code to scan, for the current step
void loop();                                    // restarts the board once settings are saved

}  // namespace portal
