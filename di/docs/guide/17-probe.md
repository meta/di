# Less boilerplate with di::Probe (experimental)

Classes written before dependency injection usually have one ordinary
constructor and no `Deps` struct. `di::Probe` recovers that constructor's
parameters at compile time, so such a class needs no `di::Ctor<...>` either.
It is experimental: it costs about 21 ms of compile time per probed class, and
it has limits no compiler can detect. A class whose constructor takes one Deps
aggregate needs no probe: its recipe is deduced from that aggregate.

### Example: Probe an ordinary constructor

<!-- example: ProbeGuide.h#probe -->
```cpp
// An ordinary class with one constructor: no Deps struct, no di::Ctor.
class Notifier {
 public:
  Notifier(ISender& sender, std::shared_ptr<IMetrics> metrics)
      : sender_(sender), metrics_(std::move(metrics)) {}
  std::string via() const {
    return sender_.name();
  }
  bool hasMetrics() const {
    return metrics_ != nullptr;
  }

 private:
  ISender& sender_;
  std::shared_ptr<IMetrics> metrics_;
};

// di::Probe recovers (ISender&, std::shared_ptr<IMetrics>) from the
// constructor at compile time.
struct App : di::Module<
                 di::Bind<ISender, Sender, di::Ctor<>>,
                 di::Bind<IMetrics, Metrics, di::Ctor<>>,
                 di::Bind<Notifier, Notifier, di::Probe>,
                 di::SyncOnly> {};
```

<!-- graph: probed.App -->
```mermaid
graph BT
  n0["probed::ISender<br/>probed::Sender"]
  n1["probed::IMetrics<br/>probed::Metrics"]
  n2["probed::Notifier<br/>probed::Notifier"]
  n2 --> n0
  n2 --> n1
```

```mermaid
flowchart LR
  C["Notifier(ISender#amp;, std::shared_ptr#lt;IMetrics#gt;)"] -- "di::Probe, at compile time" --> R["di::Ctor#lt;ISender#amp;, std::shared_ptr#lt;IMetrics#gt;#gt;"]
```

**What you get:** the notifier receives the container's sender and metrics
(`ProbeGuide.ProbedConstructorGetsItsDependencies`).

## Limits

- The class has exactly one public, non-template constructor, taking 0 to 8
  arguments. When `Impl::Deps` exists, the `Deps` recipe wins.
- Two constructors with the same number of arguments usually hide that number;
  when overload resolution prefers one, that one is recovered.
- A parameter of a type that converts from many types (`std::any`,
  `std::variant`, a converting constructor template) is reported as one probing
  cannot recover; `std::optional` hides its constructor's arity instead.
- `T&&` is recovered as `T`, `const folly::not_null_shared_ptr<T>&` as
  `folly::not_null_shared_ptr<T>`, and `folly::not_null<T*>` as `T*`.

When probing cannot see a constructor, it says why:

<!-- golden: probe_same_arity -->
```text
di: `di_diag_test::Foo` has no constructor taking 0 to 8 arguments that `di::Probe` can see: none is public, two take the same number of arguments, or a parameter's type converts from anything
  fix:  name the recipe with `di::Ctor<...>`, or give it one public constructor
```

## Next

- [Migrate from boost.di and from folly::Singleton](18-migrating.md)
- [Back to the overview](../README.md)
