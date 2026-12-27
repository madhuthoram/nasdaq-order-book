// Other ways to build the two parts of the fast book. They exist only to measure what each design choice is worth.
#pragma once
#include <map>
#include <memory>
#include <unordered_map>

#include "fast_book.hpp"

// ---------------------------------------------------------------- order tables

class StdOrders {  // the standard hash table: one block of memory per order
 public:
  StdOrders() = default;
  explicit StdOrders(size_t slots) { map_.reserve(slots / 2); }  // room for as many orders as OrderTable(slots)
  Order* find(uint64_t ref) {
    auto it = map_.find(ref);
    return it == map_.end() ? nullptr : &it->second;
  }
  void insert(const Order& o) { map_.emplace(o.ref, o); }
  void erase(Order* o) { map_.erase(o->ref); }
  size_t size() const { return map_.size(); }

 private:
  std::unordered_map<uint64_t, Order> map_;
};

// OrderTable with other choices of the home slot and of the size of an order.
//   GROUP = how many neighbours of a series stay together: 1 scatters every single order, as textbooks advise.
//   GROUP = 0 does not scatter at all: the home slot is just the last bits of the order number.
struct WideOrder : Order {  // 24 bytes, as with one plain field for each value
  uint64_t unused;
};
template <int GROUP, class Slot = Order>
class HashOrders {
 public:
  Order* find(uint64_t ref) {
    for (size_t i = home(ref);; i = next(i)) {
      if (slots_[i].shares == 0) return nullptr;
      if (slots_[i].ref == ref) return &slots_[i];
    }
  }
  void insert(const Order& order) {
    if (++used_ * 2 > slots_.size()) {
      std::vector<Slot> old(slots_.size() * 2);
      old.swap(slots_);
      for (const Slot& o : old) if (o.shares) place(o);
    }
    place(order);
  }
  void erase(Order* order) {
    --used_;
    size_t hole = size_t(static_cast<Slot*>(order) - slots_.data());
    for (size_t i = next(hole); slots_[i].shares != 0; i = next(i))
      if (((i - home(slots_[i].ref)) & mask()) >= ((i - hole) & mask())) slots_[hole] = slots_[i], hole = i;
    slots_[hole].shares = 0;
  }
  size_t size() const { return used_; }

 private:
  size_t mask() const { return slots_.size() - 1; }
  size_t next(size_t i) const { return (i + 1) & mask(); }
  size_t home(uint64_t ref) const {
    if constexpr (GROUP == 0) return ref & mask();
    else {
      uint64_t position = ref / 4, group = position / GROUP * 4 + ref % 4;
      int group_bits = std::countr_zero(slots_.size()) - std::countr_zero(unsigned(GROUP));
      return (group * 0x9E3779B97F4A7C15u >> (64 - group_bits)) * GROUP + position % GROUP;
    }
  }
  void place(const Order& order) {
    size_t i = home(order.ref);
    while (slots_[i].shares != 0) i = next(i);
    static_cast<Order&>(slots_[i]) = order;
  }
  std::vector<Slot> slots_ = std::vector<Slot>(1 << 16);
  size_t used_ = 0;
};

// No hashing at all: the order number is an index into a huge array, of which only the pages in use exist.
// Each of the four series gets its own pages.
class PagedOrders {
 public:
  Order* find(uint64_t ref) {
    size_t p = page(ref);
    if (p >= pages_.size() || !pages_[p]) return nullptr;
    Order* o = &pages_[p]->orders[slot(ref)];
    return o->shares ? o : nullptr;
  }
  void insert(const Order& o) {
    size_t p = page(o.ref);
    if (p >= pages_.size()) pages_.resize(p + 1 + p / 2);
    if (!pages_[p]) pages_[p] = std::make_unique<Page>();
    pages_[p]->orders[slot(o.ref)] = o;
    pages_[p]->used++;
    ++used_;
  }
  void erase(Order* o) {
    size_t p = page(o->ref);
    o->shares = 0;
    --used_;
    if (--pages_[p]->used == 0) pages_[p].reset();
  }
  size_t size() const { return used_; }

 private:
  static constexpr int BITS = 10;
  struct Page {
    Order orders[1 << BITS] = {};
    int used = 0;
  };
  static size_t page(uint64_t ref) { return (ref >> (BITS + 2)) * 4 + (ref & 3); }
  static size_t slot(uint64_t ref) { return (ref >> 2) & ((1 << BITS) - 1); }
  std::vector<std::unique_ptr<Page>> pages_;
  size_t used_ = 0;
};

// ---------------------------------------------------------------- price levels

class StdLadder {  // the standard sorted map: one block of memory per price
 public:
  void add(uint32_t key, uint32_t shares) {
    auto& level = map_[key];
    level.orders++;
    level.shares += shares;
  }
  void take(uint32_t key, uint32_t shares, bool order_is_gone) {
    auto level = map_.find(key);
    level->second.shares -= shares;
    level->second.orders -= order_is_gone;
    if (level->second.orders == 0) map_.erase(level);
  }
  std::vector<Ladder::Level> levels() const {
    std::vector<Ladder::Level> out;
    for (auto& [key, level] : map_) out.push_back({key, level.orders, level.shares});
    return out;
  }

 private:
  struct Level { uint32_t orders = 0; uint64_t shares = 0; };
  std::map<uint32_t, Level> map_;
};

// A sorted array like Ladder, but with another way to search or another direction.
enum class Search { STEPS, BINARY, BEST_FIRST };
template <Search HOW>
class ArrayLadder {
 public:
  using Level = Ladder::Level;
  void add(uint32_t key, uint32_t shares) {
    auto it = find(key);
    if (it != v_.end() && it->key == key) it->orders++, it->shares += shares;
    else v_.insert(it, {key, 1, shares});
  }
  void take(uint32_t key, uint32_t shares, bool order_is_gone) {
    auto it = find(key);
    it->shares -= shares;
    it->orders -= order_is_gone;
    if (it->orders == 0) v_.erase(it);
  }
  std::vector<Level> levels() const {
    auto out = v_;
    if (HOW == Search::BEST_FIRST) std::ranges::reverse(out);
    return out;
  }

 private:
  std::vector<Level>::iterator find(uint32_t key) {  // the level with this key, or where it belongs
    auto worse = [](const Level& level, uint32_t k) { return level.key < k; };
    if (HOW == Search::BINARY) return std::lower_bound(v_.begin(), v_.end(), key, worse);
    if (HOW == Search::BEST_FIRST) {
      auto it = v_.begin();
      while (it != v_.end() && it->key > key) ++it;
      return it;
    }
    auto it = v_.end();
    while (it != v_.begin() && (it - 1)->key >= key) --it;
    return it;
  }
  std::vector<Level> v_;
};
