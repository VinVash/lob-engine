// lob_gen_itch: write a deterministic synthetic ITCH 5.0 file.
//
//   lob_gen_itch OUT [--stocks N] [--messages N] [--seed S]

#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>

#include "lob/itch_gen.hpp"

int main(int argc, char** argv) {
  lob::GenConfig cfg;
  std::string out;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--stocks" && i + 1 < argc) cfg.stocks = std::stoul(argv[++i]);
    else if (a == "--messages" && i + 1 < argc) cfg.messages = std::stoull(argv[++i]);
    else if (a == "--seed" && i + 1 < argc) cfg.seed = std::stoull(argv[++i]);
    else if (!a.empty() && a[0] != '-') out = a;
    else {
      std::cerr << "usage: lob_gen_itch OUT [--stocks N] [--messages N] [--seed S]\n";
      return 2;
    }
  }
  if (out.empty()) {
    std::cerr << "usage: lob_gen_itch OUT [--stocks N] [--messages N] [--seed S]\n";
    return 2;
  }
  const auto buf = lob::generate_itch(cfg);
  std::ofstream f(out, std::ios::binary);
  f.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
  if (!f) {
    std::cerr << "write failed: " << out << '\n';
    return 1;
  }
  std::printf("wrote %zu messages (%zu bytes, %zu stocks, seed %llu) to %s\n", cfg.messages, buf.size(),
              cfg.stocks, (unsigned long long)cfg.seed, out.c_str());
  return 0;
}
