#pragma once
// Cycle-counter timing and a pre-allocated latency histogram.

#include <chrono>
#include <cstdint>
#include <thread>
#include <vector>

#if defined(__x86_64__) || defined(_M_X64)
#include <x86intrin.h>
#endif

namespace lob {

inline std::uint64_t ticks() {
#if defined(__x86_64__) || defined(_M_X64)
  return __rdtsc();
#elif defined(__aarch64__)
  std::uint64_t v;
  asm volatile("mrs %0, cntvct_el0" : "=r"(v));
  return v;
#else
  return static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
#endif
}

// Calibrates ticks() against steady_clock once.
inline double ticks_per_ns() {
  static const double tpn = [] {
    using C = std::chrono::steady_clock;
    const auto t0 = C::now();
    const auto c0 = ticks();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const auto c1 = ticks();
    const auto t1 = C::now();
    const double ns = std::chrono::duration<double, std::nano>(t1 - t0).count();
    return static_cast<double>(c1 - c0) / ns;
  }();
  return tpn;
}

// Fixed-size histogram of tick counts; record() never allocates.
class Histogram {
 public:
  static constexpr std::size_t kBuckets = 1 << 18;  // ~100 us at 2.5 GHz, then overflow

  Histogram() : buckets_(kBuckets + 1, 0) {}

  void record(std::uint64_t t) {
    ++buckets_[t < kBuckets ? t : kBuckets];
    ++n_;
    if (t > max_) max_ = t;
  }
  std::uint64_t count() const { return n_; }

  // Percentile in nanoseconds (p in [0, 100]).
  double percentile_ns(double p) const {
    if (n_ == 0) return 0;
    const auto target = static_cast<std::uint64_t>(p / 100.0 * static_cast<double>(n_ - 1)) + 1;
    std::uint64_t acc = 0;
    for (std::size_t i = 0; i <= kBuckets; ++i) {
      acc += buckets_[i];
      if (acc >= target) return static_cast<double>(i == kBuckets ? max_ : i) / ticks_per_ns();
    }
    return static_cast<double>(max_) / ticks_per_ns();
  }
  double max_ns() const { return static_cast<double>(max_) / ticks_per_ns(); }

 private:
  std::vector<std::uint64_t> buckets_;
  std::uint64_t n_ = 0;
  std::uint64_t max_ = 0;
};

}  // namespace lob
