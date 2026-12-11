/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

// Its own binary, linked with the system allocator: it replaces the global
// allocation functions to count them.

#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <new>

#include <di/Bind.h>
#include <di/Container.h>
#include <di/ContainerImpl.h>
#include <di/Module.h>
#include <di/Scope.h>
#include <folly/Portability.h>
#include <folly/portability/GTest.h>

// TSAN's runtime defines the global allocation functions itself, so they
// cannot be replaced to count allocations; ASAN builds still run these tests.
#if !FOLLY_SANITIZE_THREAD

namespace {

std::atomic<bool> counting{false};
std::atomic<long> allocations{0};

void* allocate(std::size_t size) {
  if (counting.load(std::memory_order_relaxed)) {
    allocations.fetch_add(1, std::memory_order_relaxed);
  }
  if (void* p = std::malloc(size == 0 ? 1 : size)) {
    return p;
  }
  throw std::bad_alloc();
}

long countAllocations(auto&& f) {
  allocations = 0;
  counting = true;
  f();
  counting = false;
  return allocations.load();
}

} // namespace

void* allocateAligned(std::size_t size, std::align_val_t align) {
  if (counting.load(std::memory_order_relaxed)) {
    allocations.fetch_add(1, std::memory_order_relaxed);
  }
  const auto alignment = static_cast<std::size_t>(align);
  if (void* p = std::aligned_alloc(
          alignment, (size + alignment - 1) / alignment * alignment)) {
    return p;
  }
  throw std::bad_alloc();
}

void* operator new(std::size_t size) {
  return allocate(size);
}
void* operator new(std::size_t size, std::align_val_t align) {
  return allocateAligned(size, align);
}
void* operator new[](std::size_t size, std::align_val_t align) {
  return allocateAligned(size, align);
}
void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
  try {
    return allocate(size);
  } catch (...) {
    return nullptr;
  }
}
void* operator new(
    std::size_t size,
    std::align_val_t align,
    const std::nothrow_t&) noexcept {
  try {
    return allocateAligned(size, align);
  } catch (...) {
    return nullptr;
  }
}
void operator delete(void* p, std::align_val_t) noexcept {
  std::free(p);
}
void operator delete[](void* p, std::align_val_t) noexcept {
  std::free(p);
}
void operator delete(void* p, std::size_t, std::align_val_t) noexcept {
  std::free(p);
}
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept {
  std::free(p);
}
void* operator new[](std::size_t size) {
  return allocate(size);
}
void operator delete(void* p) noexcept {
  std::free(p);
}
void operator delete[](void* p) noexcept {
  std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
  std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
  std::free(p);
}

namespace di_scope_alloc_test {

namespace di = facebook::di;

struct Ticket {
  int id = 0;
};
struct IStore {
  virtual ~IStore() = default;
};
struct Store : IStore {};
struct IHandler {
  virtual ~IHandler() = default;
  virtual int ticket() const = 0;
};
struct Handler : IHandler {
  Handler(IStore&, Ticket& ticket) : ticket_(ticket) {}
  int ticket() const override {
    return ticket_.id;
  }

 private:
  Ticket& ticket_;
};
struct IAudit {
  virtual ~IAudit() = default;
};
struct Audit : IAudit {
  explicit Audit(IHandler&) {}
};

struct InlineScope
    : di::Module<
          di::Bind<IHandler, Handler, di::Ctor<IStore&, Ticket&>, di::Inline>,
          di::Bind<IAudit, Audit, di::Ctor<IHandler&>, di::Inline>,
          di::Instance<Ticket>> {};
struct App : di::Module<
                 di::Bind<IStore, Store, di::Ctor<>>,
                 di::Scope<InlineScope>,
                 di::SyncOnly> {};

} // namespace di_scope_alloc_test

namespace t = di_scope_alloc_test;

template class facebook::di::Container<t::App>;

TEST(ScopeAllocationTest, InlineScopeEntersAllocateNothing) {
  facebook::di::Container<t::App> c;
  c.build();
  auto& factory =
      c.get<facebook::di::ScopeFactory<t::InlineScope(t::Ticket)>>();
  for (int i = 0; i < 10; ++i) {
    auto s = factory.enter(t::Ticket{i});
  }
  // The counter sees this thread's allocations, aligned ones (scope arenas)
  // included.
  ASSERT_GT(countAllocations([] { auto p = std::make_unique<int>(1); }), 0);
  ASSERT_GT(
      countAllocations([] {
        ::operator delete(
            ::operator new(64, std::align_val_t{64}), std::align_val_t{64});
      }),
      0);
  int sum = 0;
  EXPECT_EQ(
      countAllocations([&] {
        for (int i = 0; i < 1000; ++i) {
          auto s = factory.enter(t::Ticket{i});
          sum += s.get<t::IHandler>().ticket();
        }
      }),
      0);
  EXPECT_EQ(sum, 999 * 1000 / 2);
}

#else

TEST(ScopeAllocationTest, NeedsReplaceableAllocationFunctions) {
  GTEST_SKIP() << "TSAN owns operator new; allocation counting runs without it";
}

#endif
