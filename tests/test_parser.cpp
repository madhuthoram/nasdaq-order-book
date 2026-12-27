// The parser: every message type field by field, files cut or damaged anywhere, reads that never leave a message.
#include <memory>
#include <random>

#include "fast_book.hpp"
#include "reference_book.hpp"
#include "test.hpp"

using namespace itch;

// Keeps the last message of each kind.
struct Keep {
  SystemEvent S; Directory R; TradingAction H; ShortSaleRule Y; Participant L; BreakerLevels V; BreakerHit W;
  IpoQuoting K; AuctionCollar J; OperationalHalt h; Add A; Executed E; ExecutedAt C; Cancel X; Delete D; Replace U;
  Trade P; Cross Q; BrokenTrade B; Imbalance I; RetailInterest N; DirectListing O;
  int calls = 0;
  void on(const SystemEvent& m) { S = m, ++calls; }
  void on(const Directory& m) { R = m, ++calls; }
  void on(const TradingAction& m) { H = m, ++calls; }
  void on(const ShortSaleRule& m) { Y = m, ++calls; }
  void on(const Participant& m) { L = m, ++calls; }
  void on(const BreakerLevels& m) { V = m, ++calls; }
  void on(const BreakerHit& m) { W = m, ++calls; }
  void on(const IpoQuoting& m) { K = m, ++calls; }
  void on(const AuctionCollar& m) { J = m, ++calls; }
  void on(const OperationalHalt& m) { h = m, ++calls; }
  void on(const Add& m) { A = m, ++calls; }
  void on(const Executed& m) { E = m, ++calls; }
  void on(const ExecutedAt& m) { C = m, ++calls; }
  void on(const Cancel& m) { X = m, ++calls; }
  void on(const Delete& m) { D = m, ++calls; }
  void on(const Replace& m) { U = m, ++calls; }
  void on(const Trade& m) { P = m, ++calls; }
  void on(const Cross& m) { Q = m, ++calls; }
  void on(const BrokenTrade& m) { B = m, ++calls; }
  void on(const Imbalance& m) { I = m, ++calls; }
  void on(const RetailInterest& m) { N = m, ++calls; }
  void on(const DirectListing& m) { O = m, ++calls; }
};

constexpr uint64_t T = 0x123456789ABC, N1 = 0x0102030405060708, N2 = 0x1112131415161718, N3 = 0x2122232425262728;
constexpr uint32_t I1 = 0x31323334, I2 = 0x41424344, I3 = 0x51525354, I4 = 0x61626364;

std::vector<Bytes> one_of_each() {
  return {
      Message('S', 513, T).text('O').bytes,
      Message('R', 513, T).text("ABCD", 8).text('Q').text('D').num(I1, 4).text('Y').text('C').text("ZZ", 2).text('P')
          .text('n').text('i').text('1').text('e').num(I2, 4).text('v').bytes,
      Message('H', 513, T).text("ABCDEFGH", 8).text('P').text('r').text("LUDP", 4).bytes,
      Message('Y', 513, T).text("A", 8).text('1').bytes,
      Message('L', 513, T).text("MAKE", 4).text("ABC", 8).text('Y').text('S').text('W').bytes,
      Message('V', 513, T).num(N1, 8).num(N2, 8).num(N3, 8).bytes,
      Message('W', 513, T).text('2').bytes,
      Message('K', 513, T).text("NEW", 8).num(I1, 4).text('A').num(I2, 4).bytes,
      Message('J', 513, T).text("ABC", 8).num(I1, 4).num(I2, 4).num(I3, 4).num(I4, 4).bytes,
      Message('h', 513, T).text("ABC", 8).text('X').text('H').bytes,
      Message('A', 513, T).num(N1, 8).text('B').num(I1, 4).text("ABC", 8).num(I2, 4).bytes,
      Message('F', 513, T).num(N1, 8).text('B').num(I1, 4).text("ABC", 8).num(I2, 4).text("MAKE", 4).bytes,
      Message('E', 513, T).num(N1, 8).num(I1, 4).num(N2, 8).bytes,
      Message('C', 513, T).num(N1, 8).num(I1, 4).num(N2, 8).text('N').num(I2, 4).bytes,
      Message('X', 513, T).num(N1, 8).num(I1, 4).bytes,
      Message('D', 513, T).num(N1, 8).bytes,
      Message('U', 513, T).num(N1, 8).num(N2, 8).num(I1, 4).num(I2, 4).bytes,
      Message('P', 513, T).num(N1, 8).text('S').num(I1, 4).text("ABC", 8).num(I2, 4).num(N2, 8).bytes,
      Message('Q', 513, T).num(N1, 8).text("ABC", 8).num(I1, 4).num(N2, 8).text('O').bytes,
      Message('B', 513, T).num(N1, 8).bytes,
      Message('I', 513, T).num(N1, 8).num(N2, 8).text('S').text("ABC", 8).num(I1, 4).num(I2, 4).num(I3, 4).text('C')
          .text('L').bytes,
      Message('N', 513, T).text("ABC", 8).text('A').bytes,
      Message('O', 513, T).text("ABC", 8).text('Y').num(I1, 4).num(I2, 4).num(I3, 4).num(N1, 8).num(I4, 4).num(I1, 4).bytes,
  };
}

void every_message_type() {
  Keep k;
  auto messages = one_of_each();
  for (const Bytes& m : messages) {
    CHECK(m.size() == LENGTH[m[0]]);
    // An exact copy on the heap: the address sanitizer reports a read of even one byte too many.
    std::unique_ptr<uint8_t[]> exact(new uint8_t[m.size()]);
    std::copy(m.begin(), m.end(), exact.get());
    decode(exact.get(), k);
  }
  CHECK(k.calls == 23);
  int types = 0;
  for (int n : LENGTH) types += n != 0;
  CHECK(types == 23);

  for (Header h : std::initializer_list<Header>{k.S, k.R, k.H, k.Y, k.L, k.V, k.W, k.K, k.J, k.h, k.A, k.E, k.C, k.X, k.D,
                                                k.U, k.P, k.Q, k.B, k.I, k.N, k.O})
    CHECK(h.stock == 513 && h.tracking == 7 && h.time == T);
  CHECK(k.S.event == 'O');
  CHECK(k.R.symbol.str() == "ABCD" && k.R.market == 'Q' && k.R.financial_status == 'D' && k.R.round_lot == I1);
  CHECK(k.R.round_lots_only == 'Y' && k.R.issue_class == 'C' && k.R.issue_subtype.str() == "ZZ" && k.R.authenticity == 'P');
  CHECK(k.R.short_sale_threshold == 'n' && k.R.ipo == 'i' && k.R.luld_tier == '1' && k.R.etp == 'e');
  CHECK(k.R.etp_leverage == I2 && k.R.inverse == 'v');
  CHECK(k.H.symbol.str() == "ABCDEFGH" && k.H.state == 'P' && k.H.reserved == 'r' && k.H.reason.str() == "LUDP");
  CHECK(k.Y.symbol.str() == "A" && k.Y.action == '1');
  CHECK(k.L.mpid.str() == "MAKE" && k.L.symbol.str() == "ABC" && k.L.primary_maker == 'Y' && k.L.maker_mode == 'S' && k.L.state == 'W');
  CHECK(k.V.level1 == N1 && k.V.level2 == N2 && k.V.level3 == N3);
  CHECK(k.W.level == '2');
  CHECK(k.K.symbol.str() == "NEW" && k.K.release_seconds == I1 && k.K.qualifier == 'A' && k.K.price == I2);
  CHECK(k.J.symbol.str() == "ABC" && k.J.reference == I1 && k.J.upper == I2 && k.J.lower == I3 && k.J.extension == I4);
  CHECK(k.h.symbol.str() == "ABC" && k.h.market == 'X' && k.h.action == 'H');
  CHECK(k.A.ref == N1 && k.A.side == 'B' && k.A.shares == I1 && k.A.symbol.str() == "ABC" && k.A.price == I2);
  CHECK(k.E.ref == N1 && k.E.shares == I1 && k.E.match == N2);
  CHECK(k.C.ref == N1 && k.C.shares == I1 && k.C.match == N2 && k.C.printable == 'N' && k.C.price == I2);
  CHECK(k.X.ref == N1 && k.X.shares == I1);
  CHECK(k.D.ref == N1);
  CHECK(k.U.old_ref == N1 && k.U.new_ref == N2 && k.U.shares == I1 && k.U.price == I2);
  CHECK(k.P.ref == N1 && k.P.side == 'S' && k.P.shares == I1 && k.P.symbol.str() == "ABC" && k.P.price == I2 && k.P.match == N2);
  CHECK(k.Q.shares == N1 && k.Q.symbol.str() == "ABC" && k.Q.price == I1 && k.Q.match == N2 && k.Q.type == 'O');
  CHECK(k.B.match == N1);
  CHECK(k.I.paired == N1 && k.I.imbalance == N2 && k.I.direction == 'S' && k.I.symbol.str() == "ABC" && k.I.far == I1);
  CHECK(k.I.near == I2 && k.I.reference == I3 && k.I.cross == 'C' && k.I.variation == 'L');
  CHECK(k.N.symbol.str() == "ABC" && k.N.flag == 'A');
  CHECK(k.O.symbol.str() == "ABC" && k.O.eligible == 'Y' && k.O.min_price == I1 && k.O.max_price == I2 && k.O.near_price == I3);
  CHECK(k.O.near_time == N1 && k.O.lower == I4 && k.O.upper == I1);
}

void cut_at_every_byte() {
  auto messages = one_of_each();
  Bytes whole = frame(messages);
  for (size_t size = 0; size <= whole.size(); ++size) {
    std::unique_ptr<uint8_t[]> exact(new uint8_t[size]);
    std::copy_n(whole.begin(), size, exact.get());
    size_t expected = 0, count = 0, seen = 0;
    while (count < messages.size() && expected + 2 + messages[count].size() <= size) expected += 2 + messages[count++].size();
    CHECK(split({exact.get(), size}, 0, [&](const uint8_t*) { ++seen; }) == expected);
    CHECK(seen == count);
  }
}

void damaged_framing() {
  auto ignore = [](const uint8_t*) {};
  Bytes good = frame({event('O'), erase(1, 5)});
  auto with = [&](size_t at, uint8_t value) { Bytes b = good; b[at] = value; return b; };
  CHECK_THROWS(FormatError, "length 0 at byte 1014", split(with(15, 0), 1000, ignore));
  CHECK_THROWS(FormatError, "byte 14: message type 'D' with length 18, expected 19", split(with(15, 18), 0, ignore));
  CHECK_THROWS(FormatError, "'z' with length 19, but there is no such type", split(with(16, 'z'), 0, ignore));
  CHECK_THROWS(FormatError, "'code 7'", split(with(16, 7), 0, ignore));
  CHECK(split(with(14, 1), 0, ignore) == 14);  // a huge length: looks like a cut message, so the file reader reports it
}

size_t count_messages(const std::string& path) {
  size_t n = 0;
  read_file(path, [&](const uint8_t*) { ++n; });
  return n;
}

void files() {
  std::vector<Bytes> messages;
  auto kinds = one_of_each();
  for (size_t i = 0; messages.size() < 400'000; ++i) messages.push_back(kinds[i * 7 % kinds.size()]);
  Bytes whole = frame(messages);
  CHECK(whole.size() > 2 * CHUNK);  // so that messages lie across the border of two chunks
  std::string plain = save("whole.itch", whole), packed = save_gz("whole.itch.gz", whole);
  for (const std::string& path : {plain, packed}) {
    size_t i = 0;
    bool same = true;
    read_file(path, [&](const uint8_t* m) { same = same && std::equal(messages[i].begin(), messages[i].end(), m); ++i; });
    CHECK(same && i == messages.size());
  }
  CHECK(count_messages(save("empty.itch", {})) == 0);
  CHECK_THROWS(FormatError, "cannot open", count_messages("no/such/file"));

  // Damage far into the file: the position in the message must count from the start of the file.
  Bytes damaged = whole;
  size_t at = 0, last = 0;
  while (at < whole.size()) last = at, at += 2 + size_t(whole[at] * 256 + whole[at + 1]);
  damaged[last + 2] = 'z';
  CHECK_THROWS(FormatError, "byte " + std::to_string(last) + ": message type 'z'", count_messages(save("late.itch", damaged)));

  Bytes cut(whole.begin(), whole.end() - 1);
  CHECK_THROWS(FormatError, "ends in the middle of a message", count_messages(save("cut.itch", cut)));
  CHECK_THROWS(FormatError, "ends in the middle of a message", count_messages(save("one.itch", {0})));
  CHECK_THROWS(FormatError, "ends in the middle of a message", count_messages(save("huge.itch", frame({Bytes(60000, 'A')}).size() ? Bytes{255, 255, 'A'} : Bytes{})));

  Bytes gz = load(packed);
  CHECK_THROWS(FormatError, "gzip", count_messages(save("cut.gz", Bytes(gz.begin(), gz.end() - 10))));
  CHECK_THROWS(FormatError, "gzip", count_messages(save("half.gz", Bytes(gz.begin(), gz.begin() + ptrdiff_t(gz.size() / 2)))));
  // Bytes after the gzip data: more gzip data belongs to the file, anything else is damage.
  auto join = [](Bytes a, const Bytes& b) { a.insert(a.end(), b.begin(), b.end()); return a; };
  Bytes small = load(save_gz("small.gz", frame({event('O'), event('S')})));
  CHECK(count_messages(save("two_parts.gz", join(small, small))) == 4);
  Bytes second_damaged = join(small, small);
  second_damaged[small.size()] ^= 1;
  CHECK_THROWS(FormatError, "gzip", count_messages(save("second_damaged.gz", second_damaged)));
  CHECK_THROWS(FormatError, "gzip", count_messages(save("extra.gz", join(small, frame({event('C')})))));
  CHECK_THROWS(FormatError, "gzip", count_messages(save("extra_byte.gz", join(small, {0}))));
  CHECK_THROWS(FormatError, "gzip", count_messages(save("second_cut.gz", join(small, Bytes(small.begin(), small.end() - 1)))));
  Bytes bad = gz;
  bad[bad.size() - 6] ^= 1;  // the checksum itself
  CHECK_THROWS(FormatError, "gzip", count_messages(save("bad.gz", bad)));
}

// Random damage must end in a clean error or a clean end, never in a crash. The sanitizers watch.
void random_damage() {
  std::mt19937_64 random(1);
  std::vector<Bytes> messages = {directory(1)};
  for (uint64_t i = 0; i < 300; ++i) {
    messages.push_back(add(1, i, i % 2 ? 'B' : 'S', 100, uint32_t(1000 + i % 7)));
    if (i % 3 == 0) messages.push_back(execute(1, i, 50));
    if (i % 5 == 0) messages.push_back(replace(1, i, 1000 + i, 70, 1003));
    if (i % 4 == 1) messages.push_back(erase(1, i));
  }
  Bytes good = frame(messages);
  int errors = 0;
  for (int round = 0; round < 3000; ++round) {
    Bytes b = good;
    for (uint64_t n = 1 + random() % 4; n > 0; --n) b[random() % b.size()] = uint8_t(random());
    b.resize(b.size() - random() % 3 * (random() % 50));
    FastBook fast;
    ReferenceBook reference;
    std::string error, error2;
    auto run = [&](std::string& e, auto&& book) {
      try {
        if (split(b, 0, book) != b.size()) e = "cut";
      } catch (const FormatError&) { e = "format"; } catch (const BookError&) { e = "book"; }
    };
    run(error, [&](const uint8_t* m) { decode(m, fast); });
    run(error2, [&](const uint8_t* m) {
      // Only the fast book has a limit for order numbers, so the test applies it for the simple one.
      uint64_t new_ref = m[0] == 'A' || m[0] == 'F' ? u64(m + 11) : m[0] == 'U' ? u64(m + 19) : 0;
      if (new_ref >= REF_LIMIT) throw BookError("too large");
      reference.apply({m, LENGTH[m[0]]});
    });
    CHECK(error == error2);
    CHECK(fast.orders().size() == reference.orders().size());
    errors += !error.empty();
  }
  CHECK(errors > 1000);
}

int main() {
  every_message_type();
  cut_at_every_byte();
  damaged_framing();
  files();
  random_damage();
  return report("test_parser");
}
