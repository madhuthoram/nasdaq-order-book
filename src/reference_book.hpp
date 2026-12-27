// The simple book. It is written to be obviously right, not fast, and is used to check FastBook.
//
// It keeps every single order under its price and never stores a total: totals are counted from the orders each
// time. It also reads the message bytes itself, so that a mistake in itch.hpp cannot hide in both books.
#pragma once
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <unordered_map>

#include "quote.hpp"

class ReferenceBook {
 public:
  // Orders at one price: order number -> shares. Nasdaq fills the lowest number first (check.hpp verifies it).
  using Queue = std::map<uint64_t, uint32_t>;
  using Prices = std::map<uint32_t, Queue>;  // lowest price first
  struct Stock {
    Prices buy, sell;
  };
  struct Place {  // where to find an order
    uint16_t stock;
    char side;
    uint32_t price;
  };

  void apply(std::span<const uint8_t> message) {
    auto number = [&](size_t offset, size_t length) {
      uint64_t value = 0;
      for (uint8_t byte : message.subspan(offset, length)) value = value * 256 + byte;
      return value;
    };
    uint16_t stock = uint16_t(number(1, 2));
    uint64_t order = message.size() >= 19 ? number(11, 8) : 0;

    switch (message[0]) {
      case 'A': case 'F':
        add(stock, char(message[19]), order, uint32_t(number(20, 4)), uint32_t(number(32, 4)));
        break;
      case 'E': case 'C': case 'X':
        reduce(stock, order, uint32_t(number(19, 4)));
        break;
      case 'D':
        remove(find(stock, order));
        break;
      case 'U': {
        auto old = find(stock, order);
        char side = old->second.side;
        uint64_t new_order = number(19, 8);
        uint32_t shares = uint32_t(number(27, 4)), price = uint32_t(number(31, 4));
        check_new(side, new_order, shares);
        remove(old);
        add(stock, side, new_order, shares, price);
        break;
      }
    }
  }

  // Fills `out` with the best prices of one side and returns how many there are.
  size_t top(uint16_t stock, char side, std::span<Quote> out) const {
    auto found = stocks_.find(stock);
    if (found == stocks_.end()) return 0;
    size_t n = 0;
    auto take = [&](const auto& level) {
      Quote q{level.first, 0, 0};
      for (const auto& [order, shares] : level.second) q.orders++, q.shares += shares;
      out[n++] = q;
    };
    if (side == 'B') {
      for (auto it = found->second.buy.rbegin(); it != found->second.buy.rend() && n < out.size(); ++it) take(*it);
    } else {
      for (auto it = found->second.sell.begin(); it != found->second.sell.end() && n < out.size(); ++it) take(*it);
    }
    return n;
  }

  // All orders at one price together; 0 orders if nobody is there.
  Quote at(uint16_t stock, char side, uint32_t price) const {
    Quote q{price, 0, 0};
    auto found = stocks_.find(stock);
    if (found == stocks_.end()) return q;
    const Prices& prices = side == 'B' ? found->second.buy : found->second.sell;
    if (auto queue = prices.find(price); queue != prices.end())
      for (const auto& [order, shares] : queue->second) q.orders++, q.shares += shares;
    return q;
  }
  size_t depth(uint16_t stock, char side) const {
    auto found = stocks_.find(stock);
    return found == stocks_.end() ? 0 : side == 'B' ? found->second.buy.size() : found->second.sell.size();
  }

  const std::unordered_map<uint64_t, Place>& orders() const { return orders_; }
  const std::map<uint16_t, Stock>& stocks() const { return stocks_; }

 private:
  Prices& prices(uint16_t stock, char side) { return side == 'B' ? stocks_[stock].buy : stocks_[stock].sell; }

  std::unordered_map<uint64_t, Place>::iterator find(uint16_t stock, uint64_t order) {
    auto found = orders_.find(order);
    if (found == orders_.end()) throw BookError("unknown order " + std::to_string(order));
    if (found->second.stock != stock) throw BookError("order " + std::to_string(order) + " belongs to another stock");
    return found;
  }

  void check_new(char side, uint64_t order, uint32_t shares) const {
    if (side != 'B' && side != 'S') throw BookError("side is neither B nor S");
    if (shares == 0) throw BookError("new order with 0 shares");
    if (orders_.contains(order)) throw BookError("order number " + std::to_string(order) + " is already in use");
  }

  void add(uint16_t stock, char side, uint64_t order, uint32_t shares, uint32_t price) {
    check_new(side, order, shares);
    prices(stock, side)[price][order] = shares;
    orders_[order] = {stock, side, price};
  }

  void reduce(uint16_t stock, uint64_t order, uint32_t shares) {
    auto found = find(stock, order);
    uint32_t& left = prices(stock, found->second.side).at(found->second.price).at(order);
    if (shares == 0 || shares > left)
      throw BookError("cannot take " + std::to_string(shares) + " shares from order " + std::to_string(order) +
                      ", which has " + std::to_string(left));
    left -= shares;
    if (left == 0) remove(found);
  }

  void remove(std::unordered_map<uint64_t, Place>::iterator found) {
    const Place& place = found->second;
    Prices& side = prices(place.stock, place.side);
    Queue& queue = side.at(place.price);
    queue.erase(found->first);
    if (queue.empty()) side.erase(place.price);
    orders_.erase(found);
  }

  std::unordered_map<uint64_t, Place> orders_;
  std::map<uint16_t, Stock> stocks_;
};
