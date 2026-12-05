#pragma once
// Optimized order book. Same public API as NaiveBook.
//
//  * Orders live in a pre-allocated pool (vector + free list) addressed by
//    32-bit handles: no new/delete per order, handles survive reallocation.
//  * Each price level is an intrusive doubly linked FIFO through the pool:
//    O(1) append, O(1) unlink from the middle, O(1) pop front.
//  * Levels per side are a flat sorted vector with the BEST price at the back,
//    so top-of-book changes are push_back/pop_back and lookups scan from the
//    back first (most activity is near the touch), then binary search.
//  * OrderIndex (open addressing) maps order id -> handle for O(1)
//    cancel / execute / delete / replace.

#include <algorithm>
#include <limits>
#include <optional>
#include <vector>

#include "lob/order_index.hpp"
#include "lob/types.hpp"

namespace lob {

class FastBook {
 public:
  using Handle = std::uint32_t;
  static constexpr Handle kNil = OrderIndex::kMissing;

  explicit FastBook(std::size_t reserve_orders = 1024) : index_(reserve_orders) {
    pool_.reserve(reserve_orders);
    bids_.reserve(64);
    asks_.reserve(64);
  }

  bool add(const Order& o) {
    if (o.qty == 0 || o.id == kInvalidId) [[unlikely]]
      return false;
    if (index_.find(o.id) != kNil) [[unlikely]]
      return false;
    rest(o);
    return true;
  }
  bool cancel(OrderId id, Qty qty) { return reduce(id, qty); }
  bool execute(OrderId id, Qty qty) { return reduce(id, qty); }
  bool remove(OrderId id) {
    const Handle h = index_.find(id);
    if (h == kNil) [[unlikely]]
      return false;
    unlink(h);
    return true;
  }
  bool replace(OrderId old_id, const Order& o) {
    const Handle h = index_.find(old_id);
    if (h == kNil || o.qty == 0 || o.id == kInvalidId) [[unlikely]]
      return false;
    if (o.id != old_id && index_.find(o.id) != kNil) [[unlikely]]
      return false;
    const Side side = pool_[h].side;
    unlink(h);
    Order n = o;
    n.side = side;
    rest(n);
    return true;
  }

  void submit_limit(const Order& o, std::vector<Trade>& out) {
    if (o.qty == 0 || o.id == kInvalidId || index_.find(o.id) != kNil) [[unlikely]]
      return;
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
    return bids_.back().price;
  }
  std::optional<Price> best_ask() const {
    if (asks_.empty()) return std::nullopt;
    return asks_.back().price;
  }
  std::uint64_t level_qty(Side s, Price p) const {
    const auto& v = levels(s);
    const std::size_t i = lower(v, s, p);
    return (i < v.size() && v[i].price == p) ? v[i].total : 0;
  }
  std::vector<LevelView> depth(Side s, std::size_t n) const {
    std::vector<LevelView> out;
    const auto& v = levels(s);
    for (std::size_t i = v.size(); i > 0 && out.size() < n; --i)
      out.push_back({v[i - 1].price, v[i - 1].total, v[i - 1].count});
    return out;
  }
  std::vector<OrderId> orders_at(Side s, Price p) const {
    std::vector<OrderId> ids;
    const auto& v = levels(s);
    const std::size_t i = lower(v, s, p);
    if (i < v.size() && v[i].price == p)
      for (Handle h = v[i].head; h != kNil; h = pool_[h].next) ids.push_back(pool_[h].id);
    return ids;
  }
  std::optional<Order> find(OrderId id) const {
    const Handle h = index_.find(id);
    if (h == kNil) return std::nullopt;
    const Node& n = pool_[h];
    return Order{n.id, n.price, n.qty, n.side, n.ts};
  }
  std::size_t order_count() const { return index_.size(); }
  std::size_t level_count(Side s) const { return levels(s).size(); }
  std::size_t memory_bytes() const {
    return pool_.capacity() * sizeof(Node) + index_.memory_bytes() +
           (bids_.capacity() + asks_.capacity()) * sizeof(Level);
  }

  bool check_invariants() const {
    std::size_t n = 0;
    for (Side s : {Side::Buy, Side::Sell}) {
      const auto& v = levels(s);
      for (std::size_t i = 0; i < v.size(); ++i) {
        const Level& lv = v[i];
        if (i > 0 && rank(s, v[i - 1].price) >= rank(s, lv.price)) return false;
        if (lv.count == 0 || lv.head == kNil || lv.tail == kNil) return false;
        std::uint64_t total = 0;
        std::uint32_t count = 0;
        Handle prev = kNil;
        for (Handle h = lv.head; h != kNil; h = pool_[h].next) {
          const Node& nd = pool_[h];
          if (nd.prev != prev || nd.qty == 0 || nd.price != lv.price || nd.side != s) return false;
          if (index_.find(nd.id) != h) return false;
          total += nd.qty;
          ++count;
          prev = h;
        }
        if (prev != lv.tail || total != lv.total || count != lv.count) return false;
        n += count;
      }
    }
    return n == index_.size();
  }

 private:
  struct Node {
    OrderId id;
    Price price;
    Timestamp ts;
    Qty qty;
    Handle prev;
    Handle next;  // doubles as the free-list link
    Side side;
  };
  struct Level {
    Price price;
    std::uint64_t total;
    Handle head;
    Handle tail;
    std::uint32_t count;
  };
  using Levels = std::vector<Level>;

  // Levels are sorted ascending by rank; best (highest rank) is at the back.
  static Price rank(Side s, Price p) { return s == Side::Buy ? p : -p; }
  Levels& levels(Side s) { return s == Side::Buy ? bids_ : asks_; }
  const Levels& levels(Side s) const { return s == Side::Buy ? bids_ : asks_; }

  // Index of the first level whose rank >= rank(p).
  static std::size_t lower(const Levels& v, Side s, Price p) {
    const Price r = rank(s, p);
    std::size_t i = v.size();
    for (int k = 0; k < 8 && i > 0; ++k, --i)
      if (rank(s, v[i - 1].price) < r) return i;
    auto it = std::lower_bound(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(i), r,
                               [s](const Level& l, Price rr) { return rank(s, l.price) < rr; });
    return static_cast<std::size_t>(it - v.begin());
  }

  Handle alloc() {
    if (free_ != kNil) {
      const Handle h = free_;
      free_ = pool_[h].next;
      return h;
    }
    pool_.emplace_back();
    return static_cast<Handle>(pool_.size() - 1);
  }
  void release(Handle h) {
    pool_[h].next = free_;
    pool_[h].qty = 0;
    free_ = h;
  }

  void rest(const Order& o) {
    const Handle h = alloc();
    auto& v = levels(o.side);
    std::size_t i = lower(v, o.side, o.price);
    if (i == v.size() || v[i].price != o.price)
      v.insert(v.begin() + static_cast<std::ptrdiff_t>(i), Level{o.price, 0, kNil, kNil, 0});
    Level& lv = v[i];
    pool_[h] = Node{o.id, o.price, o.ts, o.qty, lv.tail, kNil, o.side};
    if (lv.tail != kNil)
      pool_[lv.tail].next = h;
    else
      lv.head = h;
    lv.tail = h;
    lv.total += o.qty;
    ++lv.count;
    index_.insert(o.id, h);
  }

  void unlink(Handle h) {
    const Node& n = pool_[h];
    auto& v = levels(n.side);
    const std::size_t i = lower(v, n.side, n.price);
    Level& lv = v[i];
    if (n.prev != kNil)
      pool_[n.prev].next = n.next;
    else
      lv.head = n.next;
    if (n.next != kNil)
      pool_[n.next].prev = n.prev;
    else
      lv.tail = n.prev;
    lv.total -= n.qty;
    if (--lv.count == 0) v.erase(v.begin() + static_cast<std::ptrdiff_t>(i));
    index_.erase(n.id);
    release(h);
  }

  bool reduce(OrderId id, Qty qty) {
    const Handle h = index_.find(id);
    if (h == kNil) [[unlikely]]
      return false;
    Node& n = pool_[h];
    if (qty >= n.qty) {
      unlink(h);
      return true;
    }
    n.qty -= qty;
    auto& v = levels(n.side);
    v[lower(v, n.side, n.price)].total -= qty;
    return true;
  }

  Qty match(OrderId taker, Side side, Qty qty, Price limit, Timestamp ts, std::vector<Trade>& out) {
    auto& opp = side == Side::Buy ? asks_ : bids_;
    while (qty && !opp.empty()) {
      Level& lv = opp.back();
      if (side == Side::Buy ? lv.price > limit : lv.price < limit) break;
      while (qty && lv.head != kNil) {
        const Handle h = lv.head;
        Node& n = pool_[h];
        const Qty f = std::min(qty, n.qty);
        out.push_back(Trade{n.id, taker, lv.price, f, ts});
        n.qty -= f;
        lv.total -= f;
        qty -= f;
        if (n.qty == 0) {
          lv.head = n.next;
          if (lv.head != kNil)
            pool_[lv.head].prev = kNil;
          else
            lv.tail = kNil;
          --lv.count;
          index_.erase(n.id);
          release(h);
        }
      }
      if (lv.count == 0) opp.pop_back();
    }
    return qty;
  }

  std::vector<Node> pool_;
  Handle free_ = kNil;
  Levels bids_, asks_;
  OrderIndex index_;
};

}  // namespace lob
