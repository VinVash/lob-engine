#pragma once
// Read-only mmap of a whole file: the parser reads messages in place,
// with no copies and no per-message syscalls.

#include <cstddef>
#include <cstdint>
#include <string>

namespace lob {

class MappedFile {
 public:
  explicit MappedFile(const std::string& path);  // throws std::runtime_error
  ~MappedFile();
  MappedFile(const MappedFile&) = delete;
  MappedFile& operator=(const MappedFile&) = delete;

  const std::uint8_t* data() const { return data_; }
  std::size_t size() const { return size_; }

 private:
  const std::uint8_t* data_ = nullptr;
  std::size_t size_ = 0;
};

}  // namespace lob
