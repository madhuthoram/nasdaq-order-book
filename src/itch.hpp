// Reads Nasdaq TotalView-ITCH 5.0 files.
//
// A file is a list of messages. Each one is a 2-byte length followed by that many bytes, and the
// first byte is its type. All numbers are big-endian. Prices have 4 decimals: 1234500 is $123.45.
// Layouts come from "Nasdaq TotalView-ITCH 5.0", nasdaqtrader.com.
#pragma once
#include <zlib.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace itch {

struct FormatError : std::runtime_error {
  using runtime_error::runtime_error;
};

// ---------------------------------------------------------------- messages

template <int N>
struct Text {  // letters, padded with spaces on the right
  char c[N];
  std::string str() const {
    int n = N;
    while (n > 0 && c[n - 1] == ' ') --n;
    return std::string(c, size_t(n));
  }
};

struct Header {
  uint16_t stock;  // "stock locate": a small number that stands for the symbol all day
  uint16_t tracking;
  uint64_t time;  // nanoseconds since midnight, New York
};

struct SystemEvent : Header { char event; };
struct Directory : Header {
  Text<8> symbol; char market, financial_status; uint32_t round_lot; char round_lots_only, issue_class;
  Text<2> issue_subtype; char authenticity, short_sale_threshold, ipo, luld_tier, etp;
  uint32_t etp_leverage; char inverse;
};
struct TradingAction : Header { Text<8> symbol; char state, reserved; Text<4> reason; };
struct ShortSaleRule : Header { Text<8> symbol; char action; };
struct Participant : Header { Text<4> mpid; Text<8> symbol; char primary_maker, maker_mode, state; };
struct BreakerLevels : Header { uint64_t level1, level2, level3; };  // these prices have 8 decimals
struct BreakerHit : Header { char level; };
struct IpoQuoting : Header { Text<8> symbol; uint32_t release_seconds; char qualifier; uint32_t price; };
struct AuctionCollar : Header { Text<8> symbol; uint32_t reference, upper, lower, extension; };
struct OperationalHalt : Header { Text<8> symbol; char market, action; };

struct Add : Header { uint64_t ref; char side; uint32_t shares; Text<8> symbol; uint32_t price; };
struct Executed : Header { uint64_t ref; uint32_t shares; uint64_t match; };
struct ExecutedAt : Header { uint64_t ref; uint32_t shares; uint64_t match; char printable; uint32_t price; };
struct Cancel : Header { uint64_t ref; uint32_t shares; };
struct Delete : Header { uint64_t ref; };
struct Replace : Header { uint64_t old_ref, new_ref; uint32_t shares, price; };

struct Trade : Header { uint64_t ref; char side; uint32_t shares; Text<8> symbol; uint32_t price; uint64_t match; };
struct Cross : Header { uint64_t shares; Text<8> symbol; uint32_t price; uint64_t match; char type; };
struct BrokenTrade : Header { uint64_t match; };
struct Imbalance : Header {
  uint64_t paired, imbalance; char direction; Text<8> symbol; uint32_t far, near, reference; char cross, variation;
};
struct RetailInterest : Header { Text<8> symbol; char flag; };
struct DirectListing : Header {
  Text<8> symbol; char eligible; uint32_t min_price, max_price, near_price; uint64_t near_time; uint32_t lower, upper;
};

// Length of each message type in bytes. 0 = no such type.
constexpr std::array<uint8_t, 256> LENGTH = [] {
  std::array<uint8_t, 256> n{};
  n['S'] = 12; n['R'] = 39; n['H'] = 25; n['Y'] = 20; n['L'] = 26; n['V'] = 35; n['W'] = 12; n['K'] = 28;
  n['J'] = 35; n['h'] = 21; n['A'] = 36; n['F'] = 40; n['E'] = 31; n['C'] = 36; n['X'] = 23; n['D'] = 19;
  n['U'] = 35; n['P'] = 44; n['Q'] = 40; n['B'] = 19; n['I'] = 50; n['N'] = 20; n['O'] = 48;
  return n;
}();

// ---------------------------------------------------------------- decoding

inline uint16_t u16(const uint8_t* p) { uint16_t v; std::memcpy(&v, p, 2); return __builtin_bswap16(v); }
inline uint32_t u32(const uint8_t* p) { uint32_t v; std::memcpy(&v, p, 4); return __builtin_bswap32(v); }
inline uint64_t u64(const uint8_t* p) { uint64_t v; std::memcpy(&v, p, 8); return __builtin_bswap64(v); }
inline uint64_t u48(const uint8_t* p) { return uint64_t(u16(p)) << 32 | u32(p + 2); }
inline char chr(const uint8_t* p) { return char(*p); }
template <int N> Text<N> text(const uint8_t* p) { Text<N> t; std::memcpy(t.c, p, N); return t; }
inline Header head(const uint8_t* m) { return {u16(m + 1), u16(m + 3), u48(m + 5)}; }

// A handler overrides on() for the messages it wants and inherits this for the rest:
//   struct Volume : itch::Ignore { using Ignore::on; void on(const itch::Trade& t) { ... } };
struct Ignore {
  template <class Message> void on(const Message&) {}
};

// Turns the bytes of one message into its struct and hands it to `h`. `m` must come from split(), which has
// already checked that the message has the full length of its type.
template <class Handler>
inline void decode(const uint8_t* m, Handler& h) {
  switch (m[0]) {
    case 'A':
    case 'F':  // F is A plus the name of the market participant, which a book does not need
      return h.on(Add{head(m), u64(m + 11), chr(m + 19), u32(m + 20), text<8>(m + 24), u32(m + 32)});
    case 'E': return h.on(Executed{head(m), u64(m + 11), u32(m + 19), u64(m + 23)});
    case 'C': return h.on(ExecutedAt{head(m), u64(m + 11), u32(m + 19), u64(m + 23), chr(m + 31), u32(m + 32)});
    case 'X': return h.on(Cancel{head(m), u64(m + 11), u32(m + 19)});
    case 'D': return h.on(Delete{head(m), u64(m + 11)});
    case 'U': return h.on(Replace{head(m), u64(m + 11), u64(m + 19), u32(m + 27), u32(m + 31)});

    case 'P': return h.on(Trade{head(m), u64(m + 11), chr(m + 19), u32(m + 20), text<8>(m + 24), u32(m + 32), u64(m + 36)});
    case 'Q': return h.on(Cross{head(m), u64(m + 11), text<8>(m + 19), u32(m + 27), u64(m + 31), chr(m + 39)});
    case 'B': return h.on(BrokenTrade{head(m), u64(m + 11)});
    case 'I': return h.on(Imbalance{head(m), u64(m + 11), u64(m + 19), chr(m + 27), text<8>(m + 28), u32(m + 36),
                                    u32(m + 40), u32(m + 44), chr(m + 48), chr(m + 49)});

    case 'S': return h.on(SystemEvent{head(m), chr(m + 11)});
    case 'R': return h.on(Directory{head(m), text<8>(m + 11), chr(m + 19), chr(m + 20), u32(m + 21), chr(m + 25),
                                    chr(m + 26), text<2>(m + 27), chr(m + 29), chr(m + 30), chr(m + 31), chr(m + 32),
                                    chr(m + 33), u32(m + 34), chr(m + 38)});
    case 'H': return h.on(TradingAction{head(m), text<8>(m + 11), chr(m + 19), chr(m + 20), text<4>(m + 21)});
    case 'Y': return h.on(ShortSaleRule{head(m), text<8>(m + 11), chr(m + 19)});
    case 'L': return h.on(Participant{head(m), text<4>(m + 11), text<8>(m + 15), chr(m + 23), chr(m + 24), chr(m + 25)});
    case 'V': return h.on(BreakerLevels{head(m), u64(m + 11), u64(m + 19), u64(m + 27)});
    case 'W': return h.on(BreakerHit{head(m), chr(m + 11)});
    case 'K': return h.on(IpoQuoting{head(m), text<8>(m + 11), u32(m + 19), chr(m + 23), u32(m + 24)});
    case 'J': return h.on(AuctionCollar{head(m), text<8>(m + 11), u32(m + 19), u32(m + 23), u32(m + 27), u32(m + 31)});
    case 'h': return h.on(OperationalHalt{head(m), text<8>(m + 11), chr(m + 19), chr(m + 20)});
    case 'N': return h.on(RetailInterest{head(m), text<8>(m + 11), chr(m + 19)});
    case 'O': return h.on(DirectListing{head(m), text<8>(m + 11), chr(m + 19), u32(m + 20), u32(m + 24), u32(m + 28),
                                        u64(m + 32), u32(m + 40), u32(m + 44)});
  }
}

// ---------------------------------------------------------------- framing

// Calls f(message) for every whole message in `data` and returns how many bytes they took. A message that is cut
// off at the end is left for the caller. `offset` is where `data` starts in the file, for error messages.
template <class F>
inline size_t split(std::span<const uint8_t> data, uint64_t offset, F&& f) {
  size_t at = 0;
  while (data.size() - at >= 2) {
    size_t length = u16(&data[at]);
    if (length == 0) throw FormatError("message of length 0 at byte " + std::to_string(offset + at));
    if (data.size() - at - 2 < length) break;
    const uint8_t* m = &data[at + 2];
    if (length != LENGTH[m[0]]) {
      std::string type = m[0] > 32 && m[0] < 127 ? std::string(1, char(m[0])) : "code " + std::to_string(m[0]);
      throw FormatError("byte " + std::to_string(offset + at) + ": message type '" + type + "' with length " +
                        std::to_string(length) + (LENGTH[m[0]] ? ", expected " + std::to_string(LENGTH[m[0]])
                                                               : ", but there is no such type"));
    }
    f(m);
    at += 2 + length;
  }
  return at;
}

// A .gz file or a plain one. zlib's own file functions are not used because they silently ignore anything that
// follows the gzip data and does not look like gzip. Here every byte of the file must make sense.
class File {
 public:
  explicit File(const std::string& path) : path_(path), file_(std::fopen(path.c_str(), "rb")) {
    if (!file_) throw FormatError("cannot open " + path);
    packed_ = std::fgetc(file_) == 0x1f && std::fgetc(file_) == 0x8b;
    std::rewind(file_);
    if (packed_ && inflateInit2(&z_, 16 + MAX_WBITS) != Z_OK) fail("cannot start to unzip");  // 16: gzip, with its checksum
  }
  ~File() {
    if (packed_) inflateEnd(&z_);
    if (file_) std::fclose(file_);
  }
  File(const File&) = delete;
  File& operator=(const File&) = delete;

  size_t read(uint8_t* to, size_t room) {  // fills all the room unless the file ends; 0 = end of file
    if (!packed_) return load(to, room);
    z_.next_out = to;
    z_.avail_out = unsigned(room);
    while (z_.avail_out > 0) {
      if (z_.avail_in == 0) {
        z_.next_in = input_.data();
        z_.avail_in = unsigned(load(input_.data(), input_.size()));
        if (z_.avail_in == 0 && !part_done_) fail("cut off gzip data");
        if (z_.avail_in == 0) break;
      }
      if (part_done_) inflateReset(&z_);  // a gzip file may have several parts, one after another
      int code = inflate(&z_, Z_NO_FLUSH);
      if (code != Z_OK && code != Z_STREAM_END) fail("damaged gzip data");
      part_done_ = code == Z_STREAM_END;
    }
    return room - z_.avail_out;
  }

 private:
  size_t load(uint8_t* to, size_t room) {
    size_t n = std::fread(to, 1, room, file_);
    if (std::ferror(file_)) fail("cannot read");
    return n;
  }
  [[noreturn]] void fail(const std::string& why) const { throw FormatError(path_ + ": " + why); }

  std::string path_;
  std::FILE* file_;
  bool packed_ = false, part_done_ = false;
  z_stream z_{};
  std::vector<uint8_t> input_ = std::vector<uint8_t>(1 << 20);
};

constexpr size_t CHUNK = 4 << 20;

// Calls f(message) for every message of the file. Throws FormatError if the file is damaged or cut off.
template <class F>
void read_file(const std::string& path, F&& f) {
  File file(path);
  std::vector<uint8_t> buffer(CHUNK);
  size_t have = 0;
  uint64_t offset = 0;
  while (size_t n = file.read(buffer.data() + have, buffer.size() - have)) {
    have += n;
    size_t used = split({buffer.data(), have}, offset, f);
    std::memmove(buffer.data(), buffer.data() + used, have - used);  // keep the message that was cut in two
    have -= used;
    offset += used;
  }
  if (have) throw FormatError("the file ends in the middle of a message, at byte " + std::to_string(offset));
}

}  // namespace itch
