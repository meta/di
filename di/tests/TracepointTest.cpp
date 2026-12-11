/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <link.h>

#include <cstdint>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include <di/tests/AsyncTestModules.h>
#include <folly/coro/Cleanup.h>
#include <folly/coro/GtestHelpers.h>
#include <folly/debugging/symbolizer/Elf.h>
#include <folly/portability/GTest.h>

namespace {

constexpr std::uint32_t kStapsdtNote = 3;

std::size_t align4(std::size_t n) {
  return (n + 3) & ~std::size_t{3};
}

// The probe names of `provider` in one ELF file's .note.stapsdt section: each
// note's descriptor holds three addresses, then provider, name and arguments
// as NUL-terminated strings.
void collectProbes(
    const char* path,
    const std::string& provider,
    std::set<std::string>& probes) {
  folly::symbolizer::ElfFile elf;
  if (elf.openNoThrow(path) != folly::symbolizer::ElfFile::kSuccess) {
    return;
  }
  const auto* section = elf.getSectionByName(".note.stapsdt");
  if (section == nullptr) {
    return;
  }
  const auto body = elf.getSectionBody(*section);
  std::size_t at = 0;
  while (at + sizeof(ElfW(Nhdr)) <= body.size()) {
    ElfW(Nhdr) header;
    std::memcpy(&header, body.data() + at, sizeof(header));
    const std::size_t desc = at + sizeof(header) + align4(header.n_namesz);
    at = desc + align4(header.n_descsz);
    if (header.n_type != kStapsdtNote || at > body.size()) {
      continue;
    }
    const char* strings = reinterpret_cast<const char*>(
        body.data() + desc + 3 * sizeof(ElfW(Addr)));
    if (strings == provider) {
      probes.insert(strings + provider.size() + 1);
    }
  }
}

// Looks through the executable and every shared object it loaded, so the
// probes are found however the core was linked.
std::set<std::string> loadedProbes(const std::string& provider) {
  std::vector<std::string> paths;
  dl_iterate_phdr(
      [](dl_phdr_info* info, std::size_t, void* out) {
        const char* name = info->dlpi_name;
        static_cast<std::vector<std::string>*>(out)->emplace_back(
            name == nullptr || *name == '\0' ? "/proc/self/exe" : name);
        return 0;
      },
      &paths);
  std::set<std::string> probes;
  for (const std::string& path : paths) {
    collectProbes(path.c_str(), provider, probes);
  }
  return probes;
}

} // namespace

// Any binary that builds a container carries the probes.
CO_TEST(TracepointTest, ProbesAreInTheBinary) {
  di_async_test::Probe probe;
  facebook::di::Container<di_async_test::MixedModule> c{
      facebook::di::provide(probe)};
  co_await c.co_build();
  co_await folly::coro::co_cleanup(std::move(c));
  const std::set<std::string> expected{
      "build_begin",
      "build_end",
      "node_end",
      "node_start",
      "teardown_begin",
      "teardown_end"};
  EXPECT_EQ(loadedProbes("facebook_di"), expected);
}
