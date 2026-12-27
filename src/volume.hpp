// Counts traded shares per stock, by the rules of the specification:
//   E always counts. C counts only if it is printable. The others are part of an auction and come again inside Q, or
//   are the second report of a trade that is counted already (check.hpp verifies that it is always one of these).
//   P (hidden orders) and Q (auctions) count. B takes one earlier trade back.
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

#include "itch.hpp"

class Volume : public itch::Ignore {
 public:
  using Ignore::on;
  struct Stock {
    itch::Text<8> symbol{};
    bool test = false;           // one of Nasdaq's own test stocks, not a real one
    uint64_t displayed = 0;      // E
    uint64_t other_price = 0;    // C, printable
    uint64_t hidden = 0;         // P
    uint64_t auctions = 0;       // Q
    uint64_t broken = 0;         // B
    uint64_t not_printable = 0;  // C that must not be counted, kept for the report
    uint64_t trades = 0;         // number of counted trades
    uint32_t official_close = 0; // price of the closing auction, 0 if there was none
    uint64_t total() const { return displayed + other_price + hidden + auctions - broken; }
  };

  void on(const itch::Directory& m) {
    stocks[m.stock].symbol = m.symbol;
    stocks[m.stock].test = m.authenticity == 'T';
  }
  void on(const itch::Executed& m) { count(stocks[m.stock].displayed, m.stock, m.match, m.shares); }
  void on(const itch::ExecutedAt& m) {
    if (m.printable == 'Y') count(stocks[m.stock].other_price, m.stock, m.match, m.shares);
    else stocks[m.stock].not_printable += m.shares;
  }
  void on(const itch::Trade& m) { count(stocks[m.stock].hidden, m.stock, m.match, m.shares); }
  void on(const itch::Cross& m) {
    if (m.type == 'C') stocks[m.stock].official_close = m.price;
    if (m.shares) count(stocks[m.stock].auctions, m.stock, m.match, m.shares);
  }
  void on(const itch::BrokenTrade& m) { broken_.push_back(m.match); }

  void merge(const Volume& other) {  // of other stocks, before finish()
    for (size_t i = 0; i < stocks.size(); ++i)
      if (other.stocks[i].symbol.c[0] || other.stocks[i].trades) stocks[i] = other.stocks[i];
    trades_.insert(trades_.end(), other.trades_.begin(), other.trades_.end());
    broken_.insert(broken_.end(), other.broken_.begin(), other.broken_.end());
  }

  // Call once after the last message: takes broken trades back. Returns the numbers that no counted trade has.
  std::vector<uint64_t> finish() {
    std::ranges::sort(trades_, {}, &Trade::match);
    std::vector<uint64_t> missing;
    for (uint64_t match : broken_) {
      auto trade = std::ranges::lower_bound(trades_, match, {}, &Trade::match);
      if (trade == trades_.end() || trade->match != match) { missing.push_back(match); continue; }
      if (trade->broken) continue;  // a second B for the same trade must not count twice
      trade->broken = true;
      stocks[trade->stock].broken += trade->shares;
      stocks[trade->stock].trades--;
    }
    return missing;
  }

  // After finish(): was there a counted trade with this number, stock and size?
  bool counted(uint64_t match, uint16_t stock, uint64_t shares) const {
    auto trade = std::ranges::lower_bound(trades_, match, {}, &Trade::match);
    return trade != trades_.end() && trade->match == match && trade->stock == stock && trade->shares == shares;
  }

  size_t repeated_match_numbers() const {  // after finish(); should be 0
    size_t n = 0;
    for (size_t i = 1; i < trades_.size(); ++i) n += trades_[i].match == trades_[i - 1].match;
    return n;
  }
  size_t broken_trades() const { return broken_.size(); }

  std::vector<Stock> stocks = std::vector<Stock>(65536);

 private:
  struct Trade {
    uint64_t match, shares;
    uint16_t stock;
    bool broken;
  };
  void count(uint64_t& total, uint16_t stock, uint64_t match, uint64_t shares) {
    total += shares;
    stocks[stock].trades++;
    trades_.push_back({match, shares, stock, false});
  }
  std::vector<Trade> trades_;
  std::vector<uint64_t> broken_;
};
