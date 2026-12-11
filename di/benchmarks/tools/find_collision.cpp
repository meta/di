/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

// Finds two type names `<prefix><16 hex digits>` with the same FNV-1a-64 hash
// (the hash di keys use), for the hash-collision negative case.
//
// Parallel collision search with distinguished points over
// f(x) = fnv1a(prefix + hex(x)): every thread walks from a random start until
// the hash has its low kDistinguishedBits clear and records the endpoint. Two
// walks ending at one endpoint merged somewhere; re-walking both from their
// starts finds the two different inputs that map to the same hash.
//
// Run it, built optimized, with the namespace to search:
//
//   find_collision di_diag_test::C

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

constexpr int kDistinguishedBits = 22;
constexpr std::uint64_t kDistinguishedMask =
    (std::uint64_t{1} << kDistinguishedBits) - 1;
// A walk this long without a distinguished point is in a short cycle.
constexpr std::uint64_t kMaxWalk = std::uint64_t{40} << kDistinguishedBits;

constexpr std::uint64_t kOffset = 14695981039346656037ULL;
constexpr std::uint64_t kPrime = 1099511628211ULL;

std::uint64_t fnv1a(std::string_view s, std::uint64_t h = kOffset) {
  for (const char c : s) {
    h ^= static_cast<unsigned char>(c);
    h *= kPrime;
  }
  return h;
}

std::string hex(std::uint64_t x) {
  static constexpr char kDigits[] = "0123456789abcdef";
  std::string out(16, '0');
  for (int i = 15; i >= 0; --i) {
    out[i] = kDigits[x & 0xf];
    x >>= 4;
  }
  return out;
}

class Search {
 public:
  explicit Search(std::string prefix)
      : prefix_(std::move(prefix)), prefixHash_(fnv1a(prefix_)) {}

  std::uint64_t step(std::uint64_t x) const {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::uint64_t h = prefixHash_;
    for (int shift = 60; shift >= 0; shift -= 4) {
      h ^= static_cast<unsigned char>(kDigits[(x >> shift) & 0xf]);
      h *= kPrime;
    }
    return h;
  }

  std::optional<std::pair<std::uint64_t, std::uint64_t>> run(int threads) {
    std::vector<std::thread> workers;
    for (int i = 0; i < threads; ++i) {
      workers.emplace_back([this, i] { work(i); });
    }
    for (auto& worker : workers) {
      worker.join();
    }
    return found_;
  }

  const std::string& prefix() const {
    return prefix_;
  }

 private:
  struct Walk {
    std::uint64_t start;
    std::uint64_t length;
  };

  void work(int seed) {
    std::mt19937_64 random(0x9e3779b97f4a7c15ULL * (seed + 1));
    while (!done_.load()) {
      const std::uint64_t start = random();
      std::uint64_t x = start;
      std::uint64_t length = 0;
      while ((x & kDistinguishedMask) != 0 && length < kMaxWalk) {
        x = step(x);
        ++length;
      }
      if (length >= kMaxWalk || length == 0) {
        continue;
      }
      std::optional<Walk> other;
      {
        const std::lock_guard lock(mutex_);
        const auto [it, inserted] = endpoints_.emplace(x, Walk{start, length});
        if (!inserted && it->second.start != start) {
          other = it->second;
        }
      }
      if (other) {
        if (auto pair = locate(*other, Walk{start, length})) {
          const std::lock_guard lock(mutex_);
          found_ = pair;
          done_.store(true);
        }
      }
    }
  }

  // Both walks reach the same endpoint: align them, then step together until
  // they meet; the values just before the meeting are the colliding inputs.
  std::optional<std::pair<std::uint64_t, std::uint64_t>> locate(Walk a, Walk b)
      const {
    std::uint64_t x = a.start;
    std::uint64_t y = b.start;
    for (; a.length > b.length; --a.length) {
      x = step(x);
    }
    for (; b.length > a.length; --b.length) {
      y = step(y);
    }
    if (x == y) {
      return std::nullopt;
    }
    while (true) {
      const std::uint64_t nx = step(x);
      const std::uint64_t ny = step(y);
      if (nx == ny) {
        return std::make_pair(x, y);
      }
      x = nx;
      y = ny;
    }
  }

  const std::string prefix_;
  const std::uint64_t prefixHash_;
  std::mutex mutex_;
  std::unordered_map<std::uint64_t, Walk> endpoints_;
  std::atomic<bool> done_{false};
  std::optional<std::pair<std::uint64_t, std::uint64_t>> found_;
};

} // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: find_collision <prefix>\n");
    return 2;
  }
  Search search(argv[1]);
  const int threads =
      static_cast<int>(std::max(1u, std::thread::hardware_concurrency()));
  const auto pair = search.run(threads);
  if (!pair) {
    std::fprintf(stderr, "no collision found\n");
    return 1;
  }
  const std::string first = search.prefix() + hex(pair->first);
  const std::string second = search.prefix() + hex(pair->second);
  if (fnv1a(first) != fnv1a(second) || first == second) {
    std::fprintf(stderr, "internal error: not a collision\n");
    return 1;
  }
  std::printf(
      "%s\n%s\n%016llx\n",
      first.c_str(),
      second.c_str(),
      static_cast<unsigned long long>(fnv1a(first)));
  return 0;
}
