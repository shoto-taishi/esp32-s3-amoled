// Wireless updates: looks in the project's repository on GitHub for a newer version, checks who
// signed it, writes it to the slot that is not in use, and goes back if it does not work.
#pragma once
#include <string>

#include "http.h"

namespace update {

enum class State { Unknown, Checking, None, Ready, Loading, Restarting, Failed };
struct Info { State state = State::Unknown; int build = 0; std::string name, about, trouble; float progress = 0; bool failedBefore = false; };
Info info();                                    // from any task

void begin();                                   // first thing in setup()
bool onTrial();                                 // a new version has not shown yet that it works
void prove();                                   // it does: keep it. Call it once everything important has worked
std::string news();                             // what to tell the user after a restart, once

bool check();                                   // asks GitHub; true if it answered properly
void install(const std::function<void()> &beforeRestart);       // downloads what check() found; restarts if all is well

}  // namespace update
