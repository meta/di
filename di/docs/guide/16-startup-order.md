# Get your startup order and timeline

The build order was fixed when the owner TU compiled; the timeline is measured
on every start. Together they answer "what starts when" and "what made startup
slow".

### Example: The build order

For the six-call server from the [overview](../README.md#async-startup-at-maximum-concurrency):

<!-- example: ObserveTest.cpp#order -->
```cpp
const di::GraphInfo& graph = di::graphInfo<pitch::ServerModule>();
std::vector<std::string> order;
for (std::uint32_t n : graph.order) {
  if (graph.nodes[n].kind != di::NodeKind::Inert) {
    order.emplace_back(graph.nodes[n].key);
  }
}
```

<!-- graph: pitch.Server -->
```mermaid
graph BT
  n0["pitch::Config<br/>pitch::Config"]
  n1["pitch::Discovery<br/>pitch::Discovery"]
  n2["pitch::AuthToken<br/>pitch::AuthToken"]
  n3["pitch::ThriftClients<br/>pitch::ThriftClients"]
  n4["pitch::Database<br/>pitch::Database"]
  n5["pitch::Cache<br/>pitch::Cache"]
  n6["pitch::Server<br/>pitch::Server"]
  n1 --> n0
  n2 --> n1
  n3 --> n1
  n3 --> n2
  n4 --> n0
  n5 --> n4
  n6 --> n3
  n6 --> n5
```

Nodes on the same level have no path between them, so the scheduler starts
them as soon as their own dependencies are ready:

```mermaid
flowchart LR
  subgraph L0["level 0"]
    Config
  end
  subgraph L1["level 1"]
    Discovery
    Database
  end
  subgraph L2["level 2"]
    AuthToken
    Cache
  end
  subgraph L3["level 3"]
    ThriftClients
  end
  subgraph L4["level 4"]
    Server
  end
  L0 --> L1 --> L2 --> L3 --> L4
```

**What you get:** seven keys, `pitch::Config` first and `pitch::Server` last,
the same on every run and every host (`Observe.BuildOrderIsComputedAtCompileTime`).
The order is one valid topological order; independent nodes still start
concurrently.

### Example: The timeline and the critical path

<!-- example: ObserveTest.cpp#timeline -->
```cpp
for (const di::TimelineEntry& step : recorder->timeline()) {
  // step.key, step.phase (build, drain, cleanup, destroy), step.start,
  // step.end: one bar of a startup or shutdown chart.
  EXPECT_LE(step.start, step.end);
}
const di::CriticalPath path = recorder->criticalPath();
// path.keys: the chain that decided when startup finished.
// path.serializedSync: the part of it spent in constructors.
```

```mermaid
gantt
  title Expected startup of the six-call server, from its fake latencies
  dateFormat x
  axisFormat %L ms
  section Critical path
  Config        :c1, 0, 60ms
  Database      :c2, after c1, 80ms
  Cache         :c3, after c2, 70ms
  section Overlapped
  Discovery     :o1, after c1, 40ms
  AuthToken     :o2, after o1, 30ms
  ThriftClients :o3, after o2, 20ms
```

**What you get:** the critical path ends at `pitch::Server`
(`Observe.ObserversComposeAndRecordTheTimeline`), and
`Pitch.StartupTakesTheCriticalPath` pins the whole path, Config → Database →
Cache → Server. To make startup faster, shorten that path:
`serializedSync` tells you how much of it is constructors rather than waiting.

## Next

- [Less boilerplate with di::Probe](17-probe.md)
- [Back to the overview](../README.md)
