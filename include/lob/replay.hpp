#pragma once
// Book-reconstruction mode: routes decoded ITCH messages to one book per
// stock (indexed directly by the 16-bit stock locate) and applies them.

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

#include "lob/itch.hpp"

namespace lob {

template <class Book>
class Replayer : public itch::NullHandler {
 public:
  static constexpr std::size_t kMaxLocate = 65536;

  Replayer() : books_(kMaxLocate), symbols_(kMaxLocate) {}

  void on_system(const itch::SystemEvent&) { ++counts_['S']; }
  void on_directory(const itch::StockDirectory& m) {
    ++counts_['R'];
    std::string s(m.stock, 8);
    s.erase(s.find_last_not_of(' ') + 1);
    symbols_[m.h.locate] = std::move(s);
    book(m.h.locate);
  }
  void on_add(const itch::AddOrder& m) {
    ++counts_[m.mpid ? 'F' : 'A'];
    applied(book(m.h.locate).add(Order{m.ref, static_cast<Price>(m.price), m.shares, m.side, m.h.ts}));
  }
  void on_executed(const itch::OrderExecuted& m) {
    ++counts_[m.with_price ? 'C' : 'E'];
    executed_volume_ += m.shares;
    applied(book(m.h.locate).execute(m.ref, m.shares));
  }
  void on_cancel(const itch::OrderCancel& m) {
    ++counts_['X'];
    applied(book(m.h.locate).cancel(m.ref, m.shares));
  }
  void on_delete(const itch::OrderDelete& m) {
    ++counts_['D'];
    applied(book(m.h.locate).remove(m.ref));
  }
  void on_replace(const itch::OrderReplace& m) {
    ++counts_['U'];
    // Side is ignored by replace(): the new order inherits the old one's side.
    applied(book(m.h.locate).replace(
        m.old_ref, Order{m.new_ref, static_cast<Price>(m.price), m.shares, Side::Buy, m.h.ts}));
  }
  void on_trade(const itch::NonCrossTrade& m) {
    ++counts_['P'];
    hidden_volume_ += m.shares;
  }
  void on_other(char t) { ++counts_[static_cast<std::uint8_t>(t)]; }

  Book& book(std::uint16_t loc) {
    auto& b = books_[loc];
    if (!b) [[unlikely]]
      b = std::make_unique<Book>(256);
    return *b;
  }
  const Book* book_if(std::uint16_t loc) const { return books_[loc].get(); }
  const std::string& symbol(std::uint16_t loc) const { return symbols_[loc]; }

  const std::array<std::uint64_t, 256>& counts() const { return counts_; }
  std::uint64_t rejected() const { return rejected_; }  // ops whose order ref was unknown
  std::uint64_t executed_volume() const { return executed_volume_; }
  std::uint64_t hidden_volume() const { return hidden_volume_; }
  std::size_t resting_orders() const {
    std::size_t n = 0;
    for (const auto& b : books_)
      if (b) n += b->order_count();
    return n;
  }

  // One line per stock with resting orders: deterministic, diffable output.
  void snapshot(std::ostream& os, std::uint64_t msg_no) const {
    for (std::size_t loc = 0; loc < kMaxLocate; ++loc) {
      const Book* b = books_[loc].get();
      if (!b || b->order_count() == 0) continue;
      os << msg_no << ' ' << (symbols_[loc].empty() ? std::to_string(loc) : symbols_[loc]);
      auto side = [&](Side s, std::optional<Price> p) {
        if (p)
          os << ' ' << *p << ' ' << b->level_qty(s, *p);
        else
          os << " - 0";
      };
      side(Side::Buy, b->best_bid());
      side(Side::Sell, b->best_ask());
      os << ' ' << b->order_count() << '\n';
    }
  }

 private:
  void applied(bool ok) {
    if (!ok) [[unlikely]]
      ++rejected_;
  }

  std::vector<std::unique_ptr<Book>> books_;
  std::vector<std::string> symbols_;
  std::array<std::uint64_t, 256> counts_{};
  std::uint64_t rejected_ = 0;
  std::uint64_t executed_volume_ = 0;
  std::uint64_t hidden_volume_ = 0;
};

}  // namespace lob
