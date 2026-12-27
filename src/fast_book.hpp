// The fast book. Three ideas do most of the work (bench/ measures them):
//
// 1. All orders live in one flat table, 16 bytes each, instead of one small block of memory per order.
// 2. An order's place in the table is scattered by a hash of its number, 8 neighbours at a time, so that searches stay
//    short. Scattering is a must. The 8 share a cache line, which gained nothing clear in the end (see the README).
// 3. The price levels of a side are a sorted array with the best price at the END. Most changes happen near the
//    best price, so the search starts at the end, and inserting moves only a few entries.
#pragma once
#include <algorithm>
#include <bit>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include "itch.hpp"
#include "quote.hpp"

struct Order {
  uint64_t ref : 47;  // order number; on a real day they reach about 300 million
  uint64_t stock : 16;
  uint64_t sell : 1;
  uint32_t price;
  uint32_t shares;  // 0 = this slot of the table is empty
};
static_assert(sizeof(Order) == 16);
constexpr uint64_t REF_LIMIT = uint64_t(1) << 47;

// Hash table with open addressing: an order sits in its home slot, or in the next free slot after it.
class OrderTable {
 public:
  explicit OrderTable(size_t slots = 1 << 16) : slots_(slots) {
    if (slots < 16 || !std::has_single_bit(slots)) throw std::invalid_argument("slots must be a power of two, at least 16");
  }

  Order* find(uint64_t ref) {
    for (size_t i = home(ref);; i = next(i)) {
      if (slots_[i].shares == 0) return nullptr;
      if (slots_[i].ref == ref) return &slots_[i];
    }
  }

  void insert(const Order& order) {
    if (++used_ * 2 > slots_.size()) grow();
    place(order);
  }

  // Empties the slot, then moves later orders back so that no order is cut off from its home slot.
  void erase(Order* order) {
    --used_;
    size_t hole = size_t(order - slots_.data());
    for (size_t i = next(hole); slots_[i].shares != 0; i = next(i)) {
      size_t from_home = (i - home(slots_[i].ref)) & mask();
      size_t from_hole = (i - hole) & mask();
      if (from_home >= from_hole) {  // its home is at or before the hole, so it may move there
        slots_[hole] = slots_[i];
        hole = i;
      }
    }
    slots_[hole].shares = 0;
  }

  void prefetch(uint64_t ref) const { __builtin_prefetch(&slots_[home(ref)]); }
  size_t size() const { return used_; }
  template <class F> void for_each(F&& f) const {
    for (const Order& o : slots_) if (o.shares) f(o);
  }

 private:
  size_t mask() const { return slots_.size() - 1; }
  size_t next(size_t i) const { return (i + 1) & mask(); }

  // Order numbers come in 4 interleaved series: 5, 9, 13, ... is one of them. 8 neighbours of a series form a group
  // and stay together. The groups are scattered over the table: multiplying by a large odd number and keeping the
  // top bits is a common way to do that. Any other order numbers work too, only not as fast.
  size_t home(uint64_t ref) const {
    uint64_t series = ref % 4, position = ref / 4;
    uint64_t group = position / 8 * 4 + series;
    int group_bits = std::countr_zero(slots_.size()) - 3;  // the table has room for 2^group_bits groups
    return (group * 0x9E3779B97F4A7C15u >> (64 - group_bits)) * 8 + position % 8;
  }

  void place(const Order& order) {
    size_t i = home(order.ref);
    while (slots_[i].shares != 0) i = next(i);
    slots_[i] = order;
  }

  void grow() {
    std::vector<Order> old(slots_.size() * 2);
    old.swap(slots_);
    for (const Order& o : old) if (o.shares) place(o);
  }

  std::vector<Order> slots_;
  size_t used_ = 0;
};

// The price levels of one side of one stock, worst price first, best price last.
class Ladder {
 public:
  struct Level {
    uint32_t key;  // higher key = better price
    uint32_t orders;
    uint64_t shares;
  };

  void add(uint32_t key, uint32_t shares) {
    auto level = find(key);
    if (level != levels_.end() && level->key == key) {
      level->orders++;
      level->shares += shares;
    } else {
      levels_.insert(level, {key, 1, shares});
    }
  }

  void take(uint32_t key, uint32_t shares, bool order_is_gone) {
    auto level = find(key);
    level->shares -= shares;
    level->orders -= order_is_gone;
    if (level->orders == 0) levels_.erase(level);
  }

  const std::vector<Level>& levels() const { return levels_; }

 private:
  // The level with this key, or the place where it belongs: a few steps from the best price, then a binary search
  // for the minority of orders that are far away from it.
  std::vector<Level>::iterator find(uint32_t key) {
    auto at = levels_.end();
    for (int steps = 0; at != levels_.begin() && std::prev(at)->key >= key; --at)
      if (++steps > 16)
        return std::lower_bound(levels_.begin(), at, key, [](const Level& level, uint32_t k) { return level.key < k; });
    return at;
  }
  std::vector<Level> levels_;
};

template <class Orders, class Prices>
class Book : public itch::Ignore {
 public:
  using Ignore::on;
  Book() = default;
  explicit Book(size_t order_slots) : orders_(order_slots) {}  // a table that is large enough never stops to grow

  void on(const itch::Add& m) {
    if (m.side != 'B' && m.side != 'S') fail("side is neither B nor S, order ", m.ref);
    check_new(m.ref, m.shares);
    insert({m.ref, m.stock, m.side == 'S', m.price, m.shares});
  }
  void on(const itch::Executed& m) { reduce(m.stock, m.ref, m.shares); }
  void on(const itch::ExecutedAt& m) { reduce(m.stock, m.ref, m.shares); }
  void on(const itch::Cancel& m) { reduce(m.stock, m.ref, m.shares); }
  void on(const itch::Delete& m) { remove(find(m.stock, m.ref)); }
  void on(const itch::Replace& m) {  // keeps stock and side, everything else is new
    Order* old = find(m.stock, m.old_ref);
    bool sell = old->sell;
    check_new(m.new_ref, m.shares);
    remove(old);
    insert({m.new_ref, m.stock, sell, m.price, m.shares});
  }

  // Fills `out` with the best prices of one side and returns how many there are.
  size_t top(uint16_t stock, char side, std::span<Quote> out) const {
    bool sell = side == 'S';
    const auto& levels = sides_[index(stock, sell)].levels();
    size_t n = std::min(out.size(), levels.size());
    for (size_t i = 0; i < n; ++i) {
      const auto& level = levels[levels.size() - 1 - i];
      out[i] = {key(sell, level.key), level.orders, level.shares};
    }
    return n;
  }

  // All orders at one price together; 0 orders if nobody is there.
  Quote at(uint16_t stock, char side, uint32_t price) const {
    const auto& levels = sides_[index(stock, side == 'S')].levels();
    auto level = std::ranges::lower_bound(levels, key(side == 'S', price), {}, &Ladder::Level::key);
    if (level == levels.end() || level->key != key(side == 'S', price)) return {price, 0, 0};
    return {price, level->orders, level->shares};
  }

  void prefetch(uint64_t ref) const { orders_.prefetch(ref); }  // only for an experiment in bench/
  size_t depth(uint16_t stock, char side) const { return sides_[index(stock, side == 'S')].levels().size(); }
  const Orders& orders() const { return orders_; }

 private:
  // Turns a price into a number that is higher when the price is better, so that both sides share one code path.
  // For sellers lower is better, so all bits are flipped. Doing it twice gives the price back.
  static uint32_t key(bool sell, uint32_t price) { return sell ? ~price : price; }
  static size_t index(uint64_t stock, bool sell) { return stock * 2 + sell; }

  void insert(const Order& o) {
    orders_.insert(o);
    sides_[index(o.stock, o.sell)].add(key(o.sell, o.price), o.shares);
  }

  void remove(Order* o) {
    sides_[index(o->stock, o->sell)].take(key(o->sell, o->price), o->shares, true);
    orders_.erase(o);
  }

  void reduce(uint16_t stock, uint64_t ref, uint32_t shares) {
    Order* o = find(stock, ref);
    if (shares == o->shares) return remove(o);
    if (shares == 0 || shares > o->shares) fail("cannot take that many shares from order ", ref);
    o->shares -= shares;
    sides_[index(o->stock, o->sell)].take(key(o->sell, o->price), shares, false);
  }

  Order* find(uint16_t stock, uint64_t ref) {
    Order* o = orders_.find(ref);
    if (!o) fail("unknown order ", ref);
    if (o->stock != stock) fail("another stock owns order ", ref);
    return o;
  }

  void check_new(uint64_t ref, uint32_t shares) {
    if (ref >= REF_LIMIT) fail("too large: order number ", ref);
    if (shares == 0) fail("0 shares in new order ", ref);
    if (orders_.find(ref)) fail("already in use: order number ", ref);
  }

  [[noreturn, gnu::noinline, gnu::cold]] static void fail(const char* what, uint64_t ref) {
    throw BookError(what + std::to_string(ref));
  }

  Orders orders_;
  std::vector<Prices> sides_ = std::vector<Prices>(65536 * 2);  // two per possible stock number
};

using FastBook = Book<OrderTable, Ladder>;
