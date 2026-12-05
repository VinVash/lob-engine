// Differential (oracle) test: random operations from a fixed seed go through
// both NaiveBook and FastBook; results, trades and top of book must be
// identical after every step. Scale with LOB_DIFF_OPS (default 500k per seed).
#include <gtest/gtest.h>

#include <cstdlib>
#include <vector>

#include "lob/fast_book.hpp"
#include "lob/itch_gen.hpp"
#include "lob/naive_book.hpp"

using namespace lob;

namespace {

std::size_t ops_from_env() {
  if (const char* s = std::getenv("LOB_DIFF_OPS")) return std::strtoull(s, nullptr, 10);
  return 500'000;
}

void run_differential(std::uint64_t seed, std::size_t ops) {
  SCOPED_TRACE("seed=" + std::to_string(seed));
  SplitMix64 rng(seed);
  NaiveBook naive;
  FastBook fast(16);  // tiny reserve: exercise pool + index growth
  std::vector<OrderId> ids;  // ids ever used; some are dead, which tests unknown-id paths
  std::vector<Trade> tn, tf;
  OrderId next = 1;
  constexpr Price kMid = 10'000;

  auto rand_id = [&]() -> OrderId { return ids.empty() ? 999'999 : ids[rng.below(ids.size())]; };

  for (std::size_t step = 0; step < ops; ++step) {
    const auto r = rng.below(100);
    const Side side = rng.below(2) ? Side::Buy : Side::Sell;
    // Prices straddle the mid so limit orders cross often.
    const Price px = kMid + static_cast<Price>(rng.below(41)) - 20;
    const auto qty = static_cast<Qty>(1 + rng.below(rng.below(10) == 0 ? 2000 : 200));
    const Timestamp ts = step;

    if (r < 30) {  // passive add (may leave book crossed; add never matches)
      // Keep adds passive relative to the opposite side to keep the book sane.
      const Order o{next, side == Side::Buy ? px - 25 : px + 25, qty, side, ts};
      ASSERT_EQ(naive.add(o), fast.add(o)) << "step " << step;
      ids.push_back(next++);
    } else if (r < 50) {  // aggressive or passive limit
      const Order o{next, px, qty, side, ts};
      tn.clear();
      tf.clear();
      naive.submit_limit(o, tn);
      fast.submit_limit(o, tf);
      ASSERT_EQ(tn, tf) << "step " << step;
      ids.push_back(next++);
    } else if (r < 55) {  // market
      tn.clear();
      tf.clear();
      naive.submit_market(next, side, qty, ts, tn);
      fast.submit_market(next, side, qty, ts, tf);
      ASSERT_EQ(tn, tf) << "step " << step;
      ++next;
    } else if (r < 68) {
      const OrderId id = rand_id();
      ASSERT_EQ(naive.cancel(id, qty / 4), fast.cancel(id, qty / 4)) << "step " << step;
    } else if (r < 78) {
      const OrderId id = rand_id();
      ASSERT_EQ(naive.execute(id, qty), fast.execute(id, qty)) << "step " << step;
    } else if (r < 92) {
      const OrderId id = rand_id();
      ASSERT_EQ(naive.remove(id), fast.remove(id)) << "step " << step;
    } else if (r < 98) {
      const OrderId id = rand_id();
      const OrderId nid = rng.below(10) == 0 ? id : next;  // sometimes keep the same id
      const Order o{nid, side == Side::Buy ? px - 25 : px + 25, qty, side, ts};
      ASSERT_EQ(naive.replace(id, o), fast.replace(id, o)) << "step " << step;
      if (nid == next) ids.push_back(next++);
    } else {  // duplicate-id add must be rejected by both
      const OrderId id = rand_id();
      const Order o{id, px, qty, side, ts};
      ASSERT_EQ(naive.add(o), fast.add(o)) << "step " << step;
    }

    ASSERT_EQ(naive.best_bid(), fast.best_bid()) << "step " << step;
    ASSERT_EQ(naive.best_ask(), fast.best_ask()) << "step " << step;
    ASSERT_EQ(naive.order_count(), fast.order_count()) << "step " << step;
    if (step % 16 == 0) {
      ASSERT_EQ(naive.depth(Side::Buy, 5), fast.depth(Side::Buy, 5)) << "step " << step;
      ASSERT_EQ(naive.depth(Side::Sell, 5), fast.depth(Side::Sell, 5)) << "step " << step;
    }
    if (step % 256 == 0) {
      ASSERT_TRUE(fast.check_invariants()) << "step " << step;
      ASSERT_TRUE(naive.check_invariants()) << "step " << step;
    }
    if (ids.size() > 4096) ids.erase(ids.begin(), ids.begin() + 2048);
  }
  // Final full comparison of every resting order.
  ASSERT_TRUE(fast.check_invariants());
  ASSERT_EQ(naive.depth(Side::Buy, 1'000'000), fast.depth(Side::Buy, 1'000'000));
  ASSERT_EQ(naive.depth(Side::Sell, 1'000'000), fast.depth(Side::Sell, 1'000'000));
  for (OrderId id = 1; id < next; ++id) ASSERT_EQ(naive.find(id), fast.find(id)) << "id " << id;
}

}  // namespace

TEST(Differential, Seed1) { run_differential(1, ops_from_env()); }
TEST(Differential, Seed2) { run_differential(2, ops_from_env()); }
TEST(Differential, Seed20261205) { run_differential(20261205, ops_from_env()); }
