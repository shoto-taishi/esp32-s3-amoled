// What was said, kept in flash. Plain C++.
//
// Entries are added one after another through a ring of 4 KB sectors, so that each part of the
// flash is rewritten rarely, and a power cut can cost no more than the entry being written.
#pragma once
#include <functional>
#include <stdint.h>
#include <string.h>
#include <string>
#include <vector>

#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
// Keeps the texts out of the small internal memory, which the network needs.
template <class T> struct Outside {
  using value_type = T;
  Outside() = default;
  template <class U> Outside(const Outside<U> &) {}
  T *allocate(size_t n) { return (T *)heap_caps_malloc(n * sizeof(T), MALLOC_CAP_SPIRAM); }
  void deallocate(T *p, size_t) { heap_caps_free(p); }
  template <class U> bool operator==(const Outside<U> &) const { return true; }
  template <class U> bool operator!=(const Outside<U> &) const { return false; }
};
#else
template <class T> using Outside = std::allocator<T>;
#endif

class Diary {
 public:
  using Text = std::basic_string<char, std::char_traits<char>, Outside<char>>;
  static constexpr size_t SECTOR = 4096, SECTORS = 32, BYTES = SECTOR * SECTORS, LONGEST = 1500, KEPT = 120;
  struct Flash {
    std::function<bool(size_t at, void *to, size_t n)> read;
    std::function<bool(size_t at, const void *from, size_t n)> write;
    std::function<bool(size_t at, size_t n)> erase;
  };
  struct Entry { uint32_t id, at; bool orb; Text text; };       // at: UTC, 0 if unknown

  std::vector<Entry> load(const Flash &f) {     // oldest first
    std::vector<Entry> out;
    std::vector<std::pair<uint32_t, size_t>> order;
    for (size_t i = 0; i < SECTORS; i++) {
      uint32_t h[2];
      if (f.read(i * SECTOR, h, sizeof h) && h[0] == MAGIC && h[1] != 0xFFFFFFFF) {
        size_t k = order.size();
        order.push_back({h[1], i});
        while (k && order[k - 1].first > order[k].first) { std::swap(order[k - 1], order[k]); k--; }
      }
    }
    sector_ = SECTORS - 1; end_ = SECTOR; seq_ = 0;
    std::string page(SECTOR, 0);
    for (auto &o : order) {
      if (!f.read(o.second * SECTOR, &page[0], SECTOR)) continue;
      size_t p = 8;
      while (p + sizeof(Head) <= SECTOR) {
        Head h;
        memcpy(&h, &page[p], sizeof h);
        if (h.mark != MARK || h.size > LONGEST || p + sizeof h + h.size > SECTOR || h.sum != sum(h, &page[p + sizeof h])) break;
        out.push_back({nextId(), h.at, h.orb != 0, Text(&page[p + sizeof h], h.size)});
        p += step(h.size);
      }
      sector_ = o.second; seq_ = o.first; end_ = p;
      for (size_t i = p; i < SECTOR; i++) if ((uint8_t)page[i] != 0xFF) { end_ = SECTOR; break; }    // a write was cut off
    }
    if (out.size() > KEPT) out.erase(out.begin(), out.end() - KEPT);
    return out;
  }

  bool write(const Flash &f, const Entry &e) {
    Head h = {MARK, (uint8_t)e.orb, (uint16_t)e.text.size(), e.at, 0};
    if (e.text.size() > LONGEST) return false;
    h.sum = sum(h, e.text.data());
    if (end_ + step(h.size) > SECTOR) {
      sector_ = (sector_ + 1) % SECTORS;
      const uint32_t top[2] = {MAGIC, ++seq_};
      if (!f.erase(sector_ * SECTOR, SECTOR) || !f.write(sector_ * SECTOR, top, sizeof top)) { end_ = SECTOR; return false; }
      end_ = 8;
    }
    std::string b((const char *)&h, sizeof h);
    b.append(e.text.data(), e.text.size());
    b.resize(step(h.size), '\0');
    const size_t at = sector_ * SECTOR + end_;
    end_ += b.size();
    return f.write(at, b.data(), b.size());
  }

  bool clear(const Flash &f) { sector_ = SECTORS - 1; end_ = SECTOR; seq_ = 0; return f.erase(0, BYTES); }
  uint32_t nextId() { return ++id_; }

  static Text fit(const std::string &t) {       // cuts between characters
    if (t.size() <= LONGEST) return Text(t.data(), t.size());
    size_t n = LONGEST - 3;
    while (n && ((uint8_t)t[n] & 0xC0) == 0x80) n--;
    return Text(t.data(), n) + "...";
  }

 private:
  static constexpr uint32_t MAGIC = 0x31494456;             // "VDI1"
  static constexpr uint8_t MARK = 0x5A;
  struct Head { uint8_t mark, orb; uint16_t size; uint32_t at, sum; };
  static size_t step(size_t n) { return (sizeof(Head) + n + 3) & ~(size_t)3; }
  static uint32_t sum(const Head &h, const char *d) {
    uint32_t s = 2166136261u;
    auto mix = [&](uint8_t c) { s = (s ^ c) * 16777619u; };
    mix(h.orb); mix(h.size); mix(h.size >> 8);
    for (int i = 0; i < 4; i++) mix(h.at >> 8 * i);
    for (size_t i = 0; i < h.size; i++) mix(d[i]);
    return s;
  }
  size_t sector_ = SECTORS - 1, end_ = SECTOR;
  uint32_t seq_ = 0, id_ = 0;
};
