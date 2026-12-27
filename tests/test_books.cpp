// Both books: each message by hand, every kind of message that must be refused, then random streams.
#include <algorithm>
#include <map>
#include <random>
#include <unordered_map>

#include "fast_book.hpp"
#include "reference_book.hpp"
#include "test.hpp"

using Quotes = std::vector<Quote>;

struct Fast {
  FastBook book;
  void apply(const Bytes& m) { itch::decode(m.data(), book); }
};
struct Reference {
  ReferenceBook book;
  void apply(const Bytes& m) { book.apply(m); }
};
template <class B>
Quotes side(const B& b, uint16_t stock, char s, size_t levels) {
  Quotes q(levels);
  q.resize(b.book.top(stock, s, q));
  return q;
}
template <class B>
Quotes side(const B& b, uint16_t stock, char s) {  // all levels
  for (size_t room = 64;; room *= 4)
    if (Quotes q = side(b, stock, s, room); q.size() < room) return q;
}

template <class B>
void by_hand() {
  B b;
  auto buy = [&] { return side(b, 1, 'B'); };
  auto sell = [&] { return side(b, 1, 'S'); };
  CHECK(buy().empty() && sell().empty());

  b.apply(add(1, 10, 'B', 100, 5000));
  b.apply(add(1, 11, 'B', 200, 5100));
  b.apply(add_named(1, 12, 'B', 300, 5000));
  b.apply(add(1, 13, 'S', 10, 5300));
  b.apply(add(1, 14, 'S', 20, 5200));
  b.apply(add(1, 15, 'S', 30, 5300));
  b.apply(add(2, 16, 'S', 77, 5200));  // another stock
  CHECK(buy() == (Quotes{{5100, 1, 200}, {5000, 2, 400}}));  // highest first
  CHECK(sell() == (Quotes{{5200, 1, 20}, {5300, 2, 40}}));   // lowest first
  CHECK(side(b, 2, 'S') == (Quotes{{5200, 1, 77}}));
  CHECK(side(b, 1, 'B', 1) == (Quotes{{5100, 1, 200}}));

  b.apply(execute(1, 12, 100));
  CHECK(buy() == (Quotes{{5100, 1, 200}, {5000, 2, 300}}));
  b.apply(execute_at(1, 12, 50, 4900));  // the trade price does not matter for the book
  CHECK(buy() == (Quotes{{5100, 1, 200}, {5000, 2, 250}}));
  b.apply(execute_at(1, 12, 50, 4900, 'N'));  // not printable, but the shares are gone all the same
  CHECK(buy() == (Quotes{{5100, 1, 200}, {5000, 2, 200}}));
  b.apply(cancel(1, 12, 99));
  CHECK(buy() == (Quotes{{5100, 1, 200}, {5000, 2, 101}}));
  b.apply(execute(1, 12, 1));  // the last share: the order is gone
  CHECK(buy() == (Quotes{{5100, 1, 200}, {5000, 1, 100}}));
  CHECK_THROWS(BookError, "12", b.apply(erase(1, 12)));
  b.apply(erase(1, 10));  // the last order at this price: the level is gone
  CHECK(buy() == (Quotes{{5100, 1, 200}}));
  b.apply(cancel(1, 11, 200));  // a cancel of everything also ends the order
  CHECK(buy().empty());

  b.apply(replace(1, 13, 20, 500, 5200));  // keeps the side, moves to another price
  CHECK(sell() == (Quotes{{5200, 2, 520}, {5300, 1, 30}}) && buy().empty());
  CHECK_THROWS(BookError, "13", b.apply(erase(1, 13)));
  b.apply(replace(1, 20, 21, 5, 5200));  // same price, new size
  CHECK(sell() == (Quotes{{5200, 2, 25}, {5300, 1, 30}}));
  b.apply(replace(1, 21, 13, 5, 5400));  // a number that is free again may come back
  CHECK(sell() == (Quotes{{5200, 1, 20}, {5300, 1, 30}, {5400, 1, 5}}));

  b.apply(add(3, 30, 'B', 3, 100));
  b.apply(add(3, 31, 'B', 1, 100));
  b.apply(cancel(3, 30, 2));
  CHECK(side(b, 3, 'B') == (Quotes{{100, 2, 2}}));  // few shares left, but the orders are still there
  b.apply(erase(3, 31));
  CHECK(side(b, 3, 'B') == (Quotes{{100, 1, 1}}));
  b.apply(erase(3, 30));
  CHECK(side(b, 3, 'B').empty());

  // Messages that are not about displayed orders change nothing.
  Quotes before = sell();
  for (const Bytes& m : {trade(1, 10, 5200, 3), cross(1, 10, 5200, 4), broken(1, 1), event('Q'), state(1, 'H'), directory(1)})
    b.apply(m);
  CHECK(sell() == before && buy().empty() && b.book.orders().size() == 4);
}

template <class B>
void refused() {
  B b;
  b.apply(add(1, 10, 'B', 100, 5000));
  b.apply(add(1, 11, 'S', 100, 5100));
  std::vector<std::pair<const char*, Bytes>> bad = {
      {"unknown", execute(1, 99, 1)}, {"unknown", execute_at(1, 99, 1, 1)}, {"unknown", cancel(1, 99, 1)},
      {"unknown", erase(1, 99)}, {"unknown", replace(1, 99, 100, 1, 1)},
      {"another stock", execute(2, 10, 1)}, {"another stock", execute_at(2, 10, 1, 1)}, {"another stock", cancel(2, 10, 1)},
      {"another stock", erase(2, 10)}, {"another stock", replace(2, 10, 100, 1, 1)},
      {"already in use", add(1, 10, 'B', 1, 1)}, {"already in use", add(2, 10, 'B', 1, 1)},
      {"already in use", replace(1, 10, 11, 1, 1)}, {"already in use", replace(1, 10, 10, 1, 1)},
      {"0 shares", add(1, 12, 'B', 0, 1)}, {"0 shares", replace(1, 10, 12, 0, 1)}, {"side", add(1, 12, 'b', 1, 1)},
      {"cannot take", execute(1, 10, 101)}, {"cannot take", execute_at(1, 10, 101, 1)}, {"cannot take", cancel(1, 10, 101)},
      {"cannot take", cancel(1, 10, 0)}, {"cannot take", cancel(1, 10, 0xFFFFFFFF)},
  };
  for (const auto& [words, message] : bad) {
    CHECK_THROWS(BookError, words, b.apply(message));
    CHECK(side(b, 1, 'B') == (Quotes{{5000, 1, 100}}) && side(b, 1, 'S') == (Quotes{{5100, 1, 100}}));  // unchanged
    CHECK(side(b, 2, 'B').empty() && b.book.orders().size() == 2);
  }
}

template <class B>
void extreme_values() {
  B b;
  constexpr uint32_t MAX = 0xFFFFFFFF;
  constexpr uint64_t LAST = REF_LIMIT - 1;
  b.apply(add(65535, LAST, 'S', MAX, MAX));
  b.apply(add(65535, LAST - 1, 'S', MAX, MAX));
  b.apply(add(65535, 0, 'S', 1, 0));
  b.apply(add(65535, 1, 'B', 1, MAX));
  for (uint16_t stock = 1; stock != 0; stock = uint16_t(stock * 2)) {  // stock numbers that differ in one bit
    CHECK(side(b, stock, 'B').empty() && side(b, uint16_t(65535 - stock), 'S').empty());
    b.apply(add(stock, 1000u + stock, 'B', stock, 7));
    CHECK(side(b, stock, 'B') == (Quotes{{7, 1, stock}}));
  }
  b.apply(add(65535, 2, 'B', 1, 0));
  CHECK(side(b, 65535, 'S') == (Quotes{{0, 1, 1}, {MAX, 2, 2ull * MAX}}));  // the sum needs more than 32 bits
  CHECK(side(b, 65535, 'B') == (Quotes{{MAX, 1, 1}, {0, 1, 1}}));
  b.apply(erase(65535, LAST));
  b.apply(execute(65535, 0, 1));
  CHECK(side(b, 65535, 'S') == (Quotes{{MAX, 1, MAX}}));
}

// Random messages through both books. After each one, the whole stock must be the same in both, and
// both must refuse the same messages. `numbers` decides which order numbers are used.
template <class Numbers>
void random_stream(uint64_t seed, int steps, Numbers numbers) {
  std::mt19937_64 random(seed);
  Fast fast;
  Reference reference;
  std::vector<std::pair<uint64_t, uint16_t>> live;  // order number and stock; some of them are gone already
  int refused = 0;
  for (int step = 0; step < steps; ++step) {
    uint16_t stock = uint16_t(random() % 3);
    auto pick = [&] {
      if (live.empty() || random() % 100 == 0) return std::pair{random() % 50, stock};
      size_t i = random() % 2 ? live.size() - 1 - random() % std::min<size_t>(live.size(), 20) : random() % live.size();
      auto order = live[i];
      if (random() % 4 == 0) live[i] = live.back(), live.pop_back();
      if (random() % 100 == 0) order.second = stock;
      return order;
    };
    uint32_t shares = random() % 100 ? uint32_t(1 + random() % 40) * 10 : uint32_t(random() % 2);
    uint32_t price = uint32_t(1000 + random() % (random() % 10 ? 12 : 400));
    // The number of orders goes up and down, so that the table grows, fills and empties.
    bool more = step / 2500 % 2 == 0;
    Bytes m;
    uint64_t dice = random() % 100;
    if (dice < (more ? 55u : 25u)) {
      uint64_t ref = numbers(random);
      live.push_back({ref, stock});
      m = random() % 5 ? add(stock, ref, random() % 2 ? 'B' : 'S', shares, price)
                       : add_named(stock, ref, random() % 2 ? 'B' : 'S', shares, price);
    } else {
      auto [ref, owner] = pick();
      if (dice < 65) m = execute(owner, ref, shares);
      else if (dice < 70) m = execute_at(owner, ref, shares, price, random() % 2 ? 'Y' : 'N');
      else if (dice < 78) m = cancel(owner, ref, shares);
      else if (dice < 90) m = erase(owner, ref);
      else {
        uint64_t new_ref = numbers(random);
        live.push_back({new_ref, owner});
        m = replace(owner, ref, new_ref, shares, price);
      }
    }
    bool ok = true, ok2 = true;
    try { fast.apply(m); } catch (const BookError&) { ok = false; }
    try { reference.apply(m); } catch (const BookError&) { ok2 = false; }
    refused += !ok;
    uint16_t touched = uint16_t(m[1] * 256 + m[2]);
    bool same = ok == ok2 && fast.book.orders().size() == reference.book.orders().size() &&
                side(fast, touched, 'B') == side(reference, touched, 'B') &&
                side(fast, touched, 'S') == side(reference, touched, 'S');
    CHECK(same);
    if (!same) {
      std::printf("seed %llu step %d message %c\n", (unsigned long long)seed, step, m[0]);
      return;
    }
  }
  CHECK(refused > steps / 100 && refused < steps * 9 / 10);  // both kinds of message were really tried
}

// The order table alone against the standard one, with numbers chosen to collide.
void table() {
  std::mt19937_64 random(5);
  for (uint64_t step : {1ull, 4ull, 16ull, 1ull << 32}) {
    OrderTable table(16);
    std::unordered_map<uint64_t, uint32_t> truth;
    bool same = true;
    for (int i = 0; i < 60000; ++i) {
      uint64_t ref = random() % (i % 20000 < 10000 ? 600 : 60) * step + (random() % 8 == 0 ? 13 : 0);
      if (Order* o = table.find(ref)) {
        same = same && truth.contains(ref) && truth[ref] == o->shares && o->ref == ref;
        if (random() % 2) table.erase(o), truth.erase(ref);
      } else {
        same = same && !truth.contains(ref);
        uint32_t shares = uint32_t(1 + random() % 1000);
        table.insert({ref, 1, false, 1, shares});
        truth[ref] = shares;
      }
      same = same && table.size() == truth.size();
      if (i % 1000 == 0)
        for (auto [r, shares] : truth) same = same && table.find(r) && table.find(r)->shares == shares;
    }
    size_t seen = 0;
    table.for_each([&](const Order& o) { same = same && truth.at(o.ref) == o.shares; ++seen; });
    CHECK(same && seen == truth.size());
  }
}

// The fast book keeps an order number in 47 bits and must refuse larger ones instead of mixing them up.
void large_numbers() {
  Fast fast;
  fast.apply(add(1, 5, 'B', 100, 5000));
  CHECK_THROWS(BookError, "too large", fast.apply(add(1, REF_LIMIT, 'B', 100, 5000)));
  CHECK_THROWS(BookError, "too large", fast.apply(add(1, REF_LIMIT + 5, 'B', 100, 5000)));
  CHECK_THROWS(BookError, "too large", fast.apply(replace(1, 5, ~0ull, 100, 5000)));
  CHECK_THROWS(BookError, "unknown", fast.apply(erase(1, REF_LIMIT + 5)));
  CHECK(side(fast, 1, 'B') == (Quotes{{5000, 1, 100}}) && fast.book.orders().size() == 1);
  CHECK_THROWS(std::invalid_argument, "power of two", OrderTable(100));
  CHECK_THROWS(std::invalid_argument, "power of two", OrderTable(8));
}

int main(int argc, char** argv) {
  uint64_t seed = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 1;
  int steps = argc > 2 ? std::atoi(argv[2]) : 10000;
  by_hand<Fast>();
  by_hand<Reference>();
  refused<Fast>();
  refused<Reference>();
  extreme_values<Fast>();
  extreme_values<Reference>();
  large_numbers();
  table();
  uint64_t next[4] = {100, 5001, 90002, 700003};
  random_stream(seed, steps, [&](auto& random) { return next[random() % 4] += 4; });               // as at Nasdaq
  random_stream(seed + 1, steps, [&](auto& random) { return random() % 50000 * (1 << 25); });      // far apart
  random_stream(seed + 2, steps, [&](auto& random) { return random() % REF_LIMIT; });              // anything
  random_stream(seed + 3, steps, [&](auto& random) { return random() % 2000; });                   // often in use
  return report("test_books");
}
