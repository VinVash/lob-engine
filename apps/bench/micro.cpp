// Google Benchmark micro-benchmarks: naive vs fast book.
#include <benchmark/benchmark.h>

#include <vector>

#include "lob/fast_book.hpp"
#include "lob/itch_gen.hpp"
#include "lob/naive_book.hpp"

using namespace lob;

namespace {

constexpr Price kMid = 1'000'000, kTick = 100;

Order rand_order(SplitMix64& rng, OrderId id) {
  const Side s = rng.below(2) ? Side::Buy : Side::Sell;
  const Price off = kTick * static_cast<Price>(1 + rng.below(100));
  return Order{id, s == Side::Buy ? kMid - off : kMid + off, static_cast<Qty>(1 + rng.below(1000)), s, id};
}

// Add then delete one order on a book holding ~state.range(0) resting orders.
template <class Book>
void BM_AddDelete(benchmark::State& state) {
  const auto depth = static_cast<std::size_t>(state.range(0));
  SplitMix64 rng(1);
  Book b(depth + 16);
  for (std::size_t i = 0; i < depth; ++i) b.add(rand_order(rng, i + 1));
  OrderId id = depth + 1;
  for (auto _ : state) {
    const Order o = rand_order(rng, id++);
    b.add(o);
    b.remove(o.id);
  }
  state.SetItemsProcessed(state.iterations() * 2);
}

// Aggressive order that takes liquidity, then the liquidity is replaced.
template <class Book>
void BM_Match(benchmark::State& state) {
  const auto depth = static_cast<std::size_t>(state.range(0));
  SplitMix64 rng(2);
  Book b(depth + 16);
  for (std::size_t i = 0; i < depth; ++i) b.add(rand_order(rng, i + 1));
  OrderId id = depth + 1;
  std::vector<Trade> trades;
  trades.reserve(256);
  bool buy = true;
  for (auto _ : state) {
    trades.clear();
    const Side s = buy ? Side::Buy : Side::Sell;
    b.submit_limit(Order{id++, buy ? kMid + 3 * kTick : kMid - 3 * kTick, 200, s, id}, trades);
    benchmark::DoNotOptimize(trades.data());
    b.add(rand_order(rng, id++));
    buy = !buy;
  }
}

}  // namespace

BENCHMARK(BM_AddDelete<NaiveBook>)->Arg(1'000)->Arg(100'000);
BENCHMARK(BM_AddDelete<FastBook>)->Arg(1'000)->Arg(100'000);
BENCHMARK(BM_Match<NaiveBook>)->Arg(1'000)->Arg(100'000);
BENCHMARK(BM_Match<FastBook>)->Arg(1'000)->Arg(100'000);

BENCHMARK_MAIN();
