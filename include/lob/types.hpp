#pragma once

#include <cstdint>
#include <limits>

namespace lob {

using Price = std::int64_t;      // price in ticks (ITCH: 1/10000 dollar)
using Qty = std::uint32_t;
using OrderId = std::uint64_t;
using Timestamp = std::uint64_t; // nanoseconds since midnight

// Reserved: used as the empty-slot marker in the fast book's hash index.
inline constexpr OrderId kInvalidId = std::numeric_limits<OrderId>::max();

enum class Side : std::uint8_t { Buy, Sell };

constexpr Side opposite(Side s) { return s == Side::Buy ? Side::Sell : Side::Buy; }

struct Order {
  OrderId id;
  Price price;
  Qty qty;
  Side side;
  Timestamp ts;
  bool operator==(const Order&) const = default;
};

struct Trade {
  OrderId maker;
  OrderId taker;
  Price price;
  Qty qty;
  Timestamp ts;
  bool operator==(const Trade&) const = default;
};

struct LevelView {
  Price price;
  std::uint64_t qty;
  std::uint32_t count;
  bool operator==(const LevelView&) const = default;
};

}  // namespace lob
