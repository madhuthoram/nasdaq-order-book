// Command-line tool. See usage() below.
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cinttypes>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <future>
#include <string>
#include <vector>

#include "check.hpp"
#include "fast_book.hpp"
#include "itch.hpp"
#include "volume.hpp"

namespace {

constexpr const char* USAGE =
    "usage:\n"
    "  itchbook summary FILE                         counts, times and the most traded stocks\n"
    "  itchbook book FILE SYMBOL HH:MM:SS [LEVELS]   the order book of one stock at one time\n"
    "  itchbook check FILE [--out DIR] [--jobs N] [--partial]\n"
    "                                                run both books and all checks, with N threads (4)\n"
    "                                                --partial: do not insist on a complete day\n"
    "FILE is a Nasdaq TotalView-ITCH 5.0 file, .gz or not. Times are New York time.\n";

std::string clock_text(uint64_t ns) {
  char text[40];
  uint64_t s = ns / 1'000'000'000;
  std::snprintf(text, sizeof text, "%02" PRIu64 ":%02" PRIu64 ":%02" PRIu64 ".%09" PRIu64, s / 3600, s / 60 % 60,
                s % 60, ns % 1'000'000'000);
  return text;
}

// A whole number between `low` and `high` and nothing else.
int parse_number(const std::string& text, const std::string& name, int low, int high) {
  int n = 0;
  auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), n);
  if (error != std::errc() || end != text.data() + text.size() || n < low || n > high)
    throw std::invalid_argument(name + " must be a number between " + std::to_string(low) + " and " + std::to_string(high));
  return n;
}

uint64_t parse_clock(const std::string& text) {  // HH:MM:SS, with up to 9 decimals if wanted
  auto bad = [&] { return std::invalid_argument("not a time: " + text + " (use HH:MM:SS)"); };
  const std::string pattern = "dd:dd:dd.ddddddddd";
  if (text.size() < 8 || text.size() == 9 || text.size() > pattern.size()) throw bad();
  for (size_t i = 0; i < text.size(); ++i)
    if (pattern[i] == 'd' ? !std::isdigit(static_cast<unsigned char>(text[i])) : text[i] != pattern[i]) throw bad();
  uint64_t h = std::stoul(text.substr(0, 2)), m = std::stoul(text.substr(3, 2)), s = std::stoul(text.substr(6, 2));
  if (h > 23 || m > 59 || s > 59) throw bad();
  std::string decimals = text.size() > 9 ? text.substr(9) : "";
  decimals.resize(9, '0');
  return (h * 3600 + m * 60 + s) * 1'000'000'000 + std::stoul(decimals);
}

std::string price_text(uint32_t price) {
  char text[24];
  std::snprintf(text, sizeof text, "%u.%04u", price / 10000, price % 10000);
  return text;
}

const char* event_name(char event) {
  switch (event) {
    case 'O': return "start of messages";
    case 'S': return "start of system hours";
    case 'Q': return "start of market hours";
    case 'M': return "end of market hours";
    case 'E': return "end of system hours";
    case 'C': return "end of messages";
  }
  return "unknown event";
}

// ---------------------------------------------------------------- summary

struct Summary : itch::Ignore {
  using Ignore::on;
  uint64_t count[256] = {}, messages = 0;
  size_t most_orders = 0;
  FastBook book;
  Volume volume;
  bool complete = false;

  void message(const uint8_t* m) {
    count[m[0]]++;
    messages++;
    complete = false;
    itch::decode(m, *this);
    itch::decode(m, volume);
    itch::decode(m, book);
    most_orders = std::max(most_orders, book.orders().size());
  }
  void on(const itch::SystemEvent& m) {
    std::printf("%s  %s\n", clock_text(m.time).c_str(), event_name(m.event));
    complete = m.event == 'C';
  }
};

int summary(const std::string& path) {
  Summary s;
  itch::read_file(path, [&](const uint8_t* m) { s.message(m); });
  s.volume.finish();
  std::printf("\n%" PRIu64 " messages\n", s.messages);
  for (int type = 0; type < 256; ++type)
    if (s.count[type]) std::printf("  %c %12" PRIu64 "\n", type, s.count[type]);
  std::printf("most orders in the book at one time: %zu, at the end: %zu\n", s.most_orders, s.book.orders().size());

  std::vector<Volume::Stock> stocks;
  uint64_t total = 0;
  for (const auto& stock : s.volume.stocks) {
    if (stock.test || !stock.total()) continue;  // Nasdaq's own test stocks are not real trading
    total += stock.total();
    stocks.push_back(stock);
  }
  std::ranges::sort(stocks, std::greater{}, &Volume::Stock::total);
  std::printf("%" PRIu64 " shares traded in %zu stocks\n\n%-8s %14s %10s %12s\n", total, stocks.size(), "stock", "shares",
              "trades", "close");
  for (size_t i = 0; i < std::min<size_t>(10, stocks.size()); ++i)
    std::printf("%-8s %14" PRIu64 " %10" PRIu64 " %12s\n", stocks[i].symbol.str().c_str(), stocks[i].total(),
                stocks[i].trades, stocks[i].official_close ? price_text(stocks[i].official_close).c_str() : "-");
  if (!s.complete) throw itch::FormatError("the day is not complete: the last message is not End of Messages");
  return 0;
}

// ---------------------------------------------------------------- book

struct Found {};  // thrown to stop reading when the time is reached

struct Lookup : itch::Ignore {
  using Ignore::on;
  std::string symbol;
  int stock = -1;
  char last_event = 0;
  void on(const itch::Directory& m) {
    if (m.symbol.str() == symbol) stock = m.stock;
  }
  void on(const itch::SystemEvent& m) { last_event = m.event; }
};

int show_book(const std::string& path, const std::string& symbol, uint64_t time, size_t levels) {
  FastBook book;
  Lookup lookup;
  lookup.symbol = symbol;
  try {
    itch::read_file(path, [&](const uint8_t* m) {
      if (itch::head(m).time > time) throw Found{};
      itch::decode(m, lookup);
      itch::decode(m, book);
    });
    if (lookup.last_event != 'C') throw itch::FormatError("the file ends before " + clock_text(time) + ", in the middle of the day");
  } catch (const Found&) {
  }
  if (lookup.stock < 0) throw std::invalid_argument("no stock with symbol " + symbol + " at that time");
  std::vector<Quote> bids(levels), asks(levels);
  bids.resize(book.top(uint16_t(lookup.stock), 'B', bids));
  asks.resize(book.top(uint16_t(lookup.stock), 'S', asks));
  std::printf("%s at %s\n%7s %10s %12s | %-12s %-10s %-7s\n", symbol.c_str(), clock_text(time).c_str(), "orders",
              "shares", "buy", "sell", "shares", "orders");
  for (size_t i = 0; i < std::max(bids.size(), asks.size()); ++i) {
    if (i < bids.size())
      std::printf("%7u %10" PRIu64 " %12s | ", bids[i].orders, bids[i].shares, price_text(bids[i].price).c_str());
    else
      std::printf("%31s | ", "");
    if (i < asks.size())
      std::printf("%-12s %-10" PRIu64 " %-7u", price_text(asks[i].price).c_str(), asks[i].shares, asks[i].orders);
    std::printf("\n");
  }
  return 0;
}

// ---------------------------------------------------------------- check

int check(const std::string& path, const std::string& out, bool partial, int jobs) {
  if (!out.empty() && !std::filesystem::is_directory(out)) throw std::invalid_argument("no such folder: " + out);
  std::vector<std::future<Checker>> parts;
  for (int part = 0; part < jobs; ++part)
    parts.push_back(std::async(std::launch::async, [&, part] {
      Checker checker(part, jobs);
      itch::read_file(path, [&](const uint8_t* m) { checker.message(m); });
      checker.end_of_file(partial);
      return checker;
    }));
  Checker c = parts[0].get();  // get() also passes on an error from the other thread
  for (int part = 1; part < jobs; ++part) c.merge(parts[size_t(part)].get());
  c.finish();

  auto line = [](const char* what, uint64_t n) { std::printf("%-74s %14" PRIu64 "\n", what, n); };
  int failed = 0;
  auto must_be_0 = [&](const char* what, uint64_t n) {
    std::printf("%-74s %14" PRIu64 "%s\n", what, n, n ? "  FAILED" : "");
    failed += n != 0;
  };
  line("messages", c.messages);
  for (auto [type, n] : c.count) line((std::string("  type ") + type).c_str(), n);
  line("comparisons after an order message: best 5 levels, changed levels, depth", c.comparisons);
  line("full comparisons of every order and level", c.full_comparisons);
  if (partial) line("orders left at the end", c.orders_left);
  else must_be_0("orders left at the end", c.orders_left);
  must_be_0("timestamps that went back", c.time_went_back);
  must_be_0("orders for a stock that is not in the directory", c.unknown_stock);
  must_be_0("orders whose symbol differs from the directory", c.wrong_symbol);

  line("market hours: trades at the display price (E)", c.continuous.trades);
  must_be_0("  not at the best price", c.continuous.not_best_price);
  must_be_0("  at the best price but not the first order there", c.continuous.not_first);
  // These orders were ready to trade at a better price than they showed, so they may pass the ones before them.
  line("market hours: trades at another price (C, printable)", c.continuous_other_price.trades);
  must_be_0("  order was not at the best price", c.continuous_other_price.not_best_price);
  line("  at the best price but not the first order there", c.continuous_other_price.not_first);
  must_be_0("all day: trades at another price that was not better than the price shown", c.other_price_not_better);
  line("not printable: second report of a trade that was counted", c.second_reports);
  line("not printable: part of an auction", c.auction_trades);
  line("  longest time between such a trade and its auction, in microseconds", c.farthest_from_auction / 1000);
  must_be_0("  auctions smaller than the displayed orders they used", c.auction_too_small);
  must_be_0("not printable: not explained", c.not_explained);
  // When a halt ends, the feed says "trading" first and sends the trades of the reopening auction right after it.
  uint64_t unusual = 0;
  for (const auto& e : c.crossed)
    unusual += e.phase == 'Q' && e.state == 'T' && e.end - (e.start - e.since_state_change) > 10'000'000;
  must_be_0("market hours: crossed or locked later than 10 ms after a halt", unusual);

  // Crossed and locked books by phase of the day and state of the stock.
  std::map<std::string, std::array<uint64_t, 3>> groups;  // locked, crossed, longest
  for (const auto& e : c.crossed) {
    std::string phase = e.phase == 'S' ? "before hours" : e.phase == 'Q' ? "market hours" : e.phase == 'M' ? "after hours"
                                                                                                           : "system closed";
    auto& g = groups[phase + ", stock state " + e.state];
    g[e.bid > e.ask]++;
    g[2] = std::max(g[2], e.end - e.start);
  }
  for (const auto& [name, g] : groups)
    std::printf("%-40s locked %8" PRIu64 "  crossed %8" PRIu64 "  longest %.6f s\n", name.c_str(), g[0], g[1],
                double(g[2]) / 1e9);

  uint64_t total = 0, displayed = 0, other = 0, hidden = 0, auctions = 0, broken = 0, skipped = 0, tests = 0, all = 0;
  uint64_t stocks_known = 0, stocks_traded = 0;
  for (const auto& s : c.volume.stocks) {
    if (s.test) { tests += s.total(); continue; }
    stocks_known += s.symbol.c[0] != 0; stocks_traded += s.total() != 0;
    total += s.total(); displayed += s.displayed; other += s.other_price; hidden += s.hidden;
    auctions += s.auctions; broken += s.broken; skipped += s.not_printable;
  }
  for (uint64_t print : c.fingerprint) all = (all ^ print) * 1099511628211u;
  line("real stocks in the directory", stocks_known);
  line("real stocks that traded", stocks_traded);
  line("shares traded in real stocks", total);
  line("  displayed orders (E)", displayed);
  line("  displayed orders at another price (C, printable)", other);
  line("  hidden orders (P)", hidden);
  line("  auctions (Q)", auctions);
  line("  taken back (B)", broken);
  line("  not counted: C, not printable", skipped);
  line("shares traded in Nasdaq's own test stocks", tests);
  line("broken trades", c.volume.broken_trades());
  line("  part of an auction: volume not changed", c.broken_in_auction);
  must_be_0("  that match no earlier trade", c.broken_not_found);
  must_be_0("match numbers used twice", c.volume.repeated_match_numbers());
  std::printf("%-74s %016" PRIx64 "\n", "fingerprint of all stocks", all);

  if (!out.empty()) {
    std::ofstream stocks(out + "/stocks.csv"), crossed(out + "/crossed.csv");
    stocks << "symbol,test,shares,trades,displayed,other_price,hidden,auctions,broken,not_printable,close,fingerprint\n";
    for (size_t i = 0; i < 65536; ++i) {
      const auto& s = c.volume.stocks[i];
      if (s.symbol.c[0] == 0) continue;
      char print[20];
      std::snprintf(print, sizeof print, "%016" PRIx64, c.fingerprint[i]);
      stocks << s.symbol.str() << ',' << s.test << ',' << s.total() << ',' << s.trades << ',' << s.displayed << ',' << s.other_price
             << ',' << s.hidden << ',' << s.auctions << ',' << s.broken << ',' << s.not_printable << ','
             << (s.official_close ? price_text(s.official_close) : "") << ',' << print << '\n';
    }
    crossed << "symbol,phase,state,start,seconds,seconds_since_state_change,bid,ask,messages\n";
    for (const auto& e : c.crossed)
      crossed << c.volume.stocks[e.stock].symbol.str() << ',' << e.phase << ',' << e.state << ',' << clock_text(e.start)
              << ',' << double(e.end - e.start) / 1e9 << ',' << double(e.since_state_change) / 1e9 << ','
              << price_text(e.bid) << ',' << price_text(e.ask) << ',' << e.messages << '\n';
    if (!stocks.flush() || !crossed.flush()) throw std::runtime_error("cannot write to " + out);
  }
  std::printf("the two books agreed everywhere\n");
  if (failed) throw CheckFailed(std::to_string(failed) + " of the other checks failed, see above");
  std::printf("all other checks passed\n");
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  std::vector<std::string> args(argv + 1, argv + argc);
  try {
    if (args.size() == 2 && args[0] == "summary") return summary(args[1]);
    if ((args.size() == 4 || args.size() == 5) && args[0] == "book") {
      int levels = args.size() == 5 ? parse_number(args[4], "LEVELS", 1, 100000) : 1;
      return show_book(args[1], args[2], parse_clock(args[3]), size_t(levels));
    }
    if (args.size() >= 2 && args[0] == "check") {
      std::string out;
      int jobs = 4;
      bool partial = false, good = true;
      for (size_t i = 2; i < args.size(); ++i) {
        if (args[i] == "--partial") partial = true;
        else if (args[i] == "--out" && i + 1 < args.size()) out = args[++i];
        else if (args[i] == "--jobs" && i + 1 < args.size()) jobs = parse_number(args[++i], "N", 1, 64);
        else good = false;
      }
      if (good) return check(args[1], out, partial, jobs);
    }
  } catch (const std::exception& e) {
    std::fflush(stdout);
    std::fprintf(stderr, "error: %s\n", e.what());
    return 1;
  }
  std::fputs(USAGE, stderr);
  return 2;
}
