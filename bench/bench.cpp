// Measures speed. Results are printed as "name value" lines; bench/run.py repeats the runs and saves them.
//   bench parse FILE            unzip, and read the fields that a book needs, without a book
//   bench book VARIANT FILE     read and build the book
//   bench latency BOOK FILE     time of single messages and of small batches; BOOK is one of
//                               fast, standard_library (both get room for 2 million orders at the start),
//                               fast_growing, standard_library_growing (both start small)
#include <pthread/qos.h>
#include <sys/resource.h>

#include <chrono>
#include <cstdio>
#include <string>

#include "fast_book.hpp"
#include "itch.hpp"
#include "reference_book.hpp"
#include "variants.hpp"

namespace {

using Clock = std::chrono::steady_clock;
double seconds(Clock::duration d) { return std::chrono::duration<double>(d).count(); }

// Reads the file in the same 4 MB pieces as the real tool. Only the work on the pieces is timed, not the unzipping.
// `pause` is called before each piece, with its number, and is not timed either.
struct Times { double read = 0, work = 0; uint64_t messages = 0, bytes = 0; };
template <class F, class Pause>
Times run(const std::string& path, F&& f, Pause&& pause) {
  Times t;
  itch::File file(path);
  std::vector<uint8_t> buffer(itch::CHUNK);
  size_t have = 0;
  for (int piece = 1;; ++piece) {
    pause(piece);
    auto start = Clock::now();
    size_t n = file.read(buffer.data() + have, buffer.size() - have);
    auto middle = Clock::now();
    t.read += seconds(middle - start);
    if (n == 0) break;
    have += n;
    uint64_t messages = 0;
    size_t used = itch::split({buffer.data(), have}, t.bytes, [&](const uint8_t* m) { ++messages; f(m); });
    t.work += seconds(Clock::now() - middle);
    t.messages += messages;
    std::memmove(buffer.data(), buffer.data() + used, have - used);
    have -= used;
    t.bytes += used;
  }
  return t;
}

void print(const char* name, double value) { std::printf("%s %.6g\n", name, value); }
void print_memory() {
  rusage usage;
  getrusage(RUSAGE_SELF, &usage);
  print("peak_memory_mb", double(usage.ru_maxrss) / 1e6);
}

struct Touch : itch::Ignore {  // uses every field a book would need, so that the compiler cannot skip the reading
  using Ignore::on;
  uint64_t sum = 0;
  void on(const itch::Add& m) { sum += m.ref ^ m.shares ^ m.price ^ m.stock ^ uint64_t(m.side); }
  void on(const itch::Executed& m) { sum += m.ref ^ m.shares ^ m.stock; }
  void on(const itch::ExecutedAt& m) { sum += m.ref ^ m.shares ^ m.stock; }
  void on(const itch::Cancel& m) { sum += m.ref ^ m.shares ^ m.stock; }
  void on(const itch::Delete& m) { sum += m.ref ^ m.stock; }
  void on(const itch::Replace& m) { sum += m.old_ref ^ m.new_ref ^ m.shares ^ m.price ^ m.stock; }
};

// Mixes every level of every stock into one number. It is called after every gigabyte (256 pieces), and all variants must arrive
// at the same number. (The end of the day alone would prove nothing: all books are empty then.)
template <class Book>
void look(const Book& book, uint64_t& hash) {
  std::vector<Quote> levels(100000);
  for (uint32_t stock = 0; stock < 65536; ++stock)
    for (char side : {'B', 'S'}) {
      size_t n = book.top(uint16_t(stock), side, levels);
      for (size_t i = 0; i < n; ++i)
        for (uint64_t v : {uint64_t(levels[i].price), uint64_t(levels[i].orders), levels[i].shares, uint64_t(stock)})
          hash = (hash ^ v) * 1099511628211u;
    }
}

void report(const Times& t, uint64_t hash) {
  print("read_seconds", t.read);
  print("work_seconds", t.work);
  print("messages", double(t.messages));
  print("million_messages_per_second", double(t.messages) / t.work / 1e6);
  print("ns_per_message", t.work / double(t.messages) * 1e9);
  std::printf("state %016llx\n", static_cast<unsigned long long>(hash));
  print_memory();
}

template <class B>
int build(const std::string& path) {
  B book;
  uint64_t hash = 0;
  Times t = run(path, [&](const uint8_t* m) { itch::decode(m, book); }, [&](int piece) { if (piece % 256 == 0) look(book, hash); });
  look(book, hash);
  report(t, hash);
  return 0;
}

int build_reference(const std::string& path) {
  ReferenceBook book;
  uint64_t hash = 0;
  Times t = run(path, [&](const uint8_t* m) { book.apply({m, itch::LENGTH[m[0]]}); }, [&](int piece) { if (piece % 256 == 0) look(book, hash); });
  look(book, hash);
  report(t, hash);
  return 0;
}

int build_prefetch(const std::string& path);
int unknown(const std::string& name) { throw std::invalid_argument("no such variant: " + name); }

// One choice of the fast book is changed at a time.
int variant(const std::string& name, const std::string& path) {
  if (name == "fast") return build<FastBook>(path);
  if (name == "simple") return build_reference(path);
  if (name == "look_ahead") return build_prefetch(path);
  if (name == "standard_library") return build<Book<StdOrders, StdLadder>>(path);

  if (name == "orders_standard") return build<Book<StdOrders, Ladder>>(path);
  if (name == "orders_not_scattered") return build<Book<HashOrders<0>, Ladder>>(path);
  if (name == "orders_groups_of_1") return build<Book<HashOrders<1>, Ladder>>(path);
  if (name == "orders_groups_of_2") return build<Book<HashOrders<2>, Ladder>>(path);
  if (name == "orders_groups_of_4") return build<Book<HashOrders<4>, Ladder>>(path);
  if (name == "orders_groups_of_8") return build<Book<HashOrders<8>, Ladder>>(path);  // the same as "fast"
  if (name == "orders_groups_of_16") return build<Book<HashOrders<16>, Ladder>>(path);
  if (name == "orders_24_bytes") return build<Book<HashOrders<8, WideOrder>, Ladder>>(path);
  if (name == "orders_pages") return build<Book<PagedOrders, Ladder>>(path);

  if (name == "prices_standard") return build<Book<OrderTable, StdLadder>>(path);
  if (name == "prices_only_steps") return build<Book<OrderTable, ArrayLadder<Search::STEPS>>>(path);
  if (name == "prices_only_binary") return build<Book<OrderTable, ArrayLadder<Search::BINARY>>>(path);
  if (name == "prices_best_first") return build<Book<OrderTable, ArrayLadder<Search::BEST_FIRST>>>(path);
  return unknown(name);
}

// Looks ahead: asks the processor to fetch the order that the 8th message from now will need. The tool cannot do
// this for a live feed, where that message has not arrived yet.
int build_prefetch(const std::string& path) {
  FastBook book;
  uint8_t waiting[8][64] = {};  // the last 8 messages
  size_t oldest = 0;
  uint64_t hash = 0;
  auto handle_oldest = [&] {
    if (waiting[oldest][0]) itch::decode(waiting[oldest], book);
    waiting[oldest][0] = 0;
    oldest = (oldest + 1) % 8;
  };
  auto handle_all = [&] { for (int i = 0; i < 8; ++i) handle_oldest(); };
  Times t = run(path, [&](const uint8_t* m) {
    uint8_t* place = waiting[oldest];
    if (place[0]) itch::decode(place, book);
    std::memcpy(place, m, itch::LENGTH[m[0]]);
    if (itch::LENGTH[m[0]] >= 19) book.prefetch(itch::u64(m + 11));
    oldest = (oldest + 1) % 8;
  }, [&](int piece) { if (piece % 256 == 0) handle_all(), look(book, hash); });
  handle_all();
  look(book, hash);
  report(t, hash);
  return 0;
}

// ---------------------------------------------------------------- time of single messages

// The only clock a normal program can read on an Apple M2 ticks 24 million times a second: one tick is 41.7 ns, about
// as long as one message takes. So a single measurement says "0, 1 or 2 ticks". Two methods are used:
//  * single messages, for the slow end: a percentile of q ticks means a true time between q-1 and q+1 ticks.
//  * batches of 64 messages, for the usual case: exact to 1/64 tick per message, but slow messages are averaged away.
constexpr double TICK = 1e9 / 24e6;
constexpr int BATCH = 64;
inline uint64_t ticks() {
  uint64_t t;
  __asm__ volatile("isb\nmrs %0, cntvct_el0" : "=r"(t));  // isb: wait until earlier work is finished
  return t;
}

struct Histogram {
  std::vector<uint64_t> count = std::vector<uint64_t>(1 << 16);  // how often each number of ticks was seen
  std::vector<uint64_t> large;                                   // the few times above that (2.7 ms), one by one
  uint64_t total = 0, sum = 0, max = 0;
  void add(uint64_t t) {
    if (t < count.size()) count[t]++;
    else large.push_back(t);
    total++;
    sum += t;
    max = std::max(max, t);
  }
  uint64_t percentile(double p) {
    uint64_t need = uint64_t(p / 100 * double(total)) + 1, seen = 0;
    for (size_t t = 0; t < count.size(); ++t) if ((seen += count[t]) >= need) return t;
    std::ranges::sort(large);
    return large.at(need - seen - 1);
  }
  void show(const std::string& name, int per = 1) {
    for (auto [label, p] : {std::pair{"_p50_ns", 50.0}, {"_p90_ns", 90.0}, {"_p99_ns", 99.0}, {"_p99.9_ns", 99.9}, {"_p99.99_ns", 99.99}})
      print((name + label).c_str(), double(percentile(p)) * TICK / per);
    print((name + "_max_ns").c_str(), double(max) * TICK / per);
    print((name + "_mean_ns").c_str(), double(sum) / double(total) * TICK / per);
  }
};

bool is_order(uint8_t type) {
  switch (type) { case 'A': case 'F': case 'E': case 'C': case 'X': case 'D': case 'U': return true; }
  return false;
}

template <class B, class... Size>
int latency(const std::string& path, Size... size) {
  Histogram single, batch, nothing;
  {
    B book(size...);
    run(path, [&](const uint8_t* m) {
      if (!is_order(m[0])) return;
      uint64_t start = ticks();
      itch::decode(m, book);
      single.add(ticks() - start);
      // The same two clock readings with no work between them: the cost of the clock and the noise of the computer.
      start = ticks();
      nothing.add(ticks() - start);
    }, [](int) {});
  }
  {
    B book(size...);
    int n = 0;
    uint64_t start = 0;
    run(path, [&](const uint8_t* m) {
      if (!is_order(m[0])) return;
      if (n == 0) start = ticks();
      itch::decode(m, book);
      if (++n == BATCH) batch.add(ticks() - start), n = 0;
    }, [&](int) { n = 0; });  // a batch must not contain the reading of the next piece, so an unfinished one is dropped
  }
  single.show("single");
  nothing.show("clock_only");
  batch.show("batch64", BATCH);
  print("order_messages", double(single.total));
  print_memory();
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);  // asks for a fast core
  std::vector<std::string> a(argv + 1, argv + argc);
  try {
    if (a.size() == 2 && a[0] == "parse") {
      Touch touch;
      Times t = run(a[1], [&](const uint8_t* m) { itch::decode(m, touch); }, [](int) {});
      print("bytes", double(t.bytes));
      report(t, touch.sum);
      return 0;
    }
    if (a.size() == 3 && a[0] == "book") return variant(a[1], a[2]);
    if (a.size() == 3 && a[0] == "latency") {
      if (a[1] == "fast") return latency<FastBook>(a[2], size_t(1) << 22);  // room for 2 million orders at one time
      if (a[1] == "fast_growing") return latency<FastBook>(a[2]);
      if (a[1] == "standard_library") return latency<Book<StdOrders, StdLadder>>(a[2], size_t(1) << 22);
      if (a[1] == "standard_library_growing") return latency<Book<StdOrders, StdLadder>>(a[2]);
      return unknown(a[1]);
    }
  } catch (const std::exception& e) {
    std::fprintf(stderr, "error: %s\n", e.what());
    return 1;
  }
  std::fputs("usage: bench parse FILE | bench book VARIANT FILE | bench latency BOOK FILE\n", stderr);
  return 2;
}
