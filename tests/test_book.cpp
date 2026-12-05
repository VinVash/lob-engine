// One test per book rule, run against both the naive and the fast book.
#include <gtest/gtest.h>

#include "lob/fast_book.hpp"
#include "lob/naive_book.hpp"

using namespace lob;

template <class Book>
class BookTest : public ::testing::Test {
 protected:
  Book b;
  void TearDown() override { EXPECT_TRUE(b.check_invariants()); }
};

using Books = ::testing::Types<NaiveBook, FastBook>;
TYPED_TEST_SUITE(BookTest, Books);

namespace {
Order buy(OrderId id, Price p, Qty q, Timestamp ts = 0) { return {id, p, q, Side::Buy, ts}; }
Order sell(OrderId id, Price p, Qty q, Timestamp ts = 0) { return {id, p, q, Side::Sell, ts}; }
}  // namespace

TYPED_TEST(BookTest, EmptyBookHasNoTopOfBook) {
  EXPECT_FALSE(this->b.best_bid());
  EXPECT_FALSE(this->b.best_ask());
  EXPECT_EQ(this->b.order_count(), 0u);
}

TYPED_TEST(BookTest, AddSetsBestBidAndAsk) {
  auto& b = this->b;
  EXPECT_TRUE(b.add(buy(1, 99, 10)));
  EXPECT_TRUE(b.add(buy(2, 100, 10)));
  EXPECT_TRUE(b.add(sell(3, 102, 10)));
  EXPECT_TRUE(b.add(sell(4, 101, 10)));
  EXPECT_EQ(b.best_bid(), 100);
  EXPECT_EQ(b.best_ask(), 101);
  EXPECT_EQ(b.level_count(Side::Buy), 2u);
}

TYPED_TEST(BookTest, RejectsDuplicateIdAndZeroQty) {
  auto& b = this->b;
  EXPECT_TRUE(b.add(buy(1, 100, 10)));
  EXPECT_FALSE(b.add(buy(1, 101, 10)));
  EXPECT_FALSE(b.add(buy(2, 100, 0)));
  EXPECT_EQ(b.order_count(), 1u);
}

TYPED_TEST(BookTest, PricePriority) {
  auto& b = this->b;
  b.add(sell(1, 101, 10));
  b.add(sell(2, 100, 10));
  const auto t = b.submit_limit(buy(9, 101, 10));
  ASSERT_EQ(t.size(), 1u);
  EXPECT_EQ(t[0], (Trade{2, 9, 100, 10, 0}));
  EXPECT_EQ(b.best_ask(), 101);
}

TYPED_TEST(BookTest, FifoWithinLevel) {
  auto& b = this->b;
  b.add(buy(1, 100, 10));
  b.add(buy(2, 100, 10));
  b.add(buy(3, 100, 10));
  const auto t = b.submit_limit(sell(9, 100, 25));
  ASSERT_EQ(t.size(), 3u);
  EXPECT_EQ(t[0].maker, 1u);
  EXPECT_EQ(t[1].maker, 2u);
  EXPECT_EQ(t[2].maker, 3u);
  EXPECT_EQ(t[2].qty, 5u);
  EXPECT_EQ(b.find(3)->qty, 5u);
}

TYPED_TEST(BookTest, PartialFillOfResting) {
  auto& b = this->b;
  b.add(sell(1, 100, 100));
  const auto t = b.submit_limit(buy(9, 100, 30));
  ASSERT_EQ(t.size(), 1u);
  EXPECT_EQ(t[0].qty, 30u);
  EXPECT_EQ(b.find(1)->qty, 70u);
  EXPECT_EQ(b.level_qty(Side::Sell, 100), 70u);
  EXPECT_FALSE(b.find(9));  // fully filled taker doesn't rest
}

TYPED_TEST(BookTest, ExactFillRemovesLevel) {
  auto& b = this->b;
  b.add(sell(1, 100, 50));
  const auto t = b.submit_limit(buy(9, 100, 50));
  ASSERT_EQ(t.size(), 1u);
  EXPECT_FALSE(b.best_ask());
  EXPECT_FALSE(b.best_bid());
  EXPECT_EQ(b.order_count(), 0u);
}

TYPED_TEST(BookTest, LimitRemainderRests) {
  auto& b = this->b;
  b.add(sell(1, 100, 10));
  const auto t = b.submit_limit(buy(9, 101, 25));
  ASSERT_EQ(t.size(), 1u);
  EXPECT_EQ(b.best_bid(), 101);
  EXPECT_EQ(b.find(9)->qty, 15u);
  EXPECT_FALSE(b.best_ask());
}

TYPED_TEST(BookTest, NonCrossingLimitJustRests) {
  auto& b = this->b;
  b.add(sell(1, 101, 10));
  EXPECT_TRUE(b.submit_limit(buy(9, 100, 10)).empty());
  EXPECT_EQ(b.best_bid(), 100);
  EXPECT_EQ(b.best_ask(), 101);
}

TYPED_TEST(BookTest, MarketOrderSweepsThreeLevels) {
  auto& b = this->b;
  b.add(sell(1, 100, 10));
  b.add(sell(2, 101, 10));
  b.add(sell(3, 102, 10));
  b.add(sell(4, 103, 10));
  const auto t = b.submit_market(9, Side::Buy, 25, 7);
  ASSERT_EQ(t.size(), 3u);
  EXPECT_EQ(t[0], (Trade{1, 9, 100, 10, 7}));
  EXPECT_EQ(t[1], (Trade{2, 9, 101, 10, 7}));
  EXPECT_EQ(t[2], (Trade{3, 9, 102, 5, 7}));
  EXPECT_EQ(b.best_ask(), 102);
  EXPECT_EQ(b.level_qty(Side::Sell, 102), 5u);
  EXPECT_FALSE(b.find(9));  // market orders never rest
}

TYPED_TEST(BookTest, MarketOrderOnEmptyBook) {
  EXPECT_TRUE(this->b.submit_market(9, Side::Sell, 100, 0).empty());
  EXPECT_EQ(this->b.order_count(), 0u);
}

TYPED_TEST(BookTest, MarketOrderLargerThanBookDrainsIt) {
  auto& b = this->b;
  b.add(buy(1, 100, 10));
  b.add(buy(2, 99, 10));
  const auto t = b.submit_market(9, Side::Sell, 1000, 0);
  EXPECT_EQ(t.size(), 2u);
  EXPECT_FALSE(b.best_bid());
}

TYPED_TEST(BookTest, CancelUnknownIdReturnsFalse) {
  EXPECT_FALSE(this->b.cancel(42, 10));
  EXPECT_FALSE(this->b.remove(42));
  EXPECT_FALSE(this->b.execute(42, 1));
  EXPECT_FALSE(this->b.replace(42, buy(43, 100, 1)));
}

TYPED_TEST(BookTest, PartialCancelKeepsQueuePosition) {
  auto& b = this->b;
  b.add(sell(1, 100, 100));
  b.add(sell(2, 100, 100));
  EXPECT_TRUE(b.cancel(1, 50));
  EXPECT_EQ(b.level_qty(Side::Sell, 100), 150u);
  EXPECT_EQ(b.orders_at(Side::Sell, 100), (std::vector<OrderId>{1, 2}));
  const auto t = b.submit_market(9, Side::Buy, 60, 0);
  ASSERT_EQ(t.size(), 2u);
  EXPECT_EQ(t[0], (Trade{1, 9, 100, 50, 0}));
  EXPECT_EQ(t[1], (Trade{2, 9, 100, 10, 0}));
}

TYPED_TEST(BookTest, FullCancelRemovesOrder) {
  auto& b = this->b;
  b.add(sell(1, 100, 100));
  EXPECT_TRUE(b.cancel(1, 100));
  EXPECT_FALSE(b.find(1));
  EXPECT_FALSE(b.best_ask());
}

TYPED_TEST(BookTest, ReplaceLosesQueuePosition) {
  auto& b = this->b;
  b.add(buy(1, 100, 10));
  b.add(buy(2, 100, 10));
  // Replace's side is inherited from the old order (ITCH 'U' carries no side).
  EXPECT_TRUE(b.replace(1, sell(3, 100, 10)));
  EXPECT_FALSE(b.find(1));
  EXPECT_EQ(b.find(3)->side, Side::Buy);
  EXPECT_EQ(b.orders_at(Side::Buy, 100), (std::vector<OrderId>{2, 3}));
}

TYPED_TEST(BookTest, ReplaceMovesPrice) {
  auto& b = this->b;
  b.add(buy(1, 100, 10));
  EXPECT_TRUE(b.replace(1, buy(2, 105, 7)));
  EXPECT_EQ(b.best_bid(), 105);
  EXPECT_EQ(b.level_qty(Side::Buy, 100), 0u);
  EXPECT_EQ(b.level_count(Side::Buy), 1u);
}

TYPED_TEST(BookTest, ExecuteReducesThenRemoves) {
  auto& b = this->b;
  b.add(sell(1, 100, 10));
  EXPECT_TRUE(b.execute(1, 4));
  EXPECT_EQ(b.find(1)->qty, 6u);
  EXPECT_TRUE(b.execute(1, 6));
  EXPECT_FALSE(b.find(1));
  EXPECT_EQ(b.level_count(Side::Sell), 0u);
}

TYPED_TEST(BookTest, RemoveFromMiddleOfLevel) {
  auto& b = this->b;
  b.add(buy(1, 100, 1));
  b.add(buy(2, 100, 2));
  b.add(buy(3, 100, 3));
  EXPECT_TRUE(b.remove(2));
  EXPECT_EQ(b.orders_at(Side::Buy, 100), (std::vector<OrderId>{1, 3}));
  EXPECT_EQ(b.level_qty(Side::Buy, 100), 4u);
}

TYPED_TEST(BookTest, SelfCrossWithExistingIdIsRejected) {
  auto& b = this->b;
  b.add(sell(1, 100, 10));
  EXPECT_TRUE(b.submit_limit(buy(1, 100, 10)).empty());  // id already resting
  EXPECT_EQ(b.find(1)->qty, 10u);
}

TYPED_TEST(BookTest, DepthIsBestFirst) {
  auto& b = this->b;
  for (OrderId i = 1; i <= 5; ++i) b.add(buy(i, 100 - static_cast<Price>(i), 10));
  b.add(buy(6, 99, 5));
  const auto d = b.depth(Side::Buy, 2);
  ASSERT_EQ(d.size(), 2u);
  EXPECT_EQ(d[0], (LevelView{99, 15, 2}));
  EXPECT_EQ(d[1], (LevelView{98, 10, 1}));
}
