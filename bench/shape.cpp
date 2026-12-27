// Facts about the day that explain the design of the fast book. This counts things; it measures no time.
//   build/shape FILE
#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <unordered_map>

#include "fast_book.hpp"
#include "itch.hpp"

struct Shape : itch::Ignore {
  using Ignore::on;
  struct Live { uint64_t born; uint32_t shares; char side; };
  FastBook book;
  std::unordered_map<uint64_t, Live> live;
  std::unordered_map<uint64_t, int> pages;  // orders alive in each page of 1024 neighbours of one series
  std::vector<uint64_t> age = std::vector<uint64_t>(1'000'001), steps = std::vector<uint64_t>(20'000);
  std::vector<Quote> levels = std::vector<Quote>(20'000);
  uint64_t orders = 0, changes = 0, highest = 0;
  size_t most_live = 0, most_pages = 0, deepest = 0;

  void born(uint64_t ref, uint32_t shares, char side) {
    live[ref] = {orders++, shares, side};
    pages[page(ref)]++;
    highest = std::max(highest, ref);
    most_live = std::max(most_live, live.size());
    most_pages = std::max(most_pages, pages.size());
  }
  void gone(uint64_t ref) {
    auto order = live.find(ref);
    age[std::min<uint64_t>(orders - order->second.born - 1, 1'000'000)]++;
    live.erase(order);
    if (--pages[page(ref)] == 0) pages.erase(page(ref));
  }
  void less(uint64_t ref, uint32_t shares) {
    if (live[ref].shares == shares) gone(ref);
    else live[ref].shares -= shares;
  }
  static uint64_t page(uint64_t ref) { return ref / 4096 * 4 + ref % 4; }

  // How many better prices are on this side? Looked up for every 16th new order, to save time.
  void better_prices(uint16_t stock, char side, uint32_t price) {
    if (++changes % 16) return;
    size_t n = book.top(stock, side, levels), i = 0;
    while (i < n && (side == 'B' ? levels[i].price > price : levels[i].price < price)) ++i;
    steps[i]++;
    deepest = std::max(deepest, n);
  }

  void on(const itch::Add& m) {
    better_prices(m.stock, m.side, m.price);
    book.on(m);
    born(m.ref, m.shares, m.side);
  }
  void on(const itch::Executed& m) { book.on(m); less(m.ref, m.shares); }
  void on(const itch::ExecutedAt& m) { book.on(m); less(m.ref, m.shares); }
  void on(const itch::Cancel& m) { book.on(m); less(m.ref, m.shares); }
  void on(const itch::Delete& m) { book.on(m); gone(m.ref); }
  void on(const itch::Replace& m) {
    char side = live[m.old_ref].side;
    better_prices(m.stock, side, m.price);
    book.on(m);
    gone(m.old_ref);
    born(m.new_ref, m.shares, side);
  }
};

int main(int argc, char** argv) {
  if (argc != 2) return std::fputs("usage: shape FILE\n", stderr), 2;
  Shape s;
  try {
    itch::read_file(argv[1], [&](const uint8_t* m) { itch::decode(m, s); });
  } catch (const std::exception& e) {
    return std::fprintf(stderr, "error: %s\n", e.what()), 1;
  }
  std::printf("orders %" PRIu64 "\nhighest order number %" PRIu64 "\nmost orders alive at one time %zu\n", s.orders, s.highest,
              s.most_live);
  std::printf("most price levels on one side of a stock %zu\n", s.deepest);
  std::printf("most pages of 1024 orders with at least one alive %zu = %.0f MB\n", s.most_pages, double(s.most_pages) * 1024 * 16 / 1e6);
  auto percentiles = [](const std::vector<uint64_t>& count, const char* what) {
    uint64_t total = 0, seen = 0;
    for (uint64_t n : count) total += n;
    size_t i = 0;
    for (int percent : {25, 50, 75, 90, 95, 99}) {
      while (seen * 100 < total * uint64_t(percent)) seen += count[i++];
      std::printf("%d%% %s %s%zu\n", percent, what, i == count.size() ? "at least " : "", i ? i - 1 : 0);
    }
  };
  percentiles(s.age, "of orders are gone before this many newer ones came:");
  percentiles(s.steps, "of new orders have at most this many better prices on their side:");
  uint64_t near = 0, all = 0;
  for (size_t i = 0; i < s.steps.size(); ++i) all += s.steps[i], near += i < 16 ? s.steps[i] : 0;
  std::printf("new orders with fewer than 16 better prices: %.1f%%\n", 100.0 * double(near) / double(all));
}
