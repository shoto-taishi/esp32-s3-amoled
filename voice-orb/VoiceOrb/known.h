// The Wi-Fi networks the board knows besides the main one. Plain C++.
#pragma once
#include <string>
#include <utility>
#include <vector>

struct Net { std::string ssid, pass; };

// Kept in one setting as "name <tab> password <newline>", newest first.
inline std::vector<Net> unpackNets(const std::string &s) {
  std::vector<Net> o;
  for (size_t a = 0; a < s.size();) {
    size_t e = s.find('\n', a), t = s.find('\t', a);
    if (e == std::string::npos) e = s.size();
    if (t != std::string::npos && t < e && t > a) o.push_back({s.substr(a, t - a), s.substr(t + 1, e - t - 1)});
    a = e + 1;
  }
  return o;
}
inline std::string packNets(const std::vector<Net> &nets) {
  constexpr size_t MOST = 7;
  std::string o;
  for (size_t i = 0; i < nets.size() && i < MOST; i++) o += nets[i].ssid + "\t" + nets[i].pass + "\n";
  return o;
}

// Makes `ssid` the main network and keeps the one it replaces. An empty password means the
// saved one, if this network is known.
inline void switchNet(std::string &ssid, std::string &pass, std::string &others, const std::string &to, const std::string &toPass) {
  if (to == ssid) { if (!toPass.empty()) pass = toPass; return; }
  std::vector<Net> all = unpackNets(others), left;
  std::string found;
  if (!ssid.empty()) left.push_back({ssid, pass});
  for (auto &n : all) if (n.ssid == to) found = n.pass; else if (n.ssid != ssid) left.push_back(n);
  ssid = to;
  pass = toPass.empty() ? found : toPass;
  others = packNets(left);
}

// Adds a network, or gives a known one a new password, and leaves the main one the main one.
inline void addNet(const std::string &ssid, std::string &pass, std::string &others, const std::string &add, const std::string &addPass) {
  if (add.empty()) return;
  if (add == ssid) { if (!addPass.empty()) pass = addPass; return; }
  std::vector<Net> all = unpackNets(others);
  for (auto &n : all) if (n.ssid == add) { if (!addPass.empty()) n.pass = addPass; others = packNets(all); return; }
  all.insert(all.begin(), Net{add, addPass});
  others = packNets(all);
}

// In which order to try them: those in sight, strongest first, then the others, which may be hidden.
inline std::vector<Net> bestFirst(const std::vector<Net> &known, const std::vector<std::pair<std::string, int>> &seen) {
  std::vector<std::pair<int, size_t>> rank;
  for (size_t i = 0; i < known.size(); i++) {
    int best = -1000;
    for (auto &s : seen) if (s.first == known[i].ssid && s.second > best) best = s.second;
    rank.push_back({best, i});
  }
  std::vector<Net> o;
  while (!rank.empty()) {
    size_t b = 0;
    for (size_t i = 1; i < rank.size(); i++) if (rank[i].first > rank[b].first) b = i;
    o.push_back(known[rank[b].second]);
    rank.erase(rank.begin() + b);
  }
  return o;
}
