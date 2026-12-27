# Nasdaq order book: one real trading day, rebuilt and checked

**The problem.** An exchange does not send its order book. It sends every small change: this order came, that one
traded 100 shares, this one was cancelled. Whoever wants to know the best price must apply all changes, in order, without
one mistake: a single lost order leaves a wrong price for the rest of the day.

**What this does.** It reads one full real Nasdaq day (30 December 2019: 268,744,780 messages, 8,872 stocks) in Nasdaq's
own format, TotalView-ITCH 5.0, and keeps the correct book of every stock. Then it proves that the books are right, and
measures how fast it is.

**What this is not.** It rebuilds books from recorded data. It is not a matching engine (it does not decide who trades
with whom) and not a trading system.

About 1,300 lines of C++20 without outside libraries (zlib, for unzipping, comes with macOS).

```
$ build/itchbook book data/12302019.NASDAQ_ITCH50.gz AAPL 09:45:00 5
AAPL at 09:45:00.000000000
 orders     shares          buy | sell         shares     orders
      2        300     286.9400 | 286.9700     200        2
      1        100     286.9300 | 286.9800     200        2
      2        200     286.9200 | 286.9900     300        3
      1        100     286.9100 | 287.0000     200        2
      5        205     286.9000 | 287.0100     217        3
```

## Try it

You need a Mac with Apple's command line tools.

```bash
make                  # builds build/itchbook and build/bench
make -j4 test         # all tests, also with the address and undefined-behaviour sanitizers (under a minute)
./get_data.sh         # downloads the day from Nasdaq: 3.5 GB
```

```bash
build/itchbook summary data/12302019.NASDAQ_ITCH50.gz
build/itchbook book    data/12302019.NASDAQ_ITCH50.gz AAPL 09:45:00 5
build/itchbook check   data/12302019.NASDAQ_ITCH50.gz --out results     # both books, all checks
```

`check` takes about 2 minutes with 4 threads and needs 4 GB of memory; `--jobs 2` needs half of that and twice the time.

## How it works

| Part | File | Idea |
|---|---|---|
| **Parser** | `src/itch.hpp` | Checks the length of each message against its type before reading it, so it never reads past a message. Damaged or cut-off files end with a clear error. |
| **Fast book** | `src/fast_book.hpp` | One flat table for all orders, and one sorted array of prices for each side of each stock. |
| **Simple book** | `src/reference_book.hpp` | Standard maps, written to be obviously right. It keeps single orders and counts every total from them. It even reads the message bytes itself. |
| **Checks** | `src/check.hpp` | Runs both books side by side and compares them after every order message. |
| **Volume** | `src/volume.hpp` | Counts traded shares by the rules of the specification. |

**The order table.** Each order takes 16 bytes. Its place in the table is computed from its order number (a hash table with
open addressing). Nasdaq hands out numbers in 4 rising series, and half of all orders are gone before 9,000 newer ones have
come. So 8 neighbours of a series share one 128-byte cache line, and only these groups are scattered over the table. (Scattering
them is essential. Keeping 8 together was meant to save time, but gained nothing clear; see the speed section.)

**The price levels.** Sorted, best price at the *end*. 89% of new orders have fewer than 16 better prices in front of them, so
the search takes up to 16 steps from the end and only then switches to a binary search.

These facts about the day are in `results/shape.txt` (made by `build/shape`).

## Is it correct?

**1. Two books, written separately, agree.** After each of the 263,241,937 order messages, three things are compared: the best
5 prices on both sides (price, shares, number of orders), every price level that the message changed, and the number of
levels. Every 10 million messages, every single order of every stock is compared too. There was no difference.

**2. The exchange agrees.** Two books by the same author could share a misunderstanding. But Nasdaq must fill the best price
first, and at that price the order with the lowest number. So each trade in the file shows which order was really first:

| Trades in market hours | At the price shown (E) | At another price (C) |
|---|---|---|
| all | 5,683,178 | 91,402 |
| the order was **not at the best price** in this book | **0** | **0** |
| best price, but **not the first order in line** | **0** | 78,518 |

The 78,518 are not mistakes: every one of these orders traded at a *better* price than it showed (buyers paid more, sellers
took less). It was ready to do so all along, which puts it ahead of orders that only offer the price shown. The program
checks this for each of them.

**3. The rules of a book hold all day.**

| Check | Result |
|---|---|
| Unknown order numbers, too many shares taken, orders of 0 shares | 0 (each one stops the program) |
| Orders left at the end of the day | 0 |
| Buy price at or above sell price while a stock trades normally | 0 |
| ... during halts, before auctions, and up to 1.2 ms after a halt ends | 65 times, listed in `results/crossed.csv` |
| Timestamps that go back; orders for unknown or wrongly named stocks | 0 |

**4. Volume adds up.** 969,871,648 shares were traded in real stocks (Nasdaq's 34 test stocks are left out):

| Kind of message | Shares |
|---|---|
| Displayed orders (E) | 695,548,623 |
| Displayed orders at a better price than shown (C, printable) | 11,739,629 |
| Hidden orders (P) | 148,523,549 |
| Auctions (Q) | 114,059,847 |
| Taken back later (B) | 0 |

8,509 more trades are marked "do not count". The program checks why: 4,324 are the second report of a trade
that was already counted (same trade number, stock and size), and 4,185 belong to an auction at most 1.2 ms away that is
large enough to contain them.

A [market report of that day](https://investing.com/news/stock-market-news/us-stocks-lower-at-close-of-trade-dow-jones-industrial-average-down-064-2050124)
names the closing prices of 8 Nasdaq stocks. 7 match the closing auctions in the file; the 8th is given as 0.28 for 0.2887,
so its last digits were cut off (`results/public_closing_prices.csv`). The traded *volume* was not compared with an
outside source.

**5. A third book.** Another version, written only from the specification and without this code, was compared with this one
for 163 stocks over the full day: 11.9 million order messages, no difference. A separate count of the traded volume was the
same for all 8,906 symbols. The same round of attacks on the program brought up 17 weaknesses around the books. They are
listed in `results/review.md`, with what was done about each.

**6. Tests.** Every message type field by field, files cut at every byte, 3,000 randomly damaged streams, and random
order streams through both books, all of it also with sanitizers.

**7. Broken on purpose.** `tests/mutants.py` plants 113 bugs, one at a time, and checks that the tests notice every one (`results/mutants.txt`).

## How fast is it?

Apple M2 (8 cores, 16 GB), macOS 27, Apple clang 21, one thread, no other heavy program. Every run goes through the full day.
The tables show the middle run, with the lowest and highest in brackets. `bench/all.sh` measures everything again, and
`results/speed_*.txt` holds the results.

| Step (5 runs, unzipping: 3) | Time per message | Messages per second | Memory |
|---|---|---|---|
| Unzipping (zlib) | 38 ns (38 to 39) | 26 million | |
| Only reading the messages | 5.6 ns (5.5 to 5.6) | 178 million | 7 MB |
| **Fast book** (with reading the messages) | **78 ns** (74 to 79) | **12.8 million** | 169 MB |
| Same code with `std::unordered_map` and `std::map` | 233 ns (219 to 239) | 4.3 million | 199 MB |
| Simple book | 404 ns (370 to 406) | 2.5 million | 253 MB |

The fast book is **3 times as fast as the same code with standard containers**. That is the fair comparison; the simple book
was never meant to be fast. The whole day takes 21 seconds, or 31 with unzipping. After every gigabyte the state of all books
was compared, and it was the same for every version of the book.

### Single messages

| One order message (3 runs) | Fast book | Standard containers |
|---|---|---|
| half are faster than | 83 ns | 208 ns |
| 99% are faster than | 333 ns (292 to 333) | 1,125 ns (1,042 to 1,125) |
| 99.9% | 625 ns (542 to 625) | 1,583 ns (1,333 to 1,625) |
| 99.99% | 1.1 µs (0.9 to 1.1) | 4.8 µs (1.9 to 5.8) |
| slowest of 263 million | 142 µs (84 to 179) | 2.9 ms (2.8 to 3.1) |
| *groups of 64 messages, per message:* half | 77 ns | 240 ns |
| *groups of 64 messages, per message:* 99% | 132 ns | 421 ns |

- **The clock is coarse.** It moves every 41.7 ns, about half of a typical message. So each value for a single message can be
  wrong by one step. Groups of 64 are exact enough for the typical case, but hide single slow messages. That is why both are shown.
- **The slowest message says little about the fast book.** Two clock readings with *nothing* between them also took up to
  388 µs once, because the system interrupts the program.
- **Both had room for 2 million orders from the start.** If the table has to grow during the day, as it does in `itchbook`,
  the slowest message takes 12 ms (standard containers: 96 ms). The other rows stay about the same.

### What each choice is worth

One thing is changed at a time (3 runs). The fast book itself moved between 74 and 82 ns over the day of measuring, so a
difference of a few ns means little.

| Instead of ... | ... this | Time per message | Verdict |
|---|---|---|---|
| own order table | `std::unordered_map` | 167 ns, not 75 | the largest gain |
| scattered groups | the last bits of the order number | 295 ns, not 75 | scattering is a must |
| 16 bytes for an order | 24 bytes | 88 ns, not 75 | helps, and saves 67 MB |
| groups of 8 neighbours | every single order scattered | 83 ns, not 82 | no clear gain: the runs overlap |
| groups of 8 neighbours | groups of 2, 4 or 16 | 87, 85 and 82 ns, not 82 | 2 and 4 are slightly worse |
| hash table | pages, order number = position | **52 ns**, not 75 | **faster**, but 3,605 MB instead of 169 MB |
| sorted array of prices | `std::map` | 127 ns, not 77 | the second largest gain |
| best price at the end | best price first | 88 ns, not 77 | helps |
| steps, then binary search | only binary search | 93 ns, not 77 | helps |
| steps, then binary search | only steps | 81 ns, not 77 | no clear difference: the runs overlap |
| | fetching the order of the 8th next message early | 74 ns, not 75 | no gain, so the program does not do it |

The table with pages is the fastest one measured. This program does not use it, because it needs 21 times the memory. On a
server with enough memory it could be the better choice. And the groups could go: one hash per order would be a little
simpler, and about as fast.

## What went wrong on the way

| What seemed right at first | What the data said |
|---|---|
| The last bits of the order number are a good place in the table, because neighbours stay together. | The 4 number series run into each other and searches get long: 295 ns per message instead of 75. |
| A table without hashing (order number = position, in pages) is best. | It is the fastest, also over the full day. But a few old orders keep many pages alive: 3,605 MB of memory instead of 169 MB. |
| 8 neighbours in one cache line make the table faster. | The first measurement said 5%, but compared two different pieces of code. With the same code for every size it is 82 ns against 83: no clear gain. |
| A step-by-step search from the best price is always enough. | Some stocks have over 4,000 price levels on one side at times. Over the whole day it makes no clear difference, but there one search could take thousands of steps. |
| A "do not count" trade always belongs to the auction that comes next. | The check raised 566 false alarms. Some auctions are announced *before* their trades, and half of these trades have nothing to do with an auction. |
| All variants end the day with the same book, so they are all correct. | Meaningless: at the end of the day every book is empty. Now they are compared after every gigabyte. |
| The tests are complete. | 6 of the first 74 planted bugs survived. One of them switched off the comparison of the two books, and no test noticed. |
| A failed check will be noticed. | The program printed the bad number and still ended with "success". Now it ends with an error. |
| Now all 94 planted bugs are caught. | False: after a later change one test failed on the *correct* program too, so it "caught" everything. The script now starts by proving that the unchanged program passes. |

## Limits

- **One day, one format.** Only 30 December 2019 was tested in full. It has no broken trades (B), so that rule is covered by
  unit tests only.
- **A broken trade inside an auction** would be reported, but the volume is not changed, because the specification does not
  say how to do it.
- **Displayed orders only.** Hidden orders are not in the feed until they trade, so no book built from it can show them.
- **Only Nasdaq.** The same stocks trade on other exchanges too. The best price here is Nasdaq's, not the national one.
- **Speed is measured from a file.** The messages are already in memory and come back to back. A live system also has to
  receive them from the network, and its caches are colder when a message comes after a pause.
- **No recovery.** A live feed can lose packets; a real system must notice that and ask for the missing ones. This program
  stops with an error if a message does not fit the book.
- **Order numbers up to 47 bits.** Larger ones are refused with an error. The highest on this day was 308,631,072.
- **Apple Silicon only.** The time measurements read the ARM clock directly. The rest is plain C++20 but was only built on
  a Mac.
