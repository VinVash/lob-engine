#include <gtest/gtest.h>

#include <cstring>
#include <vector>

#include "lob/fast_book.hpp"
#include "lob/itch.hpp"
#include "lob/itch_gen.hpp"
#include "lob/itch_writer.hpp"
#include "lob/naive_book.hpp"
#include "lob/replay.hpp"

using namespace lob;

namespace {
struct Capture : itch::NullHandler {
  std::vector<itch::AddOrder> adds;
  std::vector<itch::OrderExecuted> execs;
  std::vector<itch::OrderCancel> cancels;
  std::vector<itch::OrderDelete> deletes;
  std::vector<itch::OrderReplace> replaces;
  std::vector<itch::NonCrossTrade> trades;
  std::vector<itch::StockDirectory> dirs;
  std::vector<itch::SystemEvent> sys;
  std::vector<char> other;
  void on_add(const itch::AddOrder& m) { adds.push_back(m); }
  void on_executed(const itch::OrderExecuted& m) { execs.push_back(m); }
  void on_cancel(const itch::OrderCancel& m) { cancels.push_back(m); }
  void on_delete(const itch::OrderDelete& m) { deletes.push_back(m); }
  void on_replace(const itch::OrderReplace& m) { replaces.push_back(m); }
  void on_trade(const itch::NonCrossTrade& m) { trades.push_back(m); }
  void on_directory(const itch::StockDirectory& m) { dirs.push_back(m); }
  void on_system(const itch::SystemEvent& m) { sys.push_back(m); }
  void on_other(char t) { other.push_back(t); }
};
}  // namespace

TEST(Itch, BigEndianHelpers) {
  const std::uint8_t b[8] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
  EXPECT_EQ(itch::be16(b), 0x0102u);
  EXPECT_EQ(itch::be32(b), 0x01020304u);
  EXPECT_EQ(itch::be48(b), 0x010203040506ull);
  EXPECT_EQ(itch::be64(b), 0x0102030405060708ull);
}

TEST(Itch, KnownBytesForAddOrder) {
  itch::Writer w;
  w.add(7, 0x0000123456789AULL, 0x1122334455667788ULL, Side::Sell, 300, "AAPL", 1'500'000);
  ASSERT_EQ(w.buf.size(), 2u + 36u);
  EXPECT_EQ(w.buf[0], 0);
  EXPECT_EQ(w.buf[1], 36);
  EXPECT_EQ(w.buf[2], 'A');
  EXPECT_EQ(w.buf[3], 0);  // locate hi
  EXPECT_EQ(w.buf[4], 7);  // locate lo
  EXPECT_EQ(w.buf[2 + 19], 'S');
  EXPECT_EQ(std::memcmp(&w.buf[2 + 24], "AAPL    ", 8), 0);
}

TEST(Itch, RoundTripAllTypes) {
  itch::Writer w;
  w.system_event(0, 1, 'O');
  w.stock_directory(3, 2, "MSFT");
  w.add(3, 3, 100, Side::Buy, 200, "MSFT", 4'000'000);
  w.add(3, 4, 101, Side::Sell, 50, "MSFT", 4'010'000, true);
  w.executed(3, 5, 100, 20, 9001);
  w.executed_with_price(3, 6, 100, 30, 9002, 3'990'000, 'N');
  w.cancel(3, 7, 101, 10);
  w.replace(3, 8, 100, 102, 75, 4'005'000);
  w.del(3, 9, 102);
  w.trade(3, 10, 0, Side::Buy, 400, "MSFT", 4'001'000, 9003);
  Capture c;
  EXPECT_EQ(itch::parse_all(w.buf.data(), w.buf.size(), c), 10u);

  ASSERT_EQ(c.sys.size(), 1u);
  EXPECT_EQ(c.sys[0].code, 'O');
  ASSERT_EQ(c.dirs.size(), 1u);
  EXPECT_EQ(std::string(c.dirs[0].stock, 8), "MSFT    ");
  ASSERT_EQ(c.adds.size(), 2u);
  EXPECT_EQ(c.adds[0].ref, 100u);
  EXPECT_EQ(c.adds[0].side, Side::Buy);
  EXPECT_EQ(c.adds[0].shares, 200u);
  EXPECT_EQ(c.adds[0].price, 4'000'000u);
  EXPECT_EQ(c.adds[0].h.locate, 3u);
  EXPECT_EQ(c.adds[0].h.ts, 3u);
  EXPECT_FALSE(c.adds[0].mpid);
  EXPECT_TRUE(c.adds[1].mpid);
  EXPECT_EQ(c.adds[1].side, Side::Sell);
  ASSERT_EQ(c.execs.size(), 2u);
  EXPECT_EQ(c.execs[0].shares, 20u);
  EXPECT_EQ(c.execs[0].match, 9001u);
  EXPECT_FALSE(c.execs[0].with_price);
  EXPECT_TRUE(c.execs[1].with_price);
  EXPECT_EQ(c.execs[1].printable, 'N');
  EXPECT_EQ(c.execs[1].price, 3'990'000u);
  ASSERT_EQ(c.cancels.size(), 1u);
  EXPECT_EQ(c.cancels[0].shares, 10u);
  ASSERT_EQ(c.replaces.size(), 1u);
  EXPECT_EQ(c.replaces[0].old_ref, 100u);
  EXPECT_EQ(c.replaces[0].new_ref, 102u);
  EXPECT_EQ(c.replaces[0].shares, 75u);
  EXPECT_EQ(c.replaces[0].price, 4'005'000u);
  ASSERT_EQ(c.deletes.size(), 1u);
  EXPECT_EQ(c.deletes[0].ref, 102u);
  ASSERT_EQ(c.trades.size(), 1u);
  EXPECT_EQ(c.trades[0].shares, 400u);
  EXPECT_EQ(c.trades[0].match, 9003u);
  EXPECT_TRUE(c.other.empty());
}

TEST(Itch, SkipsUnknownTypesAndStopsAtTruncation) {
  itch::Writer w;
  w.add(1, 1, 1, Side::Buy, 1, "X", 1);
  // Unknown message type 'Z' with a 5-byte body.
  for (int b : {0, 5, int('Z'), 0, 0, 0, 0}) w.buf.push_back(static_cast<std::uint8_t>(b));
  w.del(1, 2, 1);
  const std::size_t full = w.buf.size();
  w.cancel(1, 3, 1, 1);
  Capture c;
  // Cut the last message in half: parser must stop cleanly before it.
  EXPECT_EQ(itch::parse_all(w.buf.data(), full + 10, c), 3u);
  EXPECT_EQ(c.adds.size(), 1u);
  EXPECT_EQ(c.deletes.size(), 1u);
  EXPECT_TRUE(c.cancels.empty());
  ASSERT_EQ(c.other.size(), 1u);
  EXPECT_EQ(c.other[0], 'Z');
}

TEST(Itch, ReplayRebuildsBook) {
  itch::Writer w;
  w.stock_directory(1, 0, "AAA");
  w.add(1, 1, 10, Side::Buy, 100, "AAA", 10'000);
  w.add(1, 2, 11, Side::Buy, 200, "AAA", 10'100);
  w.add(1, 3, 12, Side::Sell, 300, "AAA", 10'200);
  w.executed(1, 4, 11, 50, 1);
  w.cancel(1, 5, 12, 100);
  w.replace(1, 6, 10, 13, 400, 10'150);
  w.del(1, 7, 999);  // unknown ref -> counted as rejected
  auto rp = std::make_unique<Replayer<FastBook>>();
  itch::parse_all(w.buf.data(), w.buf.size(), *rp);
  const FastBook& b = *rp->book_if(1);
  EXPECT_EQ(rp->symbol(1), "AAA");
  EXPECT_EQ(b.best_bid(), 10'150);
  EXPECT_EQ(b.level_qty(Side::Buy, 10'150), 400u);
  EXPECT_EQ(b.level_qty(Side::Buy, 10'100), 150u);
  EXPECT_EQ(b.best_ask(), 10'200);
  EXPECT_EQ(b.level_qty(Side::Sell, 10'200), 200u);
  EXPECT_EQ(b.find(13)->side, Side::Buy);
  EXPECT_EQ(rp->rejected(), 1u);
  EXPECT_EQ(rp->counts()['A'], 3u);
}

// The generator only references live orders, so every op must apply.
TEST(Itch, GeneratedStreamAppliesCleanly) {
  const auto buf = generate_itch(GenConfig{4, 200'000, 99});
  auto fast = std::make_unique<Replayer<FastBook>>();
  auto naive = std::make_unique<Replayer<NaiveBook>>();
  EXPECT_EQ(itch::parse_all(buf.data(), buf.size(), *fast), 200'000u);
  itch::parse_all(buf.data(), buf.size(), *naive);
  EXPECT_EQ(fast->rejected(), 0u);
  EXPECT_EQ(naive->rejected(), 0u);
  for (std::uint16_t loc = 1; loc <= 4; ++loc) {
    const auto* f = fast->book_if(loc);
    const auto* n = naive->book_if(loc);
    EXPECT_TRUE(f->check_invariants());
    EXPECT_EQ(f->depth(Side::Buy, 1000), n->depth(Side::Buy, 1000));
    EXPECT_EQ(f->depth(Side::Sell, 1000), n->depth(Side::Sell, 1000));
  }
}
