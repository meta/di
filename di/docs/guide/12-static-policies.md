# Swap a static policy such as a clock

Hot code often takes its policies as template parameters: a clock, an
allocator, a hash. A virtual interface would make them swappable in tests, at
the price of a virtual call. The type adapter keeps them static: a module binds
each policy key to a type, and a test harness binds it to another.

### Example: A rate limiter with a static clock

<!-- example: StaticPolicy.h#template -->
```cpp
// The rate limiter takes its clock as a template parameter: calls to
// Clock::nowMs() are static, inlined, and never virtual.
struct IRateLimiter {
  virtual ~IRateLimiter() = default;
  virtual bool allow() = 0;
};

template <class Clock>
class TokenBucket : public IRateLimiter {
 public:
  bool allow() override {
    const std::int64_t now = Clock::nowMs();
    const bool allowed = now - last_ >= 1000;
    if (allowed) {
      last_ = now;
    }
    return allowed;
  }

 private:
  std::int64_t last_ = -1000;
};

struct SystemClock {
  static std::int64_t nowMs() {
    return 1700000000000;
  }
};

// A policy key: a name, never an object.
struct ClockPolicy;

struct LimiterModule : di::Module<
                           di::BindType<ClockPolicy, SystemClock>,
                           di::Bind<
                               IRateLimiter,
                               di::Template<TokenBucket, ClockPolicy>,
                               di::Ctor<>>,
                           di::SyncOnly> {};
```

`di::Template<TokenBucket, ClockPolicy>` instantiates `TokenBucket` with the type
bound to `ClockPolicy`:

<!-- graph: policy.LimiterModule -->
```mermaid
graph BT
  n1["policy::IRateLimiter<br/>policy::TokenBucket#lt;policy::SystemClock#gt;"]
```

**What you get:** the limiter is a `TokenBucket<SystemClock>`
(`StaticPolicy.ProductionUsesTheSystemClock`).

### Example: Freeze time in a harness

<!-- example: StaticPolicy.h#harness -->
```cpp
// Tests freeze time by swapping the type, not by mocking a virtual clock.
struct FrozenClock {
  static std::int64_t nowMs() {
    return 0;
  }
};

struct FrozenTimeHarness
    : di::Module<LimiterModule, di::Override<ClockPolicy, FrozenClock>> {};
```

<!-- graph: policy.FrozenTimeHarness -->
```mermaid
graph BT
  n1["policy::IRateLimiter<br/>policy::TokenBucket#lt;policy::FrozenClock#gt;"]
```

```mermaid
flowchart LR
  P["ClockPolicy"] -- production --> S["SystemClock"]
  P -- FrozenTimeHarness --> F["FrozenClock"]
  S --> T1["TokenBucket#lt;SystemClock#gt;"]
  F --> T2["TokenBucket#lt;FrozenClock#gt;"]
```

**What you get:** the harness builds `TokenBucket<FrozenClock>`; time never
moves, so the bucket never refills (`StaticPolicy.HarnessFreezesTime`). The
override reaches every template that names the policy, scopes included. A
policy nobody binds is a compile error that names where the template is bound:

<!-- golden: policy_unbound -->
```text
di: `di_diag_test::IRateLimiter` (bound in `di_diag_test::Limits`) instantiates `di_diag_test::Bucket` with policy `di_diag_test::ClockPolicy`, which no module binds
  fix:  add `di::BindType<di_diag_test::ClockPolicy, Type>` to a module of `di_diag_test::App`
```

## Next

- [Untangle a dependency cycle](13-cycles.md)
- [Back to the overview](../README.md)
