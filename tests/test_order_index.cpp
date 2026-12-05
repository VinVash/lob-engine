#include <gtest/gtest.h>

#include <unordered_map>

#include "lob/itch_gen.hpp"
#include "lob/order_index.hpp"

using lob::OrderIndex;

TEST(OrderIndex, InsertFindErase) {
  OrderIndex idx(4);
  idx.insert(10, 1);
  idx.insert(20, 2);
  EXPECT_EQ(idx.find(10), 1u);
  EXPECT_EQ(idx.find(20), 2u);
  EXPECT_EQ(idx.find(30), OrderIndex::kMissing);
  EXPECT_TRUE(idx.erase(10));
  EXPECT_FALSE(idx.erase(10));
  EXPECT_EQ(idx.find(10), OrderIndex::kMissing);
  EXPECT_EQ(idx.size(), 1u);
}

// Randomized against std::unordered_map, seed 123: exercises growth and
// backward-shift deletion across wrapped probe sequences.
TEST(OrderIndex, MatchesUnorderedMap) {
  lob::SplitMix64 rng(123);
  OrderIndex idx(8);
  std::unordered_map<std::uint64_t, std::uint32_t> ref;
  for (std::uint32_t step = 0; step < 200'000; ++step) {
    const std::uint64_t key = rng.below(5'000);
    if (rng.below(2)) {
      if (!ref.count(key)) {
        idx.insert(key, step);
        ref[key] = step;
      }
    } else {
      EXPECT_EQ(idx.erase(key), ref.erase(key) == 1);
    }
    if (step % 997 == 0) {
      for (const auto& [k, v] : ref) ASSERT_EQ(idx.find(k), v);
    }
  }
  EXPECT_EQ(idx.size(), ref.size());
}
