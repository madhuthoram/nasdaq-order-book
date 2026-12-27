// The checks themselves: each one must stay quiet on a good day and speak up on a bad one. Then the volume rules,
// and the command-line tool from the outside.
#include "check.hpp"

#include <sys/wait.h>

#include "test.hpp"

constexpr uint64_t SECOND = 1'000'000'000, OPEN = 34200 * SECOND;

// Start of a normal day for stock 1, up to the opening of the market.
std::vector<Bytes> morning() {
  return {event('O', 1 * SECOND), directory(1, "TEST", 2 * SECOND), directory(2, "OTHER", 2 * SECOND),
          state(1, 'T', 3 * SECOND), state(2, 'T', 3 * SECOND), event('S', 4 * SECOND),
          add(1, 10, 'B', 100, 5000, 5 * SECOND), add(1, 14, 'B', 100, 5000, 6 * SECOND),
          add(1, 18, 'S', 100, 5100, 7 * SECOND), add(1, 22, 'S', 100, 5200, 8 * SECOND), event('Q', OPEN)};
}
std::vector<Bytes> with(std::vector<Bytes> more, bool to_the_end = true) {
  auto day = morning();
  day.insert(day.end(), more.begin(), more.end());
  if (to_the_end) day.push_back(event('M', 57600 * SECOND)), day.push_back(event('E', 72000 * SECOND)), day.push_back(event('C', 72001 * SECOND));
  return day;
}
template <class C = Checker>
C run(const std::vector<Bytes>& day, bool partial = false) {
  C c;
  for (const Bytes& m : day) c.message(m.data());
  c.end_of_file(partial);
  c.finish();
  return c;
}

void good_day() {
  Checker c = run(with({execute(1, 10, 100, 1, OPEN + 1), execute(1, 14, 50, 2, OPEN + 2), execute(1, 18, 100, 3, OPEN + 3)}));
  CHECK(c.continuous.trades == 3 && c.continuous.not_best_price == 0 && c.continuous.not_first == 0);
  CHECK(c.crossed.empty() && c.time_went_back == 0 && c.unknown_stock == 0 && c.wrong_symbol == 0);
  CHECK(c.comparisons == 7 && c.full_comparisons == 1 && c.messages == 17 && c.orders_left == 2);
  Checker often;
  often.full_comparison_every = 5;
  for (const Bytes& m : morning()) often.message(m.data());
  CHECK(often.full_comparisons == 2);  // after 5 and after 10 messages
}

void priority() {
  Checker later = run(with({execute(1, 14, 10, 1, OPEN + 1)}));  // order 10 was first in line
  CHECK(later.continuous.not_first == 1 && later.continuous.not_best_price == 0);
  Checker worse = run(with({execute(1, 22, 10, 1, OPEN + 1)}));  // 18 has a better price
  CHECK(worse.continuous.not_best_price == 1);
  Checker other = run(with({execute_at(1, 22, 10, 5150, 'Y', 1, OPEN + 1)}));
  CHECK(other.continuous.trades == 0 && other.continuous_other_price.not_best_price == 1);
  // The same on the buying side, with a second buy price.
  auto buyers = [](uint64_t hit) { return run(with({add(1, 26, 'B', 100, 4900, OPEN), execute(1, hit, 10, 1, OPEN + 1)})).continuous; };
  CHECK(buyers(10).not_best_price == 0 && buyers(10).not_first == 0 && buyers(26).not_best_price == 1);
  // Seller 18 shows 5100. Taking less puts it ahead of the line; taking more, or the same, would be strange.
  for (auto [price, strange] : {std::pair{5099u, 0u}, {5100u, 1u}, {5101u, 1u}})
    CHECK(run(with({execute_at(1, 18, 10, price, 'Y', 1, OPEN + 1)})).other_price_not_better == strange);
  for (auto [price, strange] : {std::pair{5001u, 0u}, {5000u, 1u}, {4999u, 1u}})
    CHECK(run(with({execute_at(1, 10, 10, price, 'Y', 1, OPEN + 1)})).other_price_not_better == strange);
  // Auctions and halts do not follow this rule, so they are not judged by it.
  CHECK(run(with({execute_at(1, 22, 10, 5150, 'N', 1, OPEN + 1), cross(1, 10, 5150, 2)})).continuous_other_price.trades == 0);
  CHECK(run(with({state(1, 'H', OPEN + 1), execute(1, 22, 10, 1, OPEN + 2)})).continuous.trades == 0);
  auto evening = with({});
  evening.insert(evening.end() - 2, execute(1, 22, 10, 1, 57601 * SECOND));  // after the end of market hours
  CHECK(run(evening).continuous.trades == 0);
  // An order of another stock: the message is refused, whatever the prices of the stock it names.
  CHECK_THROWS(BookError, "another stock", run(with({execute(2, 10, 1, 1, OPEN + 1)})));
  CHECK_THROWS(BookError, "another stock", run(with({add(2, 26, 'S', 1, 1, OPEN + 1), execute(2, 10, 1, 1, OPEN + 1)})));
}

void crossed() {
  Checker c = run(with({add(1, 26, 'B', 5, 5100, OPEN + 10), add(1, 30, 'B', 5, 4000, OPEN + 15), erase(1, 26, OPEN + 30)}));
  CHECK(c.crossed.size() == 1);  // locked: buy price = sell price
  auto e = c.crossed.at(0);
  CHECK(e.stock == 1 && e.phase == 'Q' && e.state == 'T' && e.start == OPEN + 10 && e.end == OPEN + 30 && e.messages == 3);
  CHECK(e.bid == 5100 && e.ask == 5100 && e.since_state_change == OPEN + 10 - 3 * SECOND);
  // Still crossed when the market closes: one episode ends there and another one begins.
  Checker close = run(with({add(1, 26, 'B', 5, 5100, OPEN + 10)}));
  CHECK(close.crossed.size() == 4 && close.crossed[0].end == 57600 * SECOND && close.crossed[0].messages == 1);
  CHECK(close.crossed[0].phase == 'Q' && close.crossed[1].phase == 'M' && close.crossed[1].end == 72000 * SECOND);
  // Crossed during a halt, and still crossed when trading starts again: two episodes with different states.
  Checker h = run(with({state(1, 'H', OPEN + 5), add(1, 26, 'B', 5, 5300, OPEN + 10), state(1, 'T', OPEN + 20)}));
  CHECK(h.crossed.size() == 5 && h.crossed[0].state == 'H' && h.crossed[1].state == 'T' && h.crossed[0].end == OPEN + 20);
}

// Four books with one fault each. The checker must notice every one.
struct ForgetsCancels : FastBook {
  using FastBook::on;
  void on(const itch::Cancel&) {}
};
template <char TYPE>
struct IgnoresLowPrices : FastBook {  // forgets one kind of message for orders far from the best price
  using FastBook::on;
  static bool low(uint64_t ref) { return ref == 100; }
  void on(const itch::Executed& m) { if (TYPE != 'E' || !low(m.ref)) FastBook::on(m); }
  void on(const itch::ExecutedAt& m) { if (TYPE != 'C' || !low(m.ref)) FastBook::on(m); }
  void on(const itch::Cancel& m) { if (TYPE != 'X' || !low(m.ref)) FastBook::on(m); }
  void on(const itch::Delete& m) { if (TYPE != 'D' || !low(m.ref)) FastBook::on(m); }
  void on(const itch::Replace& m) {
    itch::Replace changed = m;
    if (TYPE == 'U' && low(m.old_ref)) changed.shares++;
    FastBook::on(changed);
  }
  void on(const itch::Add& m) {
    itch::Add changed = m;
    if (TYPE == 'A' && low(m.ref)) changed.shares++;
    FastBook::on(changed);
  }
};
struct WrongBest : FastBook {  // the levels are right, but the answer to "what is the best price" is not
  size_t top(uint16_t stock, char side, std::span<Quote> out) const {
    size_t n = FastBook::top(stock, side, out);
    if (n > 1) std::swap(out[0], out[1]);
    return n;
  }
};
struct WrongFarFromTheBest : FastBook {  // right in the best 5 levels, which are compared all the time
  size_t top(uint16_t stock, char side, std::span<Quote> out) const {
    size_t n = FastBook::top(stock, side, out);
    if (n == 7) out[6].shares++;
    return n;
  }
};
template <int FAULT>
struct WrongOrders : FastBook {  // levels are right, but one order in the table is not
  mutable OrderTable copy;
  const OrderTable& orders() const {
    copy = FastBook::orders();
    if (FAULT == 1) copy.insert({999, 1, false, 1, 1});
    if (FAULT == 2) if (Order* o = copy.find(10)) o->shares++;
    if (FAULT == 3) if (Order* o = copy.find(10)) copy.erase(o), copy.insert({999, 1, false, 5000, 100});
    return copy;
  }
};
void broken_books() {
  std::vector<Bytes> seven;
  for (uint32_t i = 0; i < 6; ++i) seven.push_back(add(1, 100 + i, 'B', 5, 1000 + i, OPEN));
  CHECK(run(with(seven)).full_comparisons == 1);
  CHECK_THROWS(CheckFailed, "the books disagree after message 12, stock 1, side B", run<CheckerFor<ForgetsCancels>>(with({cancel(1, 10, 5, OPEN)})));
  // Seven buy prices; the change is at the lowest one, far below the 5 best. It must be noticed at once.
  auto far = [&](Bytes change) { std::vector<Bytes> d(seven.rbegin(), seven.rend()); d.push_back(change); return with(d); };
  CHECK_THROWS(CheckFailed, "disagree after message 17", run<CheckerFor<IgnoresLowPrices<'A'>>>(far(event('Q', OPEN))));
  CHECK_THROWS(CheckFailed, "disagree after message 18", run<CheckerFor<IgnoresLowPrices<'E'>>>(far(execute(1, 100, 1, 1, OPEN))));
  CHECK_THROWS(CheckFailed, "disagree after message 18", run<CheckerFor<IgnoresLowPrices<'C'>>>(far(execute_at(1, 100, 1, 1001, 'Y', 1, OPEN))));
  CHECK_THROWS(CheckFailed, "disagree after message 18", run<CheckerFor<IgnoresLowPrices<'X'>>>(far(cancel(1, 100, 1, OPEN))));
  CHECK_THROWS(CheckFailed, "disagree after message 18", run<CheckerFor<IgnoresLowPrices<'D'>>>(far(erase(1, 100, OPEN))));
  CHECK_THROWS(CheckFailed, "disagree after message 18", run<CheckerFor<IgnoresLowPrices<'U'>>>(far(replace(1, 100, 200, 9, 999, OPEN))));
  CHECK_THROWS(CheckFailed, "disagree after message 10, stock 1, side S", run<CheckerFor<WrongBest>>(with({})));
  CHECK_THROWS(CheckFailed, "levels differ in stock 1", run<CheckerFor<WrongFarFromTheBest>>(with(seven)));
  CHECK_THROWS(CheckFailed, "different number of orders", run<CheckerFor<WrongOrders<1>>>(with({})));
  CHECK_THROWS(CheckFailed, "order differs: 10", run<CheckerFor<WrongOrders<2>>>(with({})));
  CHECK_THROWS(CheckFailed, "order only in the fast book: 999", run<CheckerFor<WrongOrders<3>>>(with({})));
}

void small_checks() {
  CHECK(run(with({add(1, 26, 'B', 5, 100, OPEN - 1)})).time_went_back == 1);
  CHECK(run(with({add(3, 26, 'B', 5, 100, OPEN)})).unknown_stock == 1);
  CHECK(run(with({add(2, 26, 'B', 5, 100, OPEN)})).wrong_symbol == 1);
  CHECK_THROWS(CheckFailed, "not complete", run(with({}, false)));
  CHECK_THROWS(CheckFailed, "not complete", run(with({event('C', OPEN), add(1, 26, 'B', 5, 100, OPEN)}, false)));
  CHECK(run(with({}, false), true).messages == 11);
  CHECK_THROWS(BookError, "unknown order", run(with({erase(1, 99, OPEN)})));
  // The fingerprint must depend on what happened, not only on how it ended.
  auto print = [](std::vector<Bytes> more) { return run(with(more)).fingerprint[1]; };
  CHECK(print({}) != print({add(1, 26, 'B', 5, 5050, OPEN), erase(1, 26, OPEN)}));
  CHECK(print({}) == print({}));
}

// Every trade that must not be counted needs its reason.
void not_printable() {
  auto hidden = [](uint32_t shares, uint64_t match, uint64_t time, uint64_t order = 10) {
    return execute_at(1, order, shares, 5050, 'N', match, time);
  };
  // Two auctions, the first told before its trades and the second after them.
  auto day = [&](uint32_t extra) {
    return run(with({cross(1, 50, 5050, 90, 'H', OPEN + 1000), hidden(20, 91, OPEN + 2000), hidden(30 + extra, 92, OPEN + 3000, 14),
                     hidden(50, 93, OPEN + 4000, 18), hidden(40, 94, OPEN + 9000), cross(1, 40, 5050, 95, 'H', OPEN + 9500)}));
  };
  Checker good = day(0);
  CHECK(good.auction_trades == 4 && good.auction_too_small == 0 && good.farthest_from_auction == 3000);
  CHECK(good.second_reports == 0 && good.not_explained == 0 && good.volume.stocks[1].total() == 90);
  CHECK(day(1).auction_too_small == 1);
  for (uint64_t order : {10u, 18u})  // more than the auction on the buying side only, and on the selling side only
    CHECK(run(with({hidden(51, 91, OPEN, order), cross(1, 50, 5050, 92, 'H', OPEN)})).auction_too_small == 1);
  CHECK(run(with({hidden(20, 91, OPEN)})).not_explained == 1);
  CHECK(run(with({hidden(20, 91, OPEN), cross(1, 20, 5050, 92, 'H', OPEN + 10'000'000)})).not_explained == 0);
  CHECK(run(with({hidden(20, 91, OPEN), cross(1, 20, 5050, 92, 'H', OPEN + 10'000'001)})).not_explained == 1);  // too far away
  // Two displayed orders met: the same trade number twice, once to be counted and once not.
  auto pair = [&](Bytes counted, uint32_t shares) { return run(with({hidden(shares, 91, OPEN), counted})); };
  CHECK(pair(execute(1, 18, 20, 91, OPEN), 20).second_reports == 1);
  Checker near_auction = run(with({hidden(20, 91, OPEN), execute(1, 18, 20, 91, OPEN), cross(1, 5, 5050, 92, 'H', OPEN)}));
  CHECK(near_auction.second_reports == 1 && near_auction.auction_trades == 0 && near_auction.auction_too_small == 0);
  CHECK(pair(execute_at(1, 18, 20, 5050, 'Y', 91, OPEN), 20).second_reports == 1);
  CHECK(pair(trade(1, 20, 5050, 91, OPEN), 20).second_reports == 1);
  CHECK(pair(execute(1, 18, 20, 91, OPEN), 21).not_explained == 1);  // another size
  Checker taken_back = run(with({hidden(20, 91, OPEN), execute(1, 18, 20, 91, OPEN), broken(1, 91, OPEN + 1)}));
  CHECK(taken_back.second_reports == 1 && taken_back.not_explained == 0 && taken_back.volume.stocks[1].total() == 0);
  Checker auction_part = run(with({hidden(20, 91, OPEN), cross(1, 20, 5050, 92, 'H', OPEN), broken(1, 91, OPEN + 1), broken(1, 77, OPEN + 1)}));
  CHECK(auction_part.broken_in_auction == 1 && auction_part.broken_not_found == 1);
  CHECK(pair(execute(1, 18, 20, 92, OPEN), 20).not_explained == 1);  // another number
}

Checker run_in_3_parts(const std::vector<Bytes>& day) {
  Checker all(0, 3);
  for (int part = 0; part < 3; ++part) {
    Checker c(part, 3);
    for (const Bytes& m : day) c.message(m.data());
    c.end_of_file(false);
    if (part == 0) all = c;
    else all.merge(c);
  }
  all.finish();
  return all;
}

// Several checkers that share the stocks must find the same as one that does everything.
void parts() {
  // Two stocks become crossed at the same moment: the order in the report must not depend on the parts.
  auto same_moment = with({add(3, 90, 'S', 5, 5000, OPEN), add(3, 94, 'B', 5, 5100, OPEN + 10), add(2, 98, 'S', 5, 5000, OPEN),
                           add(2, 102, 'B', 5, 5100, OPEN + 10)});
  for (const Checker& c : {run(same_moment), run_in_3_parts(same_moment)})
    CHECK(c.crossed.at(0).stock == 2 && c.crossed.at(1).stock == 3 && c.crossed[0].start == c.crossed[1].start);

  auto day = with({directory(5, "QUIET", OPEN), add(1, 90, 'B', 1, 100, OPEN, "WRONG"), add(7, 94, 'B', 1, 100, OPEN),
                   add(8, 98, 'B', 1, 100, OPEN), add(5, 102, 'B', 1, 100, OPEN, "WRONG"), execute(1, 10, 10, 1, OPEN + 1), add(2, 50, 'B', 9, 700, OPEN + 2), add(2, 54, 'S', 9, 700, OPEN + 3),
                   execute_at(1, 14, 5, 5050, 'N', 2, OPEN + 4), cross(1, 5, 5050, 3, 'C', OPEN + 5), add(2, 58, 'B', 1, 100, OPEN + 6),
                   execute(2, 58, 1, 4, OPEN + 7), trade(2, 6, 700, 5, OPEN + 8), broken(2, 5, OPEN + 9)});
  Checker one = run(day), all = run_in_3_parts(day);
  CHECK(all.fingerprint == one.fingerprint && all.count == one.count && all.messages == one.messages);
  CHECK(all.comparisons == one.comparisons && one.comparisons == 14 && all.orders_left == one.orders_left);
  CHECK(one.unknown_stock == 2 && all.unknown_stock == 2 && one.wrong_symbol == 5 && all.wrong_symbol == 5);
  CHECK(all.crossed.size() == 4 && one.crossed.size() == 4 && all.auction_trades == 1 && one.auction_trades == 1);
  CHECK(all.continuous.trades == 2 && all.continuous.not_best_price == 1 && one.continuous.not_best_price == 1);
  for (int stock : {1, 2, 5}) {
    CHECK(all.volume.stocks[size_t(stock)].total() == one.volume.stocks[size_t(stock)].total());
    CHECK(all.volume.stocks[size_t(stock)].symbol.str() == one.volume.stocks[size_t(stock)].symbol.str());
  }
  CHECK(one.volume.stocks[2].total() == 1 && one.volume.stocks[2].broken == 6);
}

void volume() {
  Volume v;
  auto feed = [&](const Bytes& m) { itch::decode(m.data(), v); };
  feed(directory(1));
  feed(execute(1, 10, 100, 1));
  feed(execute_at(1, 10, 20, 5000, 'Y', 2));
  feed(execute_at(1, 10, 3000, 5000, 'N', 3));  // part of the auction below
  feed(cross(1, 5000, 5000, 4, 'O'));
  feed(cross(1, 0, 0, 0, 'C'));  // no auction took place
  feed(trade(1, 700, 5000, 5));
  feed(cross(1, 9'000'000'000, 5010, 6, 'C'));  // more than 32 bits
  feed(execute(2, 11, 40, 7));
  CHECK(v.stocks[1].total() == 100 + 20 + 5000 + 700 + 9'000'000'000 && v.stocks[1].trades == 5);
  CHECK(v.stocks[1].displayed == 100 && v.stocks[1].other_price == 20 && v.stocks[1].hidden == 700);
  CHECK(v.stocks[1].not_printable == 3000 && v.stocks[1].official_close == 5010 && v.stocks[2].total() == 40);
  feed(broken(1, 5));
  feed(broken(1, 5));    // told twice, counts once
  feed(broken(1, 999));  // no such trade
  CHECK(v.finish() == std::vector<uint64_t>{999} && v.broken_trades() == 3 && v.stocks[1].trades == 4);
  CHECK(v.stocks[1].broken == 700 && v.stocks[1].total() == 9'000'005'120 && v.repeated_match_numbers() == 0);

  Volume twice;
  for (int i = 0; i < 2; ++i) itch::decode(execute(1, 10, 100, 1).data(), twice);
  twice.finish();
  CHECK(twice.repeated_match_numbers() == 1);
}

// Runs the tool and returns what it printed, with its exit code at the end.
std::string tool(const std::string& arguments) {
  const char* name = std::getenv("ITCHBOOK");
  std::string command = std::string(name ? name : "build/itchbook") + " " + arguments + " 2>&1", output;
  FILE* pipe = popen(command.c_str(), "r");
  char part[512];
  while (size_t n = std::fread(part, 1, sizeof part, pipe)) output.append(part, n);
  int status = pclose(pipe);
  return output + "[" + (WIFEXITED(status) ? std::to_string(WEXITSTATUS(status)) : "crashed") + "]";
}
bool has(const std::string& text, const std::string& words) {
  if (text.find(words) != std::string::npos) return true;
  std::printf("expected '%s' in:\n%s\n", words.c_str(), text.c_str());
  return false;
}

long value(const std::string& text, const std::string& words) {  // the number behind these words
  return has(text, words) ? std::stol(text.substr(text.find(words) + words.size())) : -1;
}

void command_line() {
  std::vector<Bytes> trading = {execute(1, 10, 100, 1, OPEN + 1), execute_at(1, 14, 30, 5010, 'Y', 2, OPEN + 2), trade(1, 7, 5050, 3, OPEN + 3),
                                cancel(1, 18, 1, OPEN + 60 * SECOND), cross(1, 400, 5055, 4, 'C', OPEN + 61 * SECOND)};
  std::vector<Bytes> evening = {erase(1, 14, OPEN + 70 * SECOND), erase(1, 18, OPEN + 70 * SECOND), erase(1, 22, OPEN + 70 * SECOND)};
  auto whole = [&](std::vector<Bytes> more) {
    auto all = trading;
    all.insert(all.end(), more.begin(), more.end());
    all.insert(all.end(), evening.begin(), evening.end());
    return with(all);
  };
  auto day = whole({directory(3, "ZTEST", OPEN + 62 * SECOND, 'T'), trade(3, 1000, 1, 9, OPEN + 62 * SECOND)});
  std::string file = save_gz("day.itch.gz", frame(day));
  std::string cut = save("cut_day.itch", frame(with({}, false)));

  std::string book = tool("book " + file + " TEST 09:30:00 5");  // before the first trade
  CHECK(has(book, "TEST at 09:30:00.000000000"));
  CHECK(has(book, "      2        200       0.5000 | 0.5100       100        1"));
  CHECK(has(book, "| 0.5200       100        1"));
  CHECK(has(tool("book " + file + " TEST 09:30:59.9999"), "      1         70       0.5000 | 0.5100       100        1"));
  CHECK(has(tool("book " + file + " TEST 09:31:00"), "| 0.5100       99         1"));  // the change at this very time counts
  CHECK(has(tool("book " + cut + " TEST 09:29:59"), "| 0.5100       100        1"));
  CHECK(has(tool("book " + cut + " TEST 09:31:00"), "error: the file ends before 09:31:00.000000000"));
  CHECK(has(tool("book " + file + " TEST 23:00:00"), "orders \n[0]"));  // after the last message of a whole day
  CHECK(has(tool("book " + file + " NONE 09:31:00"), "no stock with symbol NONE"));
  CHECK(has(tool("book " + file + " TEST 09:31:00.000000000"), "| 0.5100       99         1"));
  CHECK(has(tool("book " + file + " TEST 09:30:59.999999999"), "| 0.5100       100        1"));
  for (const char* time : {"25:00:00", "09:60:00", "09:30:60", "9:30:00", "09:30", "09:30:00.", "09:30:0x1p3", "09:30:59.9999999999", "09:30:-1"})
    CHECK(has(tool("book " + file + " TEST " + time), "not a time"));
  for (const char* levels : {"0", "-1", "2abc", "1.9", "abc", "99999999999"})
    CHECK(has(tool("book " + file + " TEST 09:31:00 " + levels), "LEVELS must be a number between 1 and 100000"));

  std::string summary = tool("summary " + file);
  CHECK(has(summary, "09:30:00.000000000  start of market hours"));
  CHECK(has(summary, "537 shares traded in 1 stocks"));
  CHECK(has(summary, "TEST                537          4       0.5055"));
  CHECK(has(summary, "[0]"));

  std::string dir = file.substr(0, file.rfind('/'));
  CHECK(has(tool("check " + file + " --out " + dir), "the two books agreed everywhere\nall other checks passed\n[0]"));
  CHECK(value(tool("check " + file), "own test stocks") == 1000);
  CHECK(has(tool("check " + file + " --out " + dir + "/no_such_folder"), "no such folder"));
  Bytes csv = load(dir + "/stocks.csv");
  CHECK(has(std::string(csv.begin(), csv.end()), "\nTEST,0,537,4,100,30,7,400,0,0,0.5055,"));
  CHECK(has(std::string(csv.begin(), csv.end()), "\nZTEST,1,1000,1,0,0,1000,0,0,0,,"));

  // Crossed for a moment when a halt ends is normal; later, or for longer, is not, and the report must say so.
  auto crossed_later = [&](uint64_t start, uint64_t end) {
    return value(tool("check " + save("crossed.itch", frame(with({state(1, 'H', OPEN), state(1, 'T', OPEN + 5),
        add(1, 26, 'B', 5, 5100, OPEN + 5 + start), erase(1, 26, OPEN + 5 + end)})))), "later than 10 ms after a halt");
  };
  constexpr uint64_t MS = 1'000'000;
  CHECK(crossed_later(0, 10 * MS) == 0);
  CHECK(crossed_later(0, 10 * MS + 1) == 1);
  CHECK(crossed_later(20 * MS, 20 * MS + 1) == 1);

  CHECK(has(tool("check " + cut), "error: the day is not complete"));
  CHECK(has(tool("check " + cut), "[1]"));
  CHECK(has(tool("check " + cut + " --partial"), "[0]"));
  CHECK(has(tool("summary " + cut), "[1]"));
  CHECK(has(tool("summary no_such_file"), "error: cannot open no_such_file\n[1]"));
  CHECK(has(tool(""), "usage:"));
  CHECK(has(tool("check " + file + " --what"), "[2]"));
  CHECK(has(tool("check " + file + " --jobs 0"), "N must be a number between 1 and 64"));
  CHECK(tool("check " + file + " --jobs 1") == tool("check " + file + " --jobs 3"));

  // Every fact that must not happen turns the result into a failure.
  auto fails = [&](std::vector<Bytes> more, const std::string& words, const std::string& options = "") {
    std::string text = tool("check " + save("bad.itch", frame(whole(more))) + options);
    size_t at = text.find(words), end = text.find('\n', at);
    return has(text, words) && has(text.substr(at, end - at), "  FAILED") && has(text, "of the other checks failed, see above\n[1]");
  };
  const uint64_t LATER = OPEN + 65 * SECOND;
  CHECK(fails({trade(1, 5, 5050, 11, OPEN)}, "timestamps that went back"));
  CHECK(fails({add(4, 26, 'B', 5, 100, LATER), erase(4, 26, LATER)}, "not in the directory"));
  CHECK(fails({add(2, 26, 'B', 5, 100, LATER), erase(2, 26, LATER)}, "symbol differs"));
  CHECK(fails({add(1, 26, 'B', 5, 100, LATER)}, "orders left at the end"));
  CHECK(fails({execute(1, 22, 5, 11, LATER)}, "  not at the best price"));
  CHECK(fails({add(1, 26, 'S', 5, 5100, LATER), execute(1, 26, 5, 11, LATER)}, "best price but not the first order there"));
  CHECK(fails({execute_at(1, 22, 5, 5150, 'Y', 11, LATER)}, "order was not at the best price"));
  CHECK(fails({execute_at(1, 18, 5, 5150, 'Y', 11, LATER)}, "not better than the price shown"));
  CHECK(fails({execute_at(1, 18, 5, 5150, 'N', 11, LATER)}, "not printable: not explained"));
  CHECK(fails({execute_at(1, 18, 5, 5150, 'N', 11, LATER), cross(1, 4, 5150, 12, 'H', LATER)}, "auctions smaller"));
  CHECK(fails({add(1, 26, 'B', 5, 5100, LATER), erase(1, 26, LATER + 1)}, "crossed or locked later"));
  CHECK(fails({broken(1, 555, LATER)}, "match no earlier trade"));
  CHECK(fails({trade(1, 5, 5050, 1, LATER)}, "match numbers used twice"));
}

int main() {
  good_day();
  priority();
  crossed();
  broken_books();
  small_checks();
  not_printable();
  parts();
  volume();
  command_line();
  return report("test_check");
}
