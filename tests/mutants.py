"""Plants one bug at a time in a copy of the program and checks that the tests notice it.

usage: python3 tests/mutants.py [JOBS]
"""
import os, pathlib, shutil, signal, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = pathlib.Path(__file__).resolve().parent.parent

# (file, right code, wrong code). The right code must appear exactly once in the file.
FAST, REF, ITCH, CHECK, VOLUME = "src/fast_book.hpp", "src/reference_book.hpp", "src/itch.hpp", "src/check.hpp", "src/volume.hpp"
MUTANTS = [
    # order table
    (FAST, "if (++used_ * 2 > slots_.size()) grow();", "++used_;"),
    (FAST, "if (from_home >= from_hole)", "if (from_home > from_hole)"),
    (FAST, "if (from_home >= from_hole)", "if (true)"),
    (FAST, "if (from_home >= from_hole)", "if (false)"),
    (FAST, "        slots_[hole] = slots_[i];\n        hole = i;", "        slots_[hole] = slots_[i];\n        hole = i;\n        break;"),
    (FAST, "    slots_[hole].shares = 0;", "    slots_[hole].ref = 0;"),
    (FAST, "    --used_;\n", ""),
    (FAST, "return (i + 1) & mask();", "return i + 1;"),
    (FAST, "if (slots_[i].ref == ref) return &slots_[i];", "if (uint32_t(slots_[i].ref) == uint32_t(ref)) return &slots_[i];"),
    (FAST, "+ position % 8;", "+ position % 16;"),
    (FAST, "for (const Order& o : old) if (o.shares) place(o);", "for (const Order& o : old) if (o.shares > 1) place(o);"),
    # price levels
    (FAST, "std::prev(at)->key >= key; --at)", "std::prev(at)->key > key; --at)"),
    (FAST, "std::lower_bound(levels_.begin(), at, key,", "std::lower_bound(levels_.begin(), at - 2, key,"),
    (FAST, "std::lower_bound(levels_.begin(), at, key,", "std::lower_bound(levels_.begin() + 1, at, key,"),
    (FAST, "return level.key < k; }", "return level.key <= k; }"),
    (FAST, "if (level != levels_.end() && level->key == key) {", "if (level->key == key) {"),
    (FAST, "if (level != levels_.end() && level->key == key) {", "if (false) {"),
    (FAST, "      level->orders++;\n", ""),
    (FAST, "if (level->orders == 0) levels_.erase", "if (level->shares < 5) levels_.erase"),
    (FAST, "if (level->orders == 0) levels_.erase", "if (false) levels_.erase"),
    (FAST, "    level->shares -= shares;\n", ""),
    (FAST, "level->orders -= order_is_gone;", "level->orders -= 1;"),
    (FAST, "    uint32_t orders;\n    uint64_t shares;", "    uint32_t orders;\n    uint32_t shares;"),
    # fast book
    (FAST, "return sell ? ~price : price;", "return price;"),
    (FAST, "return sell ? ~price : price;", "return sell ? price : ~price;"),
    (FAST, "return stock * 2 + sell;", "return stock * 2;"),
    (FAST, "return stock * 2 + sell;", "return (stock & 0x3FFF) * 2 + sell;"),
    (FAST, "    check_new(m.new_ref, m.shares);\n", ""),
    (FAST, "    check_new(m.new_ref, m.shares);\n    remove(old);", "    remove(old);\n    check_new(m.new_ref, m.shares);"),
    (FAST, "insert({m.new_ref, m.stock, sell, m.price, m.shares});", "insert({m.old_ref, m.stock, sell, m.price, m.shares});"),
    (FAST, "insert({m.new_ref, m.stock, sell, m.price, m.shares});", "insert({m.new_ref, m.stock, false, m.price, m.shares});"),
    (FAST, "    bool sell = old->sell;\n    check_new(m.new_ref, m.shares);\n    remove(old);", "    check_new(m.new_ref, m.shares);\n    remove(old);\n    bool sell = old->sell;"),
    (FAST, "if (shares == o->shares) return remove(o);", ""),
    (FAST, "if (shares == 0 || shares > o->shares) fail", "if (shares > o->shares) fail"),
    (FAST, "if (shares == 0 || shares > o->shares) fail", "if (shares == 0) fail"),
    (FAST, "    o->shares -= shares;\n", ""),
    (FAST, "if (o->stock != stock) fail(\"another stock owns order \", ref);", ""),
    (FAST, "if (!o) fail(\"unknown order \", ref);", "static Order none; if (!o) return &(none = {ref, stock, false, 1, 1});"),
    (FAST, "if (shares == 0) fail(\"0 shares in new order \", ref);", ""),
    (FAST, "if (m.side != 'B' && m.side != 'S') fail", "if (m.side == 0) fail"),
    (FAST, "if (ref >= REF_LIMIT) fail(\"too large: order number \", ref);", ""),
    (FAST, "if (ref >= REF_LIMIT) fail", "if (ref > REF_LIMIT) fail"),
    (FAST, "uint64_t ref : 47;", "uint64_t ref : 46; uint64_t spare : 1;"),
    (FAST, "if (orders_.find(ref)) fail(\"already in use: order number \", ref);", ""),
    (FAST, "void on(const itch::ExecutedAt& m) { reduce(m.stock, m.ref, m.shares); }",
     "void on(const itch::ExecutedAt& m) { if (m.printable == 'Y') reduce(m.stock, m.ref, m.shares); }"),
    (FAST, "levels[levels.size() - 1 - i];", "levels[i];"),
    # reference book
    (REF, "value = value * 256 + byte;", "value = value * 255 + byte;"),
    (REF, "if (left == 0) remove(found);", ""),
    (REF, "case 'A': case 'F':", "case 'A':"),
    (REF, "uint32_t(number(27, 4)), price = uint32_t(number(31, 4))", "uint32_t(number(31, 4)), price = uint32_t(number(27, 4))"),
    (REF, "if (queue.empty()) side.erase(place.price);", ""),
    (REF, "    check_new(side, order, shares);\n    prices", "    prices"),
    # parser
    (ITCH, "case 'F':  // F is", "// F is"),
    (ITCH, "return uint64_t(u16(p)) << 32 | u32(p + 2);", "return u32(p + 2);"),
    (ITCH, "case 'U': return h.on(Replace{head(m), u64(m + 11), u64(m + 19), u32(m + 27), u32(m + 31)});",
     "case 'U': return h.on(Replace{head(m), u64(m + 11), u64(m + 19), u32(m + 31), u32(m + 27)});"),
    (ITCH, "case 'B': return h.on(BrokenTrade{head(m), u64(m + 11)});", "case 'B': return h.on(BrokenTrade{head(m), u64(m + 12)});"),
    (ITCH, "chr(m + 38)});", "chr(m + 39)});"),
    (ITCH, "n['I'] = 50;", "n['I'] = 49;"),
    (ITCH, "if (data.size() - at - 2 < length) break;", ""),
    (ITCH, "if (data.size() - at - 2 < length) break;", "if (data.size() - at - 2 <= length) break;"),
    (ITCH, "if (length != LENGTH[m[0]]) {", "if (LENGTH[m[0]] == 0) {"),
    (ITCH, "while (data.size() - at >= 2) {", "while (data.size() - at >= 1) {"),
    (ITCH, "if (length == 0) throw", "if (false) throw"),
    (ITCH, "    have -= used;\n", "    have = 0;\n"),
    (ITCH, "    offset += used;\n", ""),
    (ITCH, "  if (have) throw FormatError", "  if (false) throw FormatError"),
    # checks
    (CHECK, "last_type_ != 'S' || phase_ != 'C'", "false"),
    (CHECK, "last_type_ != 'S' || phase_ != 'C'", "phase_ != 'C'"),
    (CHECK, "bid[0].price >= ask[0].price;", "bid[0].price > ask[0].price;"),
    (CHECK, "if (best.first != place.price) p.not_best_price++;\n    else if", "if"),
    (CHECK, "best.second.begin()->first != ref", "false"),
    (CHECK, "place.side == 'B' ? *levels.buy.rbegin() : *levels.sell.begin()", "place.side == 'B' ? *levels.buy.begin() : *levels.sell.begin()"),
    (CHECK, "if (n != n2 || !std::equal(a.begin(), a.begin() + n, b.begin()))", "if (false)"),
    (CHECK, "if (fast_.orders().size() != reference_.orders().size()) fail(\"different number of orders\");", ""),
    (CHECK, "if (a != b) fail(\"levels differ in stock \" + std::to_string(stock));", ""),
    (CHECK, "place.side == 'B' ? m.price <= place.price : m.price >= place.price", "place.side == 'B' ? m.price < place.price : m.price > place.price"),
    (CHECK, "fail(\"order only in the fast book: \" + std::to_string(o.ref));", "return;"),
    (CHECK, "place.price != o.price ||", "place.price != o.price && false &&"),
    (CHECK, "std::max(a.displayed[0], a.displayed[1]) > a.shares", "a.displayed[0] > a.shares"),
    (CHECK, "std::max(a.displayed[0], a.displayed[1]) > a.shares", "a.displayed[0] + a.displayed[1] > a.shares"),
    (CHECK, "a.time > t.time ? a.time - t.time : t.time - a.time", "t.time - a.time"),
    (CHECK, "{ second_reports++; continue; }", "second_reports++;"),
    (CHECK, "h.stock == 0 || h.stock % parts_ == part_", "h.stock % parts_ == part_"),
    (CHECK, "h.stock == 0 || h.stock % parts_ == part_", "true"),
    (VOLUME, "trade->stock == stock && trade->shares == shares", "trade->stock == stock"),
    (VOLUME, "if (other.stocks[i].symbol.c[0] || other.stocks[i].trades)", "if (other.stocks[i].trades)"),
    (CHECK, "if (h.time < now_) time_went_back++;", ""),
    (CHECK, "open->second.phase == phase_ && open->second.state == state.state", "true"),
    (CHECK, "if (messages % full_comparison_every == 0) compare_everything();", ""),
    (CHECK, "    unknown_stock += other.unknown_stock;\n", ""),
    (CHECK, "    wrong_symbol += other.wrong_symbol;\n", ""),
    (CHECK, "    orders_left += other.orders_left;\n", ""),
    (CHECK, "if (phase_ != 'Q' || state_[stock].state != 'T') return;", "if (state_[stock].state != 'T') return;"),
    (CHECK, "if (phase_ != 'Q' || state_[stock].state != 'T') return;", "if (phase_ != 'Q') return;"),
    (CHECK, "|| found->second.stock != stock) return;", ") return;"),
    (CHECK, "|| distance(*nearest) > 10'000'000", ""),
    (CHECK, "for (uint16_t stock : stocks) watch_crossed(stock);", ""),
    (CHECK, "return std::pair(c.start, c.stock);", "return c.start;"),
    (CHECK, "    for (auto [side, price] : touched_)\n      if (fast_.at(stock, side, price) != reference_.at(stock, side, price)) fail(side);\n", ""),
    (CHECK, "if (!touched_.empty()) touched_.push_back({touched_[0].side, m.price});", ""),
    ("src/main.cpp", "failed += n != 0;", ""),
    ("src/main.cpp", "if (failed) throw", "if (false) throw"),
    ("src/main.cpp", "if (stock.test || !stock.total()) continue;", "if (!stock.total()) continue;"),
    ("src/main.cpp", "if (s.test) { tests += s.total(); continue; }", ""),
    (ITCH, "if (z_.avail_in == 0 && !part_done_) fail", "if (false) fail"),
    (ITCH, "if (part_done_) inflateReset(&z_);", "if (part_done_) break;"),
    (ITCH, "if (code != Z_OK && code != Z_STREAM_END) fail", "if (false) fail"),
    # volume
    (VOLUME, "if (trade->broken) continue;", ""),
    (VOLUME, "      stocks[trade->stock].trades--;\n", ""),
    (VOLUME, "m.authenticity == 'T'", "false"),
    (VOLUME, "if (m.printable == 'Y') count", "if (true) count"),
    (VOLUME, "- broken; }", "; }"),
    (VOLUME, "if (m.type == 'C') stocks", "if (m.type != 'C') stocks"),
]


def run(command, folder, seconds=60):
    """Exit code (None if it took too long) and error output. A bug can make a test run forever, and stopping only
    `make` would leave that test running, so everything it started is stopped with it."""
    process = subprocess.Popen(command, cwd=folder, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True,
                               start_new_session=True)
    try:
        errors = process.communicate(timeout=seconds)[1]
        return process.returncode, errors
    except subprocess.TimeoutExpired:
        return None, ""
    finally:
        try:
            os.killpg(process.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass  # everything has ended already
        process.wait()


def attempt(number):
    """The first test that fails with this planted bug, or None. Number -1 changes nothing."""
    file, right, wrong = MUTANTS[number] if number >= 0 else ("Makefile", "all: build", "all: build")
    with tempfile.TemporaryDirectory(prefix="mutant") as folder:
        copy = pathlib.Path(folder)
        for part in ("src", "tests"):
            shutil.copytree(ROOT / part, copy / part)
        shutil.copy(ROOT / "Makefile", copy)
        text = (copy / file).read_text()
        assert text.count(right) == 1, f"mutant {number}: the code to change appears {text.count(right)} times: {right}"
        (copy / file).write_text(text.replace(right, wrong))
        likely = {ITCH: "run_parser_san", CHECK: "run_check", VOLUME: "run_check", "src/main.cpp": "run_check"}.get(file, "run_books_san")
        for test in [likely] + [t for t in ("run_books_san", "run_parser_san", "run_check") if t != likely]:
            code, errors = run(["make", test], copy)
            if code is None:
                return test[4:] + " (hangs)"
            if "error generated" in errors or "errors generated" in errors or "linker command failed" in errors:
                return "DOES NOT COMPILE"
            if code:
                return test[4:]
    return None


jobs = int(sys.argv[1]) if len(sys.argv) > 1 else 2
# A test that fails anyway would seem to catch every bug, so the unchanged program must pass first.
if broken := attempt(-1):
    sys.exit(f"the unchanged program fails: {broken}")
with ThreadPoolExecutor(jobs) as pool:
    results = list(pool.map(attempt, range(len(MUTANTS))))
for (file, right, wrong), result in zip(MUTANTS, results):
    short = lambda code: " ".join(code.split())[:70]
    print(f"{'caught by ' + result if result else 'SURVIVED':28} {file[4:]}: {short(right)}  ->  {short(wrong) or '(removed)'}")
caught = sum(bool(r) and r != "DOES NOT COMPILE" for r in results)
print(f"{caught} of {len(MUTANTS)} planted bugs were caught")
sys.exit(caught != len(MUTANTS))
