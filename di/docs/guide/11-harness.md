# Run production wiring with fakes

Integration tests want the production wiring with a few parts replaced: a fake
mail sender, a recorded clock, an in-memory store. A *harness* is a module
that includes the production module and overrides what it must; everything
else stays exactly as production builds it.

### Example: A harness module

The production module sends real email:

<!-- example: Harness.h#production -->
```cpp
struct IEmailSender {
  virtual ~IEmailSender() = default;
  virtual void send(const std::string& to, const std::string& body) = 0;
};
// Talks to a real mail server.
struct SmtpSender : IEmailSender {
  void send(const std::string&, const std::string&) override {}
};

struct ITemplates {
  virtual ~ITemplates() = default;
  virtual std::string welcome(const std::string& name) const = 0;
};
struct Templates : ITemplates {
  std::string welcome(const std::string& name) const override {
    return "Welcome, " + name;
  }
};

class Notifier {
 public:
  Notifier(IEmailSender& sender, ITemplates& templates)
      : sender_(sender), templates_(templates) {}
  void welcome(const std::string& name) {
    sender_.send(name, templates_.welcome(name));
  }

 private:
  IEmailSender& sender_;
  ITemplates& templates_;
};

struct NotifierModule
    : di::Module<
          di::Bind<IEmailSender, SmtpSender, di::Ctor<>>,
          di::Bind<ITemplates, Templates, di::Ctor<>>,
          di::Bind<Notifier, Notifier, di::Ctor<IEmailSender&, ITemplates&>>> {
};
```

The harness swaps the sender for a fake that records what it would have sent:

<!-- example: Harness.h#harness -->
```cpp
// A fake that records what it would have sent.
struct Outbox {
  std::shared_ptr<std::vector<std::string>> sent =
      std::make_shared<std::vector<std::string>>();
};
class FakeSender : public IEmailSender {
 public:
  explicit FakeSender(const Outbox& outbox) : outbox_(outbox) {}
  void send(const std::string& to, const std::string& body) override {
    outbox_.sent->push_back(to + ": " + body);
  }

 private:
  Outbox outbox_;
};

// The production module with one replacement: everything else stays real.
struct NotifierHarness
    : di::Module<
          NotifierModule,
          di::Instance<Outbox>,
          di::Override<IEmailSender, FakeSender, di::Ctor<const Outbox&>>,
          di::SyncOnly> {};
```

<!-- graph: harness.NotifierHarness -->
```mermaid
graph BT
  n0["harness::IEmailSender<br/>harness::FakeSender"]
  n1["harness::ITemplates<br/>harness::Templates"]
  n2["harness::Notifier<br/>harness::Notifier"]
  n7["harness::Outbox<br/>harness::Outbox"]
  n0 --> n7
  n2 --> n0
  n2 --> n1
```

**What you get:** the notifier's welcome lands in the outbox, rendered by the
real templates (`Harness.FakeSenderCapturesTheWelcome`). An override must
replace something: overriding a key no module binds is a compile error.

### Example: Replace one key in one test

A test over a test base overrides a key with an object it holds:

<!-- example: Harness.h#test_base -->
```cpp
struct NotifierTestBase : di::testing::TestBase<NotifierModule> {};
```

<!-- example: HarnessTest.cpp#override_in_test -->
```cpp
di::testing::TestContainer<harness::NotifierTestBase> c;
auto sender = std::make_shared<RecordingSender>();
c.override<harness::IEmailSender>(sender);
c.get<harness::Notifier>().welcome("bo");
```

```mermaid
flowchart BT
  Notifier["Notifier (real)"] --> Sender["IEmailSender: the test's RecordingSender"]
  Notifier --> Templates["ITemplates: Templates (real)"]
```

**What you get:** the real notifier sends through the test's sender
(`Harness.OverrideInOneTest`). `overrideType<I, Fake, Recipe>()` does the same
with a type the container builds; a fake whose recipe closes a cycle throws
`di::CycleError` naming the path (`Harness.OverrideClosingACycleThrows`).

### Example: Override one key of a shared object

When one object serves two keys, overriding one key would silently give the
other key a different object. The override has to say that is intended:

<!-- example: Harness.h#per_key -->
```cpp
// One object behind two keys: the cache serves reads and writes.
struct IReader {
  virtual ~IReader() = default;
  virtual std::string read() const = 0;
};
struct IWriter {
  virtual ~IWriter() = default;
  virtual void write(std::string value) = 0;
};
class Cache : public IReader, public IWriter {
 public:
  std::string read() const override {
    return value_;
  }
  void write(std::string value) override {
    value_ = std::move(value);
  }

 private:
  std::string value_ = "cached";
};
struct CacheModule : di::Module<
                         di::Bind<IReader, Cache, di::Ctor<>>,
                         di::Bind<IWriter, Cache, di::Ctor<>>> {};

struct FrozenReader : IReader {
  std::string read() const override {
    return "frozen";
  }
};
// Replacing only reads splits the cache in two, so the override says so.
struct FrozenReads
    : di::Module<
          CacheModule,
          di::Override<IReader, FrozenReader, di::Ctor<>, di::PerKey>,
          di::SyncOnly> {};
```

```mermaid
flowchart LR
  subgraph Production
    R1["IReader"] --> C["one Cache"]
    W1["IWriter"] --> C
  end
  subgraph FrozenReads["FrozenReads (di::PerKey)"]
    R2["IReader"] --> F["FrozenReader"]
    W2["IWriter"] --> C2["Cache"]
  end
```

<!-- graph: harness.FrozenReads -->
```mermaid
graph BT
  n0["harness::IReader<br/>harness::FrozenReader"]
  n1["harness::IWriter<br/>harness::Cache"]
```

**What you get:** writes go to the cache, reads come from the frozen reader
(`Harness.PerKeyOverrideSplitsTheObject`). Without `di::PerKey` it does not
compile:

<!-- golden: test_override_splits_group -->
```text
di: overriding `di_diag_test::IA` alone splits `di_diag_test::Both`, which also serves `di_diag_test::IB`
  fix:  override those keys too, or add `di::PerKey` to the override to split the object deliberately
```

## Next

- [Swap a static policy such as a clock](12-static-policies.md)
- [Back to the overview](../README.md)
