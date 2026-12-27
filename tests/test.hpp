// A few lines instead of a test library, and a builder that writes ITCH messages.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include "itch.hpp"

inline int failures = 0;
#define CHECK(condition) \
  do { if (!(condition)) { std::printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition); ++failures; } } while (0)

// The statement must throw this type, with this text inside the message.
#define CHECK_THROWS(type, words, statement)                                                                  \
  do {                                                                                                        \
    std::string got = "nothing";                                                                              \
    try { statement; } catch (const type& e) { got = e.what(); }                                              \
    if (got.find(words) == std::string::npos) {                                                               \
      std::printf("%s:%d: expected '%s', got '%s'\n", __FILE__, __LINE__, std::string(words).c_str(), got.c_str()); ++failures;    \
    }                                                                                                         \
  } while (0)

inline int report(const char* name) {
  std::printf("%-14s %s\n", name, failures ? "FAILED" : "ok");
  return failures != 0;
}

using Bytes = std::vector<uint8_t>;

// Writes fields one after another in the order of the specification. It knows no offsets, so it also checks those.
struct Message {
  Bytes bytes;
  Message(char type, uint16_t stock, uint64_t time, uint16_t tracking = 7) { text(type).num(stock, 2).num(tracking, 2).num(time, 6); }
  Message& num(uint64_t value, int size) {
    for (int i = size - 1; i >= 0; --i) bytes.push_back(uint8_t(value >> (8 * i)));
    return *this;
  }
  Message& text(char c) { bytes.push_back(uint8_t(c)); return *this; }
  Message& text(std::string s, size_t size) {
    s.resize(size, ' ');
    bytes.insert(bytes.end(), s.begin(), s.end());
    return *this;
  }
};

inline Bytes add(uint16_t stock, uint64_t ref, char side, uint32_t shares, uint32_t price, uint64_t time = 0,
                 const std::string& symbol = "TEST") {
  return Message('A', stock, time).num(ref, 8).text(side).num(shares, 4).text(symbol, 8).num(price, 4).bytes;
}
inline Bytes add_named(uint16_t stock, uint64_t ref, char side, uint32_t shares, uint32_t price) {
  return Message('F', stock, 0).num(ref, 8).text(side).num(shares, 4).text("TEST", 8).num(price, 4).text("NSDQ", 4).bytes;
}
inline Bytes execute(uint16_t stock, uint64_t ref, uint32_t shares, uint64_t match = 1, uint64_t time = 0) {
  return Message('E', stock, time).num(ref, 8).num(shares, 4).num(match, 8).bytes;
}
inline Bytes execute_at(uint16_t stock, uint64_t ref, uint32_t shares, uint32_t price, char printable = 'Y',
                        uint64_t match = 1, uint64_t time = 0) {
  return Message('C', stock, time).num(ref, 8).num(shares, 4).num(match, 8).text(printable).num(price, 4).bytes;
}
inline Bytes cancel(uint16_t stock, uint64_t ref, uint32_t shares, uint64_t time = 0) {
  return Message('X', stock, time).num(ref, 8).num(shares, 4).bytes;
}
inline Bytes erase(uint16_t stock, uint64_t ref, uint64_t time = 0) { return Message('D', stock, time).num(ref, 8).bytes; }
inline Bytes replace(uint16_t stock, uint64_t old_ref, uint64_t new_ref, uint32_t shares, uint32_t price, uint64_t time = 0) {
  return Message('U', stock, time).num(old_ref, 8).num(new_ref, 8).num(shares, 4).num(price, 4).bytes;
}
inline Bytes trade(uint16_t stock, uint32_t shares, uint32_t price, uint64_t match, uint64_t time = 0) {
  return Message('P', stock, time).num(0, 8).text('B').num(shares, 4).text("TEST", 8).num(price, 4).num(match, 8).bytes;
}
inline Bytes cross(uint16_t stock, uint64_t shares, uint32_t price, uint64_t match, char type = 'C', uint64_t time = 0) {
  return Message('Q', stock, time).num(shares, 8).text("TEST", 8).num(price, 4).num(match, 8).text(type).bytes;
}
inline Bytes broken(uint16_t stock, uint64_t match, uint64_t time = 0) { return Message('B', stock, time).num(match, 8).bytes; }
inline Bytes event(char code, uint64_t time = 0) { return Message('S', 0, time).text(code).bytes; }
inline Bytes state(uint16_t stock, char value, uint64_t time = 0) {
  return Message('H', stock, time).text("TEST", 8).text(value).text(' ').text("", 4).bytes;
}
inline Bytes directory(uint16_t stock, const std::string& symbol = "TEST", uint64_t time = 0, char live = 'P') {
  return Message('R', stock, time).text(symbol, 8).text('Q').text('N').num(100, 4).text('N').text('C').text("Z", 2)
      .text(live).text('N').text('N').text('1').text('N').num(0, 4).text('N').bytes;
}

// Puts the 2-byte length in front of every message, as in the files.
inline Bytes frame(const std::vector<Bytes>& messages) {
  Bytes out;
  for (const Bytes& m : messages) {
    out.push_back(uint8_t(m.size() >> 8));
    out.push_back(uint8_t(m.size()));
    out.insert(out.end(), m.begin(), m.end());
  }
  return out;
}

inline std::string save(const std::string& name, const Bytes& bytes) {
  const char* dir = std::getenv("TEST_DIR");
  std::string path = std::string(dir ? dir : ".") + "/" + name;
  std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
  return path;
}
inline std::string save_gz(const std::string& name, const Bytes& bytes) {
  std::string path = save(name, {});
  gzFile f = gzopen(path.c_str(), "wb1");
  gzwrite(f, bytes.data(), unsigned(bytes.size()));
  gzclose(f);
  return path;
}
inline Bytes load(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return Bytes(std::istreambuf_iterator<char>(f), {});
}
