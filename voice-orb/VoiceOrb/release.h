// The description of a firmware version, as host/release.py writes and signs it. Plain C++.
//
//   voice-orb-update 1
//   build 3
//   path /owner/repository/v0.4.0/voice-orb/VoiceOrb-update.bin
//   size 3001008
//   sha256 <64 hex digits>
//   about One line on what is new
//   sig <base64: ECDSA P-256 over the SHA-256 of all lines above, DER>
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string>

struct Release {
  int build = 0;
  size_t size = 0;
  std::string path, about;
  uint8_t sha[32] = {};
  size_t signedBytes = 0;                       // how much of the text the signature covers
  std::string sig;                              // still in base64

  // What to call it: the tag in the path if that is a name such as v0.4.0.rc-1, else its number.
  std::string name() const {
    size_t a = 0;
    for (int i = 0; i < 2 && a != std::string::npos; i++) a = path.find('/', a + 1);         // it starts with one
    if (a != std::string::npos && path.size() > a + 2 && path[a + 1] == 'v' && path[a + 2] >= '0' && path[a + 2] <= '9')
      return path.substr(a + 1, path.find('/', a + 1) - a - 1);
    return "Version " + std::to_string(build);
  }

  // False unless every part is there exactly once and makes sense. Check the signature after this.
  bool read(const std::string &t) {
    *this = Release();
    if (t.size() > 4096) return false;
    std::string hash;
    size_t at = 0;
    for (int line = 0; at < t.size(); line++) {
      const size_t e = t.find('\n', at);
      if (e == std::string::npos) return false;
      const std::string l = t.substr(at, e - at);
      const size_t s = l.find(' ');
      if (s == std::string::npos) return false;
      const std::string k = l.substr(0, s), v = l.substr(s + 1);
      if (!line) { if (l != "voice-orb-update 1") return false; }
      else if (k == "build" && !build) build = atoi(v.c_str());
      else if (k == "path" && path.empty()) path = v;
      else if (k == "size" && !size) size = strtoul(v.c_str(), nullptr, 10);
      else if (k == "sha256" && hash.empty()) hash = v;
      else if (k == "about" && about.empty()) about = v;
      else if (k == "sig") { sig = v; signedBytes = at; if (e + 1 != t.size()) return false; }
      else return false;
      at = e + 1;
    }
    if (hash.size() != 64) return false;
    for (int i = 0; i < 64; i++) {
      const char c = hash[i];
      const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
      if (d < 0) return false;
      sha[i / 2] = sha[i / 2] << 4 | d;
    }
    for (uint8_t c : path) if (c <= ' ' || c > '~') return false;
    return build > 0 && size > 100000 && size < 16000000 && path.size() > 1 && path[0] == '/' && !sig.empty();
  }
};
