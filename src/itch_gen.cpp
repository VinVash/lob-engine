#include "lob/itch_gen.hpp"

#include <string>

#include "lob/itch_writer.hpp"

namespace lob {

namespace {
struct Live {
  std::uint64_t ref;
  std::uint16_t loc;
  Side side;
  std::uint32_t shares;
  std::uint32_t price;
};
}  // namespace

std::vector<std::uint8_t> generate_itch(const GenConfig& cfg) {
  SplitMix64 rng(cfg.seed);
  itch::Writer w;
  w.buf.reserve(cfg.messages * 32);

  constexpr std::uint32_t kTick = 100;  // $0.01 in 1/10000 dollar
  std::uint64_t ts = 34'200'000'000'000ULL;  // 09:30:00
  std::uint64_t next_ref = 1, next_match = 1;

  const std::size_t n = cfg.stocks == 0 ? 1 : cfg.stocks;
  std::vector<std::string> syms;
  std::vector<std::uint32_t> mid;
  w.system_event(0, ts, 'O');
  for (std::size_t i = 0; i < n; ++i) {
    syms.push_back("SYM" + std::to_string(i));
    mid.push_back(static_cast<std::uint32_t>((20 + rng.below(480)) * 10'000));
    w.stock_directory(static_cast<std::uint16_t>(i + 1), ts, syms.back());
  }

  std::vector<Live> live;
  live.reserve(cfg.messages / 2);
  auto pick_price = [&](std::size_t s, Side side) {
    const std::uint32_t off = kTick * static_cast<std::uint32_t>(1 + rng.below(20));
    return side == Side::Buy ? (mid[s] > off + kTick ? mid[s] - off : kTick) : mid[s] + off;
  };
  auto drop = [&](std::size_t i) {
    live[i] = live.back();
    live.pop_back();
  };

  std::size_t emitted = 1 + n;
  while (emitted + 1 < cfg.messages) {  // +1 for the closing S message
    ts += 1 + rng.below(2000);
    const auto r = rng.below(100);
    if (live.size() < 64 || r < 42) {  // add
      const std::size_t s = rng.below(n);
      if (rng.below(20) == 0) {         // drift the mid
        if (rng.below(2) && mid[s] > 10 * kTick) mid[s] -= kTick; else mid[s] += kTick;
      }
      const Side side = rng.below(2) ? Side::Buy : Side::Sell;
      const auto shares = static_cast<std::uint32_t>(100 * (1 + rng.below(10)) + rng.below(3) * 37);
      const auto price = pick_price(s, side);
      const auto loc = static_cast<std::uint16_t>(s + 1);
      w.add(loc, ts, next_ref, side, shares, syms[s], price, rng.below(10) == 0);
      live.push_back({next_ref++, loc, side, shares, price});
    } else if (r < 97) {
      const std::size_t i = rng.below(live.size());
      Live& o = live[i];
      if (r < 52) {  // execute
        const auto q = static_cast<std::uint32_t>(1 + rng.below(o.shares));
        if (rng.below(10) < 7)
          w.executed(o.loc, ts, o.ref, q, next_match++);
        else
          w.executed_with_price(o.loc, ts, o.ref, q, next_match++, o.price);
        if ((o.shares -= q) == 0) drop(i);
      } else if (r < 60) {  // partial (or full) cancel
        const auto q = static_cast<std::uint32_t>(1 + rng.below(o.shares));
        w.cancel(o.loc, ts, o.ref, q);
        if ((o.shares -= q) == 0) drop(i);
      } else if (r < 88) {  // delete
        w.del(o.loc, ts, o.ref);
        drop(i);
      } else {  // replace: new ref, new price/size, same side
        const std::size_t s = o.loc - 1u;
        const auto shares = static_cast<std::uint32_t>(100 * (1 + rng.below(10)));
        const auto price = pick_price(s, o.side);
        w.replace(o.loc, ts, o.ref, next_ref, shares, price);
        o.ref = next_ref++;
        o.shares = shares;
        o.price = price;
      }
    } else {  // non-displayed trade: no book effect
      const std::size_t s = rng.below(n);
      w.trade(static_cast<std::uint16_t>(s + 1), ts, 0, Side::Buy,
              static_cast<std::uint32_t>(1 + rng.below(500)), syms[s], mid[s], next_match++);
    }
    ++emitted;
  }
  w.system_event(0, ts, 'C');
  return std::move(w.buf);
}

}  // namespace lob
