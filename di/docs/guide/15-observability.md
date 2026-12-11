# See your graph and your startup

The graph is data the compiler already computed, so printing it needs no
container: the exporters only format it.
Startup and shutdown report every step to an observer you attach per
container; observers watch and never steer.

### Example: Print the dependency graph

`di::graphInfo<M>()` returns the nodes, edges and build order; the exporters
turn it into Mermaid, Graphviz or JSON:

<!-- example: ObserveTest.cpp#print_graph -->
```cpp
const di::GraphInfo& graph = di::graphInfo<first::App>();
std::string mermaid = di::toMermaid(graph);
std::string dot = di::toDot(graph);
std::string json = di::toJson(graph);
```

Every graph in these guides was printed this way, for example:

<!-- graph: first.App -->
```mermaid
graph BT
  n0["first::IClock<br/>first::SystemClock"]
  n1["first::IStore<br/>first::MemoryStore"]
  n2["first::Handler<br/>first::Handler"]
  n2 --> n1
  n2 --> n0
```

**What you get:** a Mermaid graph naming each key and the implementation
serving it, a `digraph` for Graphviz, and JSON with the order and levels
(`Observe.ExportersPrintTheGraph`).

### Example: Attach observers

`di::StartupRecorder` records the timeline; `di::LogObserver` logs each step;
`di::Observers` composes any number of them, since a container takes one:

<!-- example: ObserveTest.cpp#observers -->
```cpp
auto recorder = di::StartupRecorder::make();
auto observers = std::make_shared<di::Observers>(
    std::vector<std::shared_ptr<di::Observer>>{
        recorder, std::make_shared<di::LogObserver>()});
co_await server.co_build({.observer = observers});
```

```mermaid
flowchart LR
  C["Container"] -- "events, in order" --> O["di::Observers"]
  O --> R["StartupRecorder<br/>timeline, critical path"]
  O --> L["LogObserver<br/>one line per step"]
```

**What you get:** a recorded timeline and log lines for every node step
(`Observe.ObserversComposeAndRecordTheTimeline`). With no observer, events
cost the container one branch each.

## Next

- [Get your startup order and timeline](16-startup-order.md)
- [Back to the overview](../README.md)
