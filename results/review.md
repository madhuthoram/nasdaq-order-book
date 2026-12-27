# Attempts to prove the program wrong, 27 December 2026

After the program worked, one round had a single aim: to break it. This is what was tried and what came out.

**What held**

| Attack | Result |
|---|---|
| All 23 message layouts compared by hand with the specification | same |
| A third book, written only from the specification (Python), first 320 MB of the day | same volume for all 8,906 symbols, same running fingerprint for 12 stocks, 60 book queries equal |
| The same in C++, full day, 163 stocks, 11,873,690 order messages | all 163 running fingerprints equal |
| A separate count of the traded volume, full day | same for all 8,906 symbols |
| 600,000 operations on a hash table filled to collide, 400,000 on the price array, with sanitizers | no wrong answer |
| 1,500 randomly damaged files with sanitizers | no crash |

**Weaknesses that were proven, and what was done**

| # | Weakness | Now |
|---|---|---|
| 1 | `check` printed bad facts but ended with success | ends with an error; one test for each fact |
| 2 | README left out that C trades often pass the first order in line | shown and explained |
| 3 | Volume included Nasdaq's 34 test stocks | counted apart |
| 4 | Time test: a batch could contain a file read; very slow batches were printed as a fixed maximum | batches end with each piece of the file; slow values are kept exactly |
| 5 | Time test: only the fast book got its memory in advance | both get it, and both are also measured without |
| 6 | A trade broken twice lowered the number of trades twice | fixed, tested |
| 7 | The second report of a broken trade was called an auction trade | fixed, tested |
| 8 | Any distance to an auction was accepted as an explanation | at most 10 ms, tested |
| 9 | A broken trade inside an auction was "not found" | own line in the report; the volume is not changed |
| 10 | A crossed-book episode did not end when the market closed | fixed, tested |
| 11 | "8 closing prices match": one of them only with its last digits cut off | README corrected |
| 12 | Bytes after the gzip data were ignored | own gzip reading, refuses them, tested |
| 13 | An order of another stock gave a confusing error, and could read outside a map | fixed, tested |
| 14 | "reads every field" in the speed test was not true | text corrected |
| 15 | `shape.txt` printed its upper limit as a result | prints "at least" |
| 16 | Numbers like `2abc` and times like `09:30:0x1p3` were accepted | refused, tested |
| 17 | 5 planted bugs survived | tests added, bugs added to `tests/mutants.py` |

One more: a parser test failed on the correct program too, which made the planted-bug test useless for a while. Fixed;
`tests/mutants.py` now first proves that the unchanged program passes.
