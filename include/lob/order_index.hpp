#pragma once
// Open-addressing hash map OrderId -> 32-bit pool handle.
// Linear probing, power-of-two capacity, max load 0.5, backward-shift deletion
// (no tombstones, so probe sequences never degrade over a long day).

#include <cstdint>
#include <utility>
#include <vector>

#include "lob/types.hpp"

namespace lob {

class OrderIndex {
 public:
  static constexpr std::uint64_t kEmpty = kInvalidId;
  static constexpr std::uint32_t kMissing = 0xFFFFFFFFu;

  explicit OrderIndex(std::size_t expected = 64) {
    std::size_t cap = 16;
    while (cap < expected * 2) cap <<= 1;
    slots_.assign(cap, Slot{kEmpty, 0});
    mask_ = cap - 1;
  }

  std::uint32_t find(std::uint64_t key) const {
    for (std::size_t i = home(key);; i = (i + 1) & mask_) {
      const Slot& s = slots_[i];
      if (s.key == key) return s.val;
      if (s.key == kEmpty) return kMissing;
    }
  }

  // Precondition: key is not present and key != kEmpty.
  void insert(std::uint64_t key, std::uint32_t val) {
    if ((size_ + 1) * 2 > slots_.size()) [[unlikely]] grow();
    place(key, val);
    ++size_;
  }

  bool erase(std::uint64_t key) {
    std::size_t i = home(key);
    for (;; i = (i + 1) & mask_) {
      if (slots_[i].key == key) break;
      if (slots_[i].key == kEmpty) return false;
    }
    std::size_t j = i;
    for (;;) {
      j = (j + 1) & mask_;
      if (slots_[j].key == kEmpty) break;
      const std::size_t h = home(slots_[j].key);
      // Entry at j stays put iff its home lies cyclically in (i, j].
      const bool stays = (i <= j) ? (i < h && h <= j) : (i < h || h <= j);
      if (!stays) {
        slots_[i] = slots_[j];
        i = j;
      }
    }
    slots_[i].key = kEmpty;
    --size_;
    return true;
  }

  std::size_t size() const { return size_; }
  std::size_t memory_bytes() const { return slots_.capacity() * sizeof(Slot); }

 private:
  struct Slot {
    std::uint64_t key;
    std::uint32_t val;
  };

  std::size_t home(std::uint64_t k) const {
    k ^= k >> 33;
    k *= 0xff51afd7ed558ccdULL;
    k ^= k >> 33;
    return static_cast<std::size_t>(k) & mask_;
  }
  void place(std::uint64_t key, std::uint32_t val) {
    std::size_t i = home(key);
    while (slots_[i].key != kEmpty) i = (i + 1) & mask_;
    slots_[i] = Slot{key, val};
  }
  void grow() {
    std::vector<Slot> old;
    old.swap(slots_);
    slots_.assign(old.size() * 2, Slot{kEmpty, 0});
    mask_ = slots_.size() - 1;
    for (const Slot& s : old)
      if (s.key != kEmpty) place(s.key, s.val);
  }

  std::vector<Slot> slots_;
  std::size_t mask_ = 0;
  std::size_t size_ = 0;
};

}  // namespace lob
