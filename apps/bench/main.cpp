// lob_bench: naive vs fast book, per-operation latency (p50/p99/p99.9) and
// replay throughput on an ITCH stream.
//
//   lob_bench [--orders N] [--itch FILE]   (default: generate a 5M-message stream)

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

#include "lob/fast_book.hpp"
#include "lob/itch_gen.hpp"
#include "lob/latency.hpp"
#include "lob/mapped_file.hpp"
#include "lob/naive_book.hpp"
#include "lob/replay.hpp"

using namespace lob;

namespace {

struct OpStats {
  Histogram add, cancel, execute, remove, match;
};

constexpr Price kMid = 1'000'000;  // $100.0000
constexpr Price kTick = 100;

std::vector<Order> make_orders(std::size_t n, std::uint64_t seed) {
  SplitMix64 rng(seed);
  std::vector<Order> v;
  v.reserve(n);
  for (std::size_t i = 0; i < n; ++i) {
    const Side s = rng.below(2) ? Side::Buy : Side::Sell;
    const Price off = kTick * static_cast<Price>(1 + rng.below(100));
    v.push_back(Order{i + 1, s == Side::Buy ? kMid - off : kMid + off,
                      static_cast<Qty>(1 + rng.below(1000)), s, i});
  }
  return v;
}

template <class Book>
void bench_ops(const std::vector<Order>& orders, OpStats& st) {
  SplitMix64 rng(7);
  std::vector<OrderId> ids;
  ids.reserve(orders.size());
  for (const auto& o : orders) ids.push_back(o.id);
  for (std::size_t i = ids.size(); i > 1; --i) std::swap(ids[i - 1], ids[rng.below(i)]);

  {
    Book b(orders.size());
    for (const auto& o : orders) {
      const auto c = ticks();
      b.add(o);
      st.add.record(ticks() - c);
    }
    const std::size_t third = ids.size() / 3;
    for (std::size_t i = 0; i < third; ++i) {  // partial cancel (keeps the order)
      const auto c = ticks();
      b.cancel(ids[i], 1);
      st.cancel.record(ticks() - c);
    }
    for (std::size_t i = third; i < 2 * third; ++i) {  // full execution
      const auto c = ticks();
      b.execute(ids[i], 1'000'000);
      st.execute.record(ticks() - c);
    }
    for (std::size_t i = 2 * third; i < ids.size(); ++i) {
      const auto c = ticks();
      b.remove(ids[i]);
      st.remove.record(ticks() - c);
    }
  }
  {  // aggressive limit orders against a book prefilled with half the orders
    Book b(orders.size());
    const std::size_t half = orders.size() / 2;
    for (std::size_t i = 0; i < half; ++i) b.add(orders[i]);
    std::vector<Trade> trades;
    trades.reserve(1024);
    OrderId next = orders.size() + 1;
    for (std::size_t i = half; i < orders.size(); ++i) {
      const Side s = (i & 1) ? Side::Buy : Side::Sell;
      const Order o{next++, s == Side::Buy ? kMid + 5 * kTick : kMid - 5 * kTick,
                    static_cast<Qty>(1 + rng.below(500)), s, i};
      trades.clear();
      const auto c = ticks();
      b.submit_limit(o, trades);
      st.match.record(ticks() - c);
      // Replenish liquidity (untimed) so the book doesn't drain.
      b.add(orders[i]);
    }
  }
}

template <class Book>
double bench_replay(const std::uint8_t* p, std::size_t n, std::uint64_t& msgs, Histogram* h) {
  auto rp = std::make_unique<Replayer<Book>>();
  std::size_t off = 0;
  msgs = 0;
  const auto t0 = std::chrono::steady_clock::now();
  if (h) {
    for (;;) {
      const auto c = ticks();
      const std::size_t used = itch::parse_one(p + off, n - off, *rp);
      if (!used) break;
      h->record(ticks() - c);
      off += used;
      ++msgs;
    }
  } else {
    while (std::size_t used = itch::parse_one(p + off, n - off, *rp)) {
      off += used;
      ++msgs;
    }
  }
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

void row(const char* op, const Histogram& a, const Histogram& b) {
  std::printf("| %-8s | %8.0f | %8.0f | %9.0f | %8.0f | %8.0f | %9.0f | %6.1fx |\n", op,
              a.percentile_ns(50), a.percentile_ns(99), a.percentile_ns(99.9), b.percentile_ns(50),
              b.percentile_ns(99), b.percentile_ns(99.9), a.percentile_ns(99) / std::max(1.0, b.percentile_ns(99)));
}

}  // namespace

int main(int argc, char** argv) {
  std::size_t n = 1'000'000;
  std::string itch_file;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--orders" && i + 1 < argc) n = std::stoull(argv[++i]);
    else if (a == "--itch" && i + 1 < argc) itch_file = argv[++i];
  }
  std::printf("calibrated tsc: %.3f ticks/ns\n\n", ticks_per_ns());

  // --- per-operation latency ---
  const auto orders = make_orders(n, 42);
  OpStats naive, fast;
  bench_ops<NaiveBook>(orders, naive);  // warm-up pass discarded
  naive = OpStats{};
  bench_ops<NaiveBook>(orders, naive);
  bench_ops<FastBook>(orders, fast);
  fast = OpStats{};
  bench_ops<FastBook>(orders, fast);

  std::printf("Per-operation latency, ns (%zu resting orders, 100 levels/side; includes ~rdtsc overhead)\n\n", n);
  std::printf("| op       | naive p50| naive p99| naive p99.9| fast p50 | fast p99 | fast p99.9| p99 gain|\n");
  std::printf("|----------|---------:|---------:|----------:|---------:|---------:|----------:|-------:|\n");
  row("add", naive.add, fast.add);
  row("cancel", naive.cancel, fast.cancel);
  row("execute", naive.execute, fast.execute);
  row("delete", naive.remove, fast.remove);
  row("match", naive.match, fast.match);
  {
    FastBook fb(n);
    for (const auto& o : orders) fb.add(o);
    std::printf("\nfast book memory with %zu resting orders: %.1f MB\n", n, fb.memory_bytes() / 1e6);
  }

  // --- replay throughput ---
  std::vector<std::uint8_t> gen;
  std::unique_ptr<MappedFile> mf;
  const std::uint8_t* p;
  std::size_t sz;
  if (!itch_file.empty()) {
    mf = std::make_unique<MappedFile>(itch_file);
    p = mf->data();
    sz = mf->size();
    std::printf("\nReplay of %s\n\n", itch_file.c_str());
  } else {
    gen = generate_itch(GenConfig{64, 5'000'000, 1});
    p = gen.data();
    sz = gen.size();
    std::printf("\nReplay of synthetic ITCH stream (5M messages, 64 stocks, in memory)\n\n");
  }
  std::uint64_t msgs = 0;
  bench_replay<NaiveBook>(p, sz, msgs, nullptr);  // warm-up (page in)
  const double tn = bench_replay<NaiveBook>(p, sz, msgs, nullptr);
  const double tf = bench_replay<FastBook>(p, sz, msgs, nullptr);
  Histogram hn, hf;
  bench_replay<NaiveBook>(p, sz, msgs, &hn);
  bench_replay<FastBook>(p, sz, msgs, &hf);
  std::printf("| book  | msgs/s (M) | time (s) | p50 ns | p99 ns | p99.9 ns |\n");
  std::printf("|-------|-----------:|---------:|-------:|-------:|---------:|\n");
  std::printf("| naive | %10.2f | %8.3f | %6.0f | %6.0f | %8.0f |\n", msgs / tn / 1e6, tn, hn.percentile_ns(50),
              hn.percentile_ns(99), hn.percentile_ns(99.9));
  std::printf("| fast  | %10.2f | %8.3f | %6.0f | %6.0f | %8.0f |\n", msgs / tf / 1e6, tf, hf.percentile_ns(50),
              hf.percentile_ns(99), hf.percentile_ns(99.9));
  std::printf("\nmessages: %llu, throughput speedup: %.2fx\n", (unsigned long long)msgs, tn / tf);
  return 0;
}
