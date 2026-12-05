# lob-engine

A single-threaded C++20 limit order book and price-time priority matching engine. It
rebuilds every stock's book from a NASDAQ TotalView-ITCH 5.0 feed. An optimized book
(object pool, intrusive FIFO levels, open-addressing index) is checked against a naive
`std::map`/`std::list` reference book with differential tests, a golden-file test, and
ASan/UBSan.

## What's here

```
include/lob/
  types.hpp         Price (int64 ticks), Qty, OrderId, Side, Order, Trade
  naive_book.hpp    reference book: std::map<Price, std::list<Order>> + unordered_map index
  fast_book.hpp     optimized book, same API
  order_index.hpp   open-addressing OrderId -> handle map (linear probing, backward-shift delete)
  itch.hpp          ITCH 5.0 decoder (S R A F E C X D U P), zero-copy, static dispatch
  itch_writer.hpp   ITCH 5.0 encoder (tests and generator)
  itch_gen.hpp      deterministic synthetic ITCH stream generator
  replay.hpp        Replayer<Book>: routes by stock locate to one book per stock
  latency.hpp       rdtsc clock + pre-allocated histogram
  mapped_file.hpp   mmap reader
apps/replay         lob_replay: replay an ITCH file, print stats, top of book, latency
apps/bench          lob_bench (naive vs fast latency/throughput tables), lob_micro (Google Benchmark)
apps/gen_itch       lob_gen_itch: write a synthetic ITCH file
tests/              GoogleTest: unit, differential, ITCH, golden-file
scripts/fetch_sample.sh   download a real Nasdaq ITCH day
```

## Build and run

```bash
cmake --preset release && cmake --build build/release -j
ctest --preset release

# ASan + UBSan
cmake --preset debug && cmake --build build/debug -j && ctest --preset debug

# Replay
./build/release/lob_gen_itch /tmp/s.itch --stocks 500 --messages 20000000
./build/release/lob_replay /tmp/s.itch --latency          # fast book
./build/release/lob_replay /tmp/s.itch --naive            # reference book

# Real data (~4.8 GB download)
scripts/fetch_sample.sh && ./build/release/lob_replay data/01302019.NASDAQ_ITCH50 --latency

# Benchmarks
./build/release/lob_bench            # naive vs fast tables
./build/release/lob_micro            # Google Benchmark
```

## Design

| Decision | Choice | Why |
|---|---|---|
| Price | `int64` ticks (ITCH 1/10000 $) | Exact comparison, no floating-point drift |
| Order storage | `vector` pool + free list, 32-bit handles | No per-order `new`/`delete`; handles stay valid when the pool grows; 40-byte nodes |
| Order lookup | Open addressing, linear probing, load ≤ 0.5, backward-shift deletion | O(1) cancel/execute/delete/replace; no tombstones, so probe lengths don't degrade over a day |
| Price level | Intrusive doubly linked FIFO through the pool | O(1) append, unlink from the middle, pop front |
| Level lookup | Sorted flat vector per side, **best price at the back** | Changes at the top of book are `push_back`/`pop_back`; lookup scans 8 levels from the touch, then binary-searches |
| Dispatch | Templates (`parse_one<Handler>`, `Replayer<Book>`) | No virtual calls or `std::function` on the hot path |
| Input | `mmap` + `MADV_SEQUENTIAL` | No copies, no per-message syscalls |
| Threading | One thread | A book is naturally sequential; deterministic |

**Semantics.**
- `add` rests the order without matching (replay mode).
- `submit_limit` and `submit_market` match against the opposite side by price, then FIFO within a level. Trades execute at the maker's price. A limit order's remainder rests; a market order never rests.
- `cancel` and `execute` reduce an order's quantity and keep its queue position. Reducing it to zero removes the order.
- `replace` is cancel-and-add. It loses queue position, and the new order takes the old order's side, because ITCH `U` carries no side.
- Unknown IDs, duplicate IDs, and zero quantities are rejected (the method returns `false`). The replayer counts rejections, so on a real feed "received == applied" can be checked as `rejected == 0`.

## Correctness

1. **Unit tests**: one test per rule, run on *both* books with a typed test suite. Covered: price priority, FIFO, partial fill, exact fill, a market order sweeping 3 levels, an empty-book market order, an unknown-ID cancel, a partial cancel keeping queue position, a replace losing queue position, and more. Each test checks invariants in `TearDown`.
2. **Invariant checks** (`check_invariants()`):
   - levels are strictly ordered, and each level's total and count equal the sum over its orders;
   - prev/next links are consistent;
   - no resting order has zero quantity;
   - the index and the levels agree in both directions.
3. **Differential testing**: seeds 1, 2 and 20261205, 500k random ops each by default (`LOB_DIFF_OPS` scales this). The ops are adds, crossing/passive limits, market orders, partial cancels, executes, deletes, replaces (including same-ID ones), duplicate adds, and ops on dead IDs. Return values, trades, best bid/ask and order count must match after every step, and depth(5) every 16 steps. The final book must match order by order. The hash index has its own randomized test against `std::unordered_map`.
4. **Golden file**: the checked-in `tests/data/sample.itch` (6k messages, 4 symbols) is replayed by both books. Top of book is snapshotted every 500 messages and compared with `tests/data/sample.golden`.
5. **CI**: GitHub Actions builds Release and Debug+ASan+UBSan and runs everything on every push. ASan caught a 4-byte overflow in the ITCH writer's `F` message during development.

## Benchmarks

Measured on an Intel Core i9-9880H @ 2.3 GHz (MacBook Pro, macOS 14), Apple clang 15,
`-O3 -march=native`. Single run; no core pinning or frequency control is available on macOS.
Per-op latency uses `rdtsc` around each call, so it includes about 10–20 ns of timer
overhead. The first pass is discarded as warm-up.

**Real data: full NASDAQ TotalView-ITCH 5.0 day** (2019-01-30, 11.2 GB, 368.4M messages, 8,714 symbols):

| book | wall time | CPU time (user+sys) | throughput (wall) | throughput (CPU) |
|---|---:|---:|---:|---:|
| naive (`std::map` + `std::list`) | 361.4 s | 327.1 s | 1.02 M msgs/s | 1.13 M msgs/s |
| fast | 104.9 s | 77.7 s | **3.51 M msgs/s (3.4x)** | 4.74 M msgs/s (4.2x) |

- Both books apply all 368.4M messages with **0 rejected operations**: every execute, cancel, delete and replace finds its order. Every book is empty at the close, as it should be.
- Per-message latency for the fast book over the full day (parse + apply, `--latency`): **p50 168 ns, p99 1083 ns, p99.9 3337 ns**. The max is 16 ms, which is a page fault or OS preemption, since nothing is pinned on macOS.
- The 11 GB file does not fit in the page cache next to everything else on a 16 GB machine. Wall time therefore includes disk reads: the fast run was about 74% CPU-bound. The CPU-time column is the engine's own cost.

**Replay** (synthetic ITCH, 20M messages, 500 stocks, 2.76M resting orders at the end):

| book | time | throughput |
|---|---:|---:|
| naive (`std::map` + `std::list`) | 17.3 s | 1.16 M msgs/s |
| fast | 6.3 s | 3.16 M msgs/s (**2.7x**) |

**Replay with per-message latency** (5M messages, 64 stocks, `lob_bench`):

| book | msgs/s | p50 | p99 | p99.9 |
|---|---:|---:|---:|---:|
| naive | 1.70 M | 474 ns | 1561 ns | 3582 ns |
| fast | 4.45 M | 194 ns | 567 ns | 3185 ns |

**Per operation** (1M resting orders, 100 levels per side, `lob_bench`):

| op | naive p50 | naive p99 | fast p50 | fast p99 | p99 gain |
|---|---:|---:|---:|---:|---:|
| add | 141 | 1575 | 127 | 448 | 3.5x |
| partial cancel | 10 | 293 | 254 | 597 | 0.5x |
| execute (full) | 569 | 1002 | 290 | 640 | 1.6x |
| delete | 672 | 1141 | 267 | 608 | 1.9x |
| match (aggressive limit) | 140 | 691 | 116 | 431 | 1.6x |

Google Benchmark (`lob_micro`), add + delete pair at 100k depth: naive 227 ns, fast 133 ns.
Memory: the fast book holds 1M resting orders in about 74 MB (pool + index + levels).

**Known weak spot: partial cancel.** The fast book keeps a running total per level, so a
partial cancel must find the order's level. That costs a branchy search over about 100
levels at a random price. The naive book doesn't maintain totals (it sums them when
queried), so its partial cancel is a single list-node write. The next step is a
price-indexed array of levels around the mid, which makes level lookup O(1) and branch-free.

**A hash-function lesson.** An identity-like hash (keep the low bits of the order ID)
looked 2x faster for `add` in the per-op table. Google Benchmark then showed it at
**70 µs/op**. Resting IDs form one long contiguous cluster, and new IDs eventually wrap
past the table mask into it, so linear probing walks the whole run. A real ITCH day has
exactly this sliding-window ID pattern, so the index uses a mixing hash (murmur finalizer).

## Data

Real data comes from `scripts/fetch_sample.sh`, which downloads a full TotalView-ITCH 5.0
day from `emi.nasdaq.com` into `data/`. That data is gitignored. The synthetic generator
(`lob_gen_itch`) is used for tests and quick benchmarks. Its stream is byte-identical across
platforms (its own splitmix64 RNG). Every E/C/X/D/U references a live order, so replay must
end with `rejected == 0`. Its mid price random-walks and adds never match in replay mode,
so synthetic books can end up crossed. The real feed does not show that.

## Scope

Single-threaded, in-memory, one machine. No networking, no order-entry gateway, no
self-trade prevention (orders carry no owner). The pybind11 bindings, Parquet signal export,
SPSC parser→book thread split, and a price-indexed level array were left out of this
version.

## Talking points

- **Integer prices**: exact equality and ordering, cheap hashing, no rounding drift.
- **Pool + 32-bit handles**: no allocator on the hot path. Handles stay valid when the pool grows (pointers would not), they are half the size of pointers, and nodes are contiguous.
- **Why `std::map` is slow**: one heap node per level and per order, plus pointer chasing on every lookup. The fast book replaces it with a flat vector with the best price at the back.
- **Proving the fast book is correct**: differential testing against the naive book, golden replays, invariants, and sanitizers.
- **Multi-threaded version**: SPSC ring buffer from the feed handler to the book threads, one book shard per core, kernel-bypass NICs.
