// lob_replay: rebuild every stock's book from an ITCH 5.0 file.
//
//   lob_replay FILE [--naive] [--latency] [--snapshot-every N] [--golden-out PATH] [--top K]

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "lob/fast_book.hpp"
#include "lob/latency.hpp"
#include "lob/mapped_file.hpp"
#include "lob/naive_book.hpp"
#include "lob/replay.hpp"

namespace {

struct Options {
  std::string file;
  bool naive = false;
  bool latency = false;
  std::uint64_t snapshot_every = 0;
  std::string golden_out;
  std::size_t top = 10;
};

template <class Book>
int run(const Options& opt, const lob::MappedFile& f) {
  auto rp = std::make_unique<lob::Replayer<Book>>();
  lob::Histogram hist;
  std::ofstream golden;
  if (!opt.golden_out.empty()) golden.open(opt.golden_out);
  const std::uint64_t snap_every = opt.snapshot_every ? opt.snapshot_every : (golden.is_open() ? 500 : 0);

  const std::uint8_t* p = f.data();
  const std::size_t n = f.size();
  std::size_t off = 0;
  std::uint64_t msgs = 0;

  const auto t0 = std::chrono::steady_clock::now();
  if (opt.latency || snap_every) {
    for (;;) {
      const std::uint64_t c0 = opt.latency ? lob::ticks() : 0;
      const std::size_t used = lob::itch::parse_one(p + off, n - off, *rp);
      if (!used) break;
      if (opt.latency) hist.record(lob::ticks() - c0);
      off += used;
      ++msgs;
      if (snap_every && msgs % snap_every == 0) {
        if (golden.is_open())
          rp->snapshot(golden, msgs);
        else
          rp->snapshot(std::cout, msgs);
      }
    }
  } else {
    while (std::size_t used = lob::itch::parse_one(p + off, n - off, *rp)) {
      off += used;
      ++msgs;
    }
  }
  const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  if (golden.is_open()) rp->snapshot(golden, msgs);

  std::printf("book:            %s\n", opt.naive ? "naive (std::map + std::list)" : "fast (pool + intrusive FIFO)");
  std::printf("messages:        %llu (%zu bytes, %zu trailing)\n", (unsigned long long)msgs, n, n - off);
  std::printf("time:            %.3f s\n", secs);
  std::printf("throughput:      %.2f M msgs/s\n", static_cast<double>(msgs) / secs / 1e6);
  std::printf("resting orders:  %zu\n", rp->resting_orders());
  std::printf("rejected ops:    %llu (unknown order refs; should be 0 on a full day)\n",
              (unsigned long long)rp->rejected());
  std::printf("executed shares: %llu   non-displayed (P) shares: %llu\n",
              (unsigned long long)rp->executed_volume(), (unsigned long long)rp->hidden_volume());
  if (opt.latency) {
    std::printf("per-message latency (parse+apply, rdtsc; includes timer overhead):\n");
    std::printf("  p50 %.0f ns   p99 %.0f ns   p99.9 %.0f ns   max %.0f ns\n", hist.percentile_ns(50),
                hist.percentile_ns(99), hist.percentile_ns(99.9), hist.max_ns());
  }
  std::printf("message counts:\n");
  for (int t = 0; t < 256; ++t)
    if (rp->counts()[t]) std::printf("  %c %12llu\n", t, (unsigned long long)rp->counts()[t]);

  // Top-of-book for the K stocks with the most resting orders.
  std::vector<std::pair<std::size_t, std::uint16_t>> active;
  for (std::size_t loc = 0; loc < lob::Replayer<Book>::kMaxLocate; ++loc)
    if (const Book* b = rp->book_if(static_cast<std::uint16_t>(loc)); b && b->order_count())
      active.push_back({b->order_count(), static_cast<std::uint16_t>(loc)});
  std::sort(active.rbegin(), active.rend());
  if (active.size() > opt.top) active.resize(opt.top);
  std::printf("final top of book (%zu most active):\n  %-8s %12s %10s %12s %10s %8s\n", active.size(),
              "symbol", "bid", "bid_qty", "ask", "ask_qty", "orders");
  for (auto [cnt, loc] : active) {
    const Book& b = *rp->book_if(loc);
    auto px = [](std::optional<lob::Price> p) { return p ? static_cast<double>(*p) / 1e4 : 0.0; };
    std::printf("  %-8s %12.4f %10llu %12.4f %10llu %8zu\n", rp->symbol(loc).c_str(), px(b.best_bid()),
                (unsigned long long)(b.best_bid() ? b.level_qty(lob::Side::Buy, *b.best_bid()) : 0),
                px(b.best_ask()),
                (unsigned long long)(b.best_ask() ? b.level_qty(lob::Side::Sell, *b.best_ask()) : 0),
                cnt);
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  Options opt;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&]() -> std::string {
      if (i + 1 >= argc) {
        std::cerr << "missing value for " << a << '\n';
        std::exit(2);
      }
      return argv[++i];
    };
    if (a == "--naive") opt.naive = true;
    else if (a == "--latency") opt.latency = true;
    else if (a == "--snapshot-every") opt.snapshot_every = std::stoull(next());
    else if (a == "--golden-out") opt.golden_out = next();
    else if (a == "--top") opt.top = std::stoul(next());
    else if (!a.empty() && a[0] != '-') opt.file = a;
    else {
      std::cerr << "unknown option " << a << '\n';
      return 2;
    }
  }
  if (opt.file.empty()) {
    std::cerr << "usage: lob_replay FILE [--naive] [--latency] [--snapshot-every N] "
                 "[--golden-out PATH] [--top K]\n";
    return 2;
  }
  try {
    lob::MappedFile f(opt.file);
    return opt.naive ? run<lob::NaiveBook>(opt, f) : run<lob::FastBook>(opt, f);
  } catch (const std::exception& e) {
    std::cerr << "error: " << e.what() << '\n';
    return 1;
  }
}
