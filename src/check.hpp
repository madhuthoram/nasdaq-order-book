// Runs both books side by side over a whole day and tries to catch them being wrong.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "fast_book.hpp"
#include "itch.hpp"
#include "reference_book.hpp"
#include "volume.hpp"

struct CheckFailed : std::runtime_error {
  using runtime_error::runtime_error;
};

template <class Fast>  // the tests put broken books here, to see that the checks notice
class CheckerFor : public itch::Ignore {
 public:
  using Ignore::on;
  static constexpr size_t TOP = 5;  // levels per side that are compared after every order message

  // A time during which the best buy price was at or above the best sell price.
  struct Crossed {
    uint16_t stock;
    char phase, state;           // of the day and of the stock, when it began
    uint64_t start, end;         // nanoseconds since midnight
    uint64_t since_state_change; // how long the stock had been in this state
    uint32_t bid, ask;           // when it began
    uint64_t messages;           // messages that changed this stock while it lasted
  };
  // Do trades hit the order that should be first in line: best price, then lowest order number?
  struct Priority {
    uint64_t trades = 0, not_best_price = 0, not_first = 0;
    void add(const Priority& p) { trades += p.trades, not_best_price += p.not_best_price, not_first += p.not_first; }
  };

  // Stocks do not depend on each other, so several checkers can share the work: each one reads the whole file, but
  // looks only at its own stocks and at messages for all stocks (these have stock number 0).
  explicit CheckerFor(int part = 0, int parts = 1) : part_(part), parts_(parts) {}

  void message(const uint8_t* m) {
    itch::Header h = itch::head(m);
    char type = char(m[0]);
    count[type]++;
    messages++;
    if (h.time < now_) time_went_back++;
    now_ = h.time;
    last_type_ = type;
    if (h.stock == 0 || h.stock % parts_ == part_) mine(h, type, m);
    if (messages % full_comparison_every == 0) compare_everything();
  }

  void end_of_file(bool allow_partial) {
    compare_everything();
    if (!allow_partial && (last_type_ != 'S' || phase_ != 'C'))
      throw CheckFailed("the day is not complete: the last message is not End of Messages");
    for (auto& [stock, episode] : open_) close(episode);
    orders_left = fast_.orders().size();
  }

  // Adds what another part has found. Afterwards only the numbers below are valid, not the books.
  void merge(const CheckerFor& other) {
    comparisons += other.comparisons;
    orders_left += other.orders_left;
    unknown_stock += other.unknown_stock;
    wrong_symbol += other.wrong_symbol;
    other_price_not_better += other.other_price_not_better;
    continuous.add(other.continuous);
    continuous_other_price.add(other.continuous_other_price);
    crossed.insert(crossed.end(), other.crossed.begin(), other.crossed.end());
    not_printable_.insert(not_printable_.end(), other.not_printable_.begin(), other.not_printable_.end());
    for (const auto& [stock, auctions] : other.auctions_) auctions_[stock] = auctions;
    for (size_t i = 0; i < fingerprint.size(); ++i)
      if (int(i) % parts_ == other.part_) fingerprint[i] = other.fingerprint[i];
    volume.merge(other.volume);
  }

  void finish() {  // once, after all parts are merged
    std::vector<uint64_t> missing = volume.finish();
    for (uint64_t match : missing)
      (std::ranges::count(not_printable_, match, &NotPrintable::match) ? broken_in_auction : broken_not_found)++;
    explain_not_printable();
    // By stock too, so that the result does not depend on the number of parts when two episodes start at the same moment.
    std::ranges::stable_sort(crossed, {}, [](const Crossed& c) { return std::pair(c.start, c.stock); });
  }

  // --- what was seen
  uint64_t messages = 0, comparisons = 0, full_comparisons = 0;
  uint64_t time_went_back = 0, unknown_stock = 0, wrong_symbol = 0, broken_not_found = 0, broken_in_auction = 0;
  uint64_t orders_left = 0, full_comparison_every = 10'000'000;
  uint64_t other_price_not_better = 0;
  uint64_t second_reports = 0, auction_trades = 0, not_explained = 0, auction_too_small = 0, farthest_from_auction = 0;
  std::map<char, uint64_t> count;
  std::vector<Crossed> crossed;
  Priority continuous, continuous_other_price;
  std::vector<uint64_t> fingerprint = std::vector<uint64_t>(65536, 14695981039346656037u);
  Volume volume;

  const Fast& fast() const { return fast_; }
  const ReferenceBook& reference() const { return reference_; }

  // --- messages
  void on(const itch::SystemEvent& m) {
    phase_ = m.event;
    std::vector<uint16_t> stocks;
    for (const auto& [stock, episode] : open_) stocks.push_back(stock);
    for (uint16_t stock : stocks) watch_crossed(stock);  // ends the episode and starts one in the new phase
  }
  void on(const itch::TradingAction& m) {
    state_[m.stock] = {m.state, m.time};
    watch_crossed(m.stock);
  }
  void on(const itch::Cancel& m) { touches(m.ref); }
  void on(const itch::Delete& m) { touches(m.ref); }
  void on(const itch::Replace& m) {
    touches(m.old_ref);
    if (!touched_.empty()) touched_.push_back({touched_[0].side, m.price});
  }
  void on(const itch::Add& m) {
    touched_.push_back({m.side, m.price});
    const itch::Text<8>& known = volume.stocks[m.stock].symbol;
    if (known.c[0] == 0) unknown_stock++;
    else if (known.str() != m.symbol.str()) wrong_symbol++;
  }
  void on(const itch::Executed& m) {
    touches(m.ref);
    check_priority(continuous, m.stock, m.ref);
  }
  void on(const itch::ExecutedAt& m) {
    touches(m.ref);
    auto found = reference_.orders().find(m.ref);
    if (found == reference_.orders().end()) return;  // the book itself will report this
    const auto& place = found->second;
    if (m.printable == 'Y') {
      check_priority(continuous_other_price, m.stock, m.ref);
      // The order was ready to trade at a better price than it showed: buyers paid more, sellers took less.
      if (place.side == 'B' ? m.price <= place.price : m.price >= place.price) other_price_not_better++;
    } else {
      not_printable_.push_back({m.match, m.time, m.shares, m.stock, place.side == 'S'});
    }
  }
  void on(const itch::Cross& m) { auctions_[m.stock].push_back({m.time, m.shares, {}}); }

 private:
  void mine(const itch::Header& h, char type, const uint8_t* m) {
    touched_.clear();
    itch::decode(m, *this);  // the checks that need the book as it was before this message
    itch::decode(m, volume);
    if (std::string_view("AFECXDU").find(type) != std::string_view::npos) {
      itch::decode(m, fast_);
      reference_.apply({m, itch::LENGTH[m[0]]});
      compare(h.stock);
      watch_crossed(h.stock);
    }
  }

  struct State {
    char state = '?';
    uint64_t since = 0;
  };

  struct NotPrintable {
    uint64_t match, time;
    uint32_t shares;
    uint16_t stock;
    bool sell;
  };
  struct Auction {
    uint64_t time, shares;
    uint64_t displayed[2];  // shares that displayed buy and sell orders gave to it
  };

  // Trades that must not be counted have to be counted somewhere else: either the same trade was already reported
  // for the order on the other side, or it is part of an auction of this stock at (almost) the same time. Every
  // auctioned share has one buyer and one seller, so on each side the displayed orders cannot give more than the total.
  void explain_not_printable() {
    for (const NotPrintable& t : not_printable_) {
      if (volume.counted(t.match, t.stock, t.shares)) { second_reports++; continue; }
      auto distance = [&](const Auction& a) { return a.time > t.time ? a.time - t.time : t.time - a.time; };
      auto& auctions = auctions_[t.stock];
      auto nearest = std::ranges::min_element(auctions, {}, distance);
      if (nearest == auctions.end() || distance(*nearest) > 10'000'000) { not_explained++; continue; }  // 10 ms
      auction_trades++;
      farthest_from_auction = std::max(farthest_from_auction, distance(*nearest));
      nearest->displayed[t.sell] += t.shares;
    }
    for (const auto& [stock, auctions] : auctions_)
      for (const Auction& a : auctions) auction_too_small += std::max(a.displayed[0], a.displayed[1]) > a.shares;
  }

  void check_priority(Priority& p, uint16_t stock, uint64_t ref) {
    if (phase_ != 'Q' || state_[stock].state != 'T') return;
    auto found = reference_.orders().find(ref);
    if (found == reference_.orders().end() || found->second.stock != stock) return;  // the book itself will report this
    const auto& place = found->second;
    const auto& levels = reference_.stocks().at(stock);
    const auto& best = place.side == 'B' ? *levels.buy.rbegin() : *levels.sell.begin();
    p.trades++;
    if (best.first != place.price) p.not_best_price++;
    else if (best.second.begin()->first != ref) p.not_first++;
  }

  // Remembers the price level that a message is going to change.
  void touches(uint64_t ref) {
    auto order = reference_.orders().find(ref);
    if (order != reference_.orders().end()) touched_.push_back({order->second.side, order->second.price});
  }

  // After every order message: the best levels, the number of levels, and the levels that the message has changed,
  // however far from the best price they are.
  void compare(uint16_t stock) {
    auto fail = [&](char side) {
      throw CheckFailed("the books disagree after message " + std::to_string(messages) + ", stock " +
                        std::to_string(stock) + ", side " + side);
    };
    for (auto [side, price] : touched_)
      if (fast_.at(stock, side, price) != reference_.at(stock, side, price)) fail(side);
    uint64_t& print = fingerprint[stock];
    for (char side : {'B', 'S'}) {
      std::array<Quote, TOP> a, b;
      size_t n = fast_.top(stock, side, a), n2 = reference_.top(stock, side, b);
      if (n != n2 || !std::equal(a.begin(), a.begin() + n, b.begin())) fail(side);
      if (fast_.depth(stock, side) != reference_.depth(stock, side)) fail(side);
      for (size_t i = 0; i < n; ++i)
        for (uint64_t value : {uint64_t(a[i].price), uint64_t(a[i].orders), a[i].shares})
          print = (print ^ value) * 1099511628211u;
      print = (print ^ n) * 1099511628211u;
    }
    comparisons++;
  }

  // Every order and every level of every stock. The reference counts its totals from single orders, so if the
  // levels agree, the totals of the fast book are the sums of its orders.
  void compare_everything() {
    auto fail = [&](const std::string& what) {
      throw CheckFailed(what + " after message " + std::to_string(messages));
    };
    if (fast_.orders().size() != reference_.orders().size()) fail("different number of orders");
    fast_.orders().for_each([&](const Order& o) {
      auto found = reference_.orders().find(o.ref);
      if (found == reference_.orders().end()) fail("order only in the fast book: " + std::to_string(o.ref));
      const auto& place = found->second;
      const auto& stock = reference_.stocks().at(o.stock);
      if (place.stock != o.stock || (place.side == 'S') != o.sell || place.price != o.price ||
          (o.sell ? stock.sell : stock.buy).at(o.price).at(o.ref) != o.shares)
        fail("order differs: " + std::to_string(o.ref));
    });
    std::vector<Quote> a, b;
    for (uint32_t stock = 0; stock < 65536; ++stock) {
      for (char side : {'B', 'S'}) {
        a.resize(fast_.depth(uint16_t(stock), side));
        b.resize(a.size() + 1);  // one more, to notice extra levels
        fast_.top(uint16_t(stock), side, a);
        b.resize(reference_.top(uint16_t(stock), side, b));
        if (a != b) fail("levels differ in stock " + std::to_string(stock));
        for (const Quote& q : a) if (q.shares == 0 || q.orders == 0) fail("empty level");
      }
    }
    full_comparisons++;
  }

  void watch_crossed(uint16_t stock) {
    std::array<Quote, 1> bid, ask;
    bool is_crossed = fast_.top(stock, 'B', bid) && fast_.top(stock, 'S', ask) && bid[0].price >= ask[0].price;
    auto open = open_.find(stock);
    const State& state = state_[stock];
    if (open != open_.end()) {
      open->second.messages += last_type_ != 'S';
      // A change of phase or state ends an episode, so that each one has a single explanation.
      if (is_crossed && open->second.phase == phase_ && open->second.state == state.state) return;
      close(open->second);
      open_.erase(open);
    }
    if (is_crossed)
      open_[stock] = {stock, phase_, state.state, now_, 0, now_ - state.since, bid[0].price, ask[0].price, 1};
  }
  void close(Crossed& episode) {
    episode.end = now_;
    crossed.push_back(episode);
  }

  struct Touched { char side; uint32_t price; };
  int part_, parts_;
  std::vector<Touched> touched_;
  Fast fast_;
  ReferenceBook reference_;
  uint64_t now_ = 0;
  char phase_ = '?', last_type_ = 0;
  std::vector<State> state_ = std::vector<State>(65536);
  std::map<uint16_t, Crossed> open_;
  std::vector<NotPrintable> not_printable_;
  std::map<uint16_t, std::vector<Auction>> auctions_;
};

using Checker = CheckerFor<FastBook>;
