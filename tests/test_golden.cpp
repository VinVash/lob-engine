// Golden-file test: replay the checked-in ITCH slice and compare top-of-book
// snapshots every 500 messages against the stored expected output.
// Regenerate (only after an intentional change) with:
//   ./build/release/lob_replay tests/data/sample.itch --golden-out tests/data/sample.golden
#include <gtest/gtest.h>

#include <fstream>
#include <sstream>

#include "lob/fast_book.hpp"
#include "lob/itch.hpp"
#include "lob/mapped_file.hpp"
#include "lob/naive_book.hpp"
#include "lob/replay.hpp"

using namespace lob;

namespace {

template <class Book>
std::string replay_snapshots(const MappedFile& f) {
  auto rp = std::make_unique<Replayer<Book>>();
  std::ostringstream os;
  std::size_t off = 0;
  std::uint64_t msgs = 0;
  while (std::size_t used = itch::parse_one(f.data() + off, f.size() - off, *rp)) {
    off += used;
    if (++msgs % 500 == 0) rp->snapshot(os, msgs);
  }
  rp->snapshot(os, msgs);
  EXPECT_EQ(rp->rejected(), 0u);
  return os.str();
}

std::string read_file(const std::string& path) {
  std::ifstream in(path);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

}  // namespace

TEST(Golden, SampleReplayMatchesExpected) {
  const std::string dir = LOB_TEST_DATA_DIR;
  MappedFile f(dir + "/sample.itch");
  const std::string expected = read_file(dir + "/sample.golden");
  ASSERT_FALSE(expected.empty()) << "missing " << dir << "/sample.golden";
  EXPECT_EQ(replay_snapshots<FastBook>(f), expected);
  EXPECT_EQ(replay_snapshots<NaiveBook>(f), expected);
}
