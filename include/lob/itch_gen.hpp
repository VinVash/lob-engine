#pragma once
// Deterministic synthetic ITCH 5.0 stream generator. Produces a valid feed
// (every E/C/X/D/U references a live order) for tests and benchmarks when the
// real multi-GB Nasdaq sample is not available. Uses its own RNG so output is
// byte-identical across compilers and standard libraries.

#include <cstdint>
#include <vector>

namespace lob {

struct GenConfig {
  std::size_t stocks = 8;
  std::size_t messages = 1'000'000;
  std::uint64_t seed = 42;
};

std::vector<std::uint8_t> generate_itch(const GenConfig& cfg);

// splitmix64: tiny, fast, portable.
struct SplitMix64 {
  std::uint64_t s;
  explicit SplitMix64(std::uint64_t seed) : s(seed) {}
  std::uint64_t next() {
    std::uint64_t z = (s += 0x9e3779b97f4a7c15ULL);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
  }
  std::uint64_t below(std::uint64_t n) { return next() % n; }  // n > 0
};

}  // namespace lob
