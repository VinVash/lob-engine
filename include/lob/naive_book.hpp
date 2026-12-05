#pragma once
// Reference order book: std::map of price levels, std::list FIFO per level,
// unordered_map from order id to list iterator. Slow but obviously correct;
// it is the correctness oracle and the benchmark baseline for FastBook.

#include <algorithm>
#include <iterator>
#include <list>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

#include "lob/types.hpp"

namespace lob {

class NaiveBook {
 public:
  explicit NaiveBook(std::size_t /*reserve_orders*/ = 0) {}

  bool add(const Order& o) {
    if (o.qty == 0 || o.id == kInvalidId || index_.count(o.id)) return false;
    rest(o);
    return true;
  }
  bool cancel(OrderId id, Qty qty) { return reduce(id, qty); }
  bool execute(OrderId id, Qty qty) { return reduce(id, qty); }
  bool remove(OrderId id) {
    auto it = index_.find(id);
    if (it == index_.end()) return false;
    erase(it);
    return true;
  }
  // Cancel-and-add. The new order inherits the old order's side and goes to
  // the back of its level (ITCH semantics: loses queue position).
  bool replace(OrderId old_id, const Order& o) {
    auto it = index_.find(old_id);
    if (it == index_.end() || o.qty == 0 || o.id == kInvalidId) return false;
    if (o.id != old_id && index_.count(o.id)) return false;
    const Side side = it->second->side;
    erase(it);
    Order n = o;
    n.side = side;
    rest(n);
    return true;
  }

  void submit_limit(const Order& o, std::vector<Trade>& out) {
    if (o.qty == 0 || o.id == kInvalidId || index_.count(o.id)) return;
    const Qty rem = match(o.id, o.side, o.qty, o.price, o.ts, out);
    if (rem) {
      Order r = o;
      r.qty = rem;
      rest(r);
    }
  }
  std::vector<Trade> submit_limit(const Order& o) {
    std::vector<Trade> t;
    submit_limit(o, t);
    return t;
  }
  void submit_market(OrderId id, Side side, Qty qty, Timestamp ts, std::vector<Trade>& out) {
    if (qty == 0) return;
    const Price limit = side == Side::Buy ? std::numeric_limits<Price>::max()
                                          : std::numeric_limits<Price>::min();
    match(id, side, qty, limit, ts, out);
  }
  std::vector<Trade> submit_market(OrderId id, Side side, Qty qty, Timestamp ts) {
    std::vector<Trade> t;
    submit_market(id, side, qty, ts, t);
    return t;
  }

  std::optional<Price> best_bid() const {
    if (bids_.empty()) return std::nullopt;
    return bids_.rbegin()->first;
  }
  std::optional<Price> best_ask() const {
    if (asks_.empty()) return std::nullopt;
    return asks_.begin()->first;
  }
  std::uint64_t level_qty(Side s, Price p) const {
    const auto& b = s == Side::Buy ? bids_ : asks_;
    auto it = b.find(p);
    return it == b.end() ? 0 : sum(it->second);
  }
  std::vector<LevelView> depth(Side s, std::size_t n) const {
    std::vector<LevelView> out;
    auto emit = [&](const auto& kv) {
      out.push_back({kv.first, sum(kv.second), static_cast<std::uint32_t>(kv.second.size())});
    };
    if (s == Side::Buy) {
      for (auto it = bids_.rbegin(); it != bids_.rend() && out.size() < n; ++it) emit(*it);
    } else {
      for (auto it = asks_.begin(); it != asks_.end() && out.size() < n; ++it) emit(*it);
    }
    return out;
  }
  std::vector<OrderId> orders_at(Side s, Price p) const {
    std::vector<OrderId> ids;
    const auto& b = s == Side::Buy ? bids_ : asks_;
    if (auto it = b.find(p); it != b.end())
      for (const auto& o : it->second) ids.push_back(o.id);
    return ids;
  }
  std::optional<Order> find(OrderId id) const {
    auto it = index_.find(id);
    if (it == index_.end()) return std::nullopt;
    return *it->second;
  }
  std::size_t order_count() const { return index_.size(); }
  std::size_t level_count(Side s) const { return s == Side::Buy ? bids_.size() : asks_.size(); }

  bool check_invariants() const {
    std::size_t n = 0;
    for (const auto* b : {&bids_, &asks_}) {
      for (const auto& [p, q] : *b) {
        if (q.empty()) return false;
        for (const auto& o : q) {
          if (o.qty == 0 || o.price != p) return false;
          auto it = index_.find(o.id);
          if (it == index_.end() || &*it->second != &o) return false;
          ++n;
        }
      }
    }
    return n == index_.size();
  }

 private:
  using Queue = std::list<Order>;
  using Levels = std::map<Price, Queue>;
  using Index = std::unordered_map<OrderId, Queue::iterator>;

  static std::uint64_t sum(const Queue& q) {
    std::uint64_t s = 0;
    for (const auto& o : q) s += o.qty;
    return s;
  }
  Levels& levels(Side s) { return s == Side::Buy ? bids_ : asks_; }

  void rest(const Order& o) {
    auto& q = levels(o.side)[o.price];
    q.push_back(o);
    index_[o.id] = std::prev(q.end());
  }
  bool reduce(OrderId id, Qty qty) {
    auto it = index_.find(id);
    if (it == index_.end()) return false;
    Order& o = *it->second;
    if (qty >= o.qty)
      erase(it);
    else
      o.qty -= qty;
    return true;
  }
  void erase(Index::iterator it) {
    const Order o = *it->second;
    auto& b = levels(o.side);
    auto lv = b.find(o.price);
    lv->second.erase(it->second);
    if (lv->second.empty()) b.erase(lv);
    index_.erase(it);
  }
  Qty match(OrderId taker, Side side, Qty qty, Price limit, Timestamp ts, std::vector<Trade>& out) {
    auto& opp = side == Side::Buy ? asks_ : bids_;
    while (qty && !opp.empty()) {
      auto lv = side == Side::Buy ? opp.begin() : std::prev(opp.end());
      const Price p = lv->first;
      if (side == Side::Buy ? p > limit : p < limit) break;
      auto& q = lv->second;
      while (qty && !q.empty()) {
        Order& m = q.front();
        const Qty f = std::min(qty, m.qty);
        out.push_back(Trade{m.id, taker, p, f, ts});
        m.qty -= f;
        qty -= f;
        if (m.qty == 0) {
          index_.erase(m.id);
          q.pop_front();
        }
      }
      if (q.empty()) opp.erase(lv);
    }
    return qty;
  }

  Levels bids_, asks_;
  Index index_;
};

}  // namespace lob
