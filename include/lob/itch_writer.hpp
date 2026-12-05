#pragma once
// ITCH 5.0 encoder: used by the synthetic data generator and by tests.
// Unused fields are zero-filled; lengths match the spec exactly.

#include <cstdint>
#include <cstring>
#include <string_view>
#include <vector>

#include "lob/itch.hpp"

namespace lob::itch {

class Writer {
 public:
  std::vector<std::uint8_t> buf;

  void system_event(std::uint16_t loc, std::uint64_t ts, char code) {
    const auto o = begin('S', kLenS, loc, ts);
    buf[o + 11] = static_cast<std::uint8_t>(code);
  }
  void stock_directory(std::uint16_t loc, std::uint64_t ts, std::string_view sym) {
    const auto o = begin('R', kLenR, loc, ts);
    put_sym(o + 11, sym);
    buf[o + 19] = 'Q';                // market category
    buf[o + 20] = 'N';                // financial status
    put(o + 21, 100, 4);              // round lot size
  }
  void add(std::uint16_t loc, std::uint64_t ts, std::uint64_t ref, Side side, std::uint32_t shares,
           std::string_view sym, std::uint32_t price, bool mpid = false) {
    const auto o = begin(mpid ? 'F' : 'A', mpid ? kLenF : kLenA, loc, ts);
    put(o + 11, ref, 8);
    buf[o + 19] = side == Side::Buy ? 'B' : 'S';
    put(o + 20, shares, 4);
    put_sym(o + 24, sym);
    put(o + 32, price, 4);
    if (mpid) std::memcpy(&buf[o + 36], "MPID", 4);  // attribution is 4 bytes
  }
  void executed(std::uint16_t loc, std::uint64_t ts, std::uint64_t ref, std::uint32_t shares,
                std::uint64_t match) {
    const auto o = begin('E', kLenE, loc, ts);
    put(o + 11, ref, 8);
    put(o + 19, shares, 4);
    put(o + 23, match, 8);
  }
  void executed_with_price(std::uint16_t loc, std::uint64_t ts, std::uint64_t ref,
                           std::uint32_t shares, std::uint64_t match, std::uint32_t price,
                           char printable = 'Y') {
    const auto o = begin('C', kLenC, loc, ts);
    put(o + 11, ref, 8);
    put(o + 19, shares, 4);
    put(o + 23, match, 8);
    buf[o + 31] = static_cast<std::uint8_t>(printable);
    put(o + 32, price, 4);
  }
  void cancel(std::uint16_t loc, std::uint64_t ts, std::uint64_t ref, std::uint32_t shares) {
    const auto o = begin('X', kLenX, loc, ts);
    put(o + 11, ref, 8);
    put(o + 19, shares, 4);
  }
  void del(std::uint16_t loc, std::uint64_t ts, std::uint64_t ref) {
    const auto o = begin('D', kLenD, loc, ts);
    put(o + 11, ref, 8);
  }
  void replace(std::uint16_t loc, std::uint64_t ts, std::uint64_t old_ref, std::uint64_t new_ref,
               std::uint32_t shares, std::uint32_t price) {
    const auto o = begin('U', kLenU, loc, ts);
    put(o + 11, old_ref, 8);
    put(o + 19, new_ref, 8);
    put(o + 27, shares, 4);
    put(o + 31, price, 4);
  }
  void trade(std::uint16_t loc, std::uint64_t ts, std::uint64_t ref, Side side,
             std::uint32_t shares, std::string_view sym, std::uint32_t price, std::uint64_t match) {
    const auto o = begin('P', kLenP, loc, ts);
    put(o + 11, ref, 8);
    buf[o + 19] = side == Side::Buy ? 'B' : 'S';
    put(o + 20, shares, 4);
    put_sym(o + 24, sym);
    put(o + 32, price, 4);
    put(o + 36, match, 8);
  }

 private:
  // Appends prefix + zeroed body with header filled; returns offset of body.
  std::size_t begin(char type, std::size_t len, std::uint16_t loc, std::uint64_t ts) {
    const std::size_t pre = buf.size();
    buf.resize(pre + 2 + len, 0);
    put(pre, len, 2);
    const std::size_t o = pre + 2;
    buf[o] = static_cast<std::uint8_t>(type);
    put(o + 1, loc, 2);
    put(o + 5, ts, 6);
    return o;
  }
  void put(std::size_t off, std::uint64_t v, int nbytes) {
    for (int i = nbytes - 1; i >= 0; --i) {
      buf[off + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(v & 0xFF);
      v >>= 8;
    }
  }
  void put_sym(std::size_t off, std::string_view s) {
    for (std::size_t i = 0; i < 8; ++i)
      buf[off + i] = static_cast<std::uint8_t>(i < s.size() ? s[i] : ' ');
  }
};

}  // namespace lob::itch
