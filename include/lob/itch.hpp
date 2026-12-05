#pragma once
// NASDAQ TotalView-ITCH 5.0 decoder (the subset that affects the book).
//
// Stream framing: each message is preceded by a 2-byte big-endian length.
// All integers are big-endian; prices are 4-byte ints with 4 implied decimals;
// timestamps are 6-byte nanoseconds since midnight; symbols are 8-byte
// space-padded ASCII. Header (all messages): type(1) locate(2) tracking(2) ts(6).

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "lob/types.hpp"

namespace lob::itch {

inline std::uint16_t be16(const std::uint8_t* p) {
  return static_cast<std::uint16_t>((p[0] << 8) | p[1]);
}
inline std::uint32_t be32(const std::uint8_t* p) {
  std::uint32_t v;
  std::memcpy(&v, p, 4);
  return __builtin_bswap32(v);
}
inline std::uint64_t be64(const std::uint8_t* p) {
  std::uint64_t v;
  std::memcpy(&v, p, 8);
  return __builtin_bswap64(v);
}
inline std::uint64_t be48(const std::uint8_t* p) {
  return (static_cast<std::uint64_t>(be16(p)) << 32) | be32(p + 2);
}

struct Header {
  std::uint16_t locate;
  std::uint16_t tracking;
  std::uint64_t ts;
};
struct SystemEvent {
  Header h;
  char code;
};
struct StockDirectory {
  Header h;
  char stock[8];
};
struct AddOrder {  // 'A' and 'F'
  Header h;
  std::uint64_t ref;
  Side side;
  std::uint32_t shares;
  char stock[8];
  std::uint32_t price;
  bool mpid;
};
struct OrderExecuted {  // 'E' and 'C'
  Header h;
  std::uint64_t ref;
  std::uint32_t shares;
  std::uint64_t match;
  bool with_price;
  char printable;
  std::uint32_t price;
};
struct OrderCancel {
  Header h;
  std::uint64_t ref;
  std::uint32_t shares;
};
struct OrderDelete {
  Header h;
  std::uint64_t ref;
};
struct OrderReplace {
  Header h;
  std::uint64_t old_ref;
  std::uint64_t new_ref;
  std::uint32_t shares;
  std::uint32_t price;
};
struct NonCrossTrade {  // 'P'
  Header h;
  std::uint64_t ref;
  Side side;
  std::uint32_t shares;
  char stock[8];
  std::uint32_t price;
  std::uint64_t match;
};

// Message lengths (excluding the 2-byte prefix) for the types we decode.
enum : std::size_t {
  kLenS = 12, kLenR = 39, kLenA = 36, kLenF = 40, kLenE = 31, kLenC = 36,
  kLenX = 23, kLenD = 19, kLenU = 35, kLenP = 44,
};

// Inherit and override what you need (static dispatch, no virtuals).
struct NullHandler {
  void on_system(const SystemEvent&) {}
  void on_directory(const StockDirectory&) {}
  void on_add(const AddOrder&) {}
  void on_executed(const OrderExecuted&) {}
  void on_cancel(const OrderCancel&) {}
  void on_delete(const OrderDelete&) {}
  void on_replace(const OrderReplace&) {}
  void on_trade(const NonCrossTrade&) {}
  void on_other(char /*type*/) {}
};

// Decodes one length-prefixed message at p and dispatches it to h.
// Returns bytes consumed (prefix included), or 0 if no complete message is left.
template <class H>
inline std::size_t parse_one(const std::uint8_t* p, std::size_t avail, H& h) {
  if (avail < 2) [[unlikely]]
    return 0;
  const std::size_t len = be16(p);
  if (len == 0 || avail < 2 + len) [[unlikely]]
    return 0;
  const std::uint8_t* m = p + 2;
  const char type = static_cast<char>(m[0]);
  const Header hdr{be16(m + 1), be16(m + 3), be48(m + 5)};
  auto side_of = [](std::uint8_t c) { return c == 'B' ? Side::Buy : Side::Sell; };

  switch (type) {
    case 'A':
    case 'F': {
      if (len < kLenA) [[unlikely]]
        break;
      AddOrder a{hdr, be64(m + 11), side_of(m[19]), be32(m + 20), {}, be32(m + 32), type == 'F'};
      std::memcpy(a.stock, m + 24, 8);
      h.on_add(a);
      return 2 + len;
    }
    case 'E':
      if (len < kLenE) [[unlikely]]
        break;
      h.on_executed(OrderExecuted{hdr, be64(m + 11), be32(m + 19), be64(m + 23), false, 'Y', 0});
      return 2 + len;
    case 'C':
      if (len < kLenC) [[unlikely]]
        break;
      h.on_executed(OrderExecuted{hdr, be64(m + 11), be32(m + 19), be64(m + 23), true,
                                  static_cast<char>(m[31]), be32(m + 32)});
      return 2 + len;
    case 'X':
      if (len < kLenX) [[unlikely]]
        break;
      h.on_cancel(OrderCancel{hdr, be64(m + 11), be32(m + 19)});
      return 2 + len;
    case 'D':
      if (len < kLenD) [[unlikely]]
        break;
      h.on_delete(OrderDelete{hdr, be64(m + 11)});
      return 2 + len;
    case 'U':
      if (len < kLenU) [[unlikely]]
        break;
      h.on_replace(OrderReplace{hdr, be64(m + 11), be64(m + 19), be32(m + 27), be32(m + 31)});
      return 2 + len;
    case 'P': {
      if (len < kLenP) [[unlikely]]
        break;
      NonCrossTrade t{hdr, be64(m + 11), side_of(m[19]), be32(m + 20), {}, be32(m + 32), be64(m + 36)};
      std::memcpy(t.stock, m + 24, 8);
      h.on_trade(t);
      return 2 + len;
    }
    case 'R': {
      if (len < kLenR) [[unlikely]]
        break;
      StockDirectory r{hdr, {}};
      std::memcpy(r.stock, m + 11, 8);
      h.on_directory(r);
      return 2 + len;
    }
    case 'S':
      if (len < kLenS) [[unlikely]]
        break;
      h.on_system(SystemEvent{hdr, static_cast<char>(m[11])});
      return 2 + len;
    default:
      break;
  }
  h.on_other(type);  // unhandled type, or a known type with a short length
  return 2 + len;
}

// Parses a whole buffer; returns the number of messages decoded.
template <class H>
inline std::size_t parse_all(const std::uint8_t* p, std::size_t n, H& h) {
  std::size_t off = 0, count = 0;
  while (std::size_t used = parse_one(p + off, n - off, h)) {
    off += used;
    ++count;
  }
  return count;
}

}  // namespace lob::itch
