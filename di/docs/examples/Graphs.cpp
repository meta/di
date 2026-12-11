/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

// Prints the dependency graph of every example module as Mermaid, keyed by
// the name the docs use in `<!-- graph: NAME -->`.

#include <iostream>
#include <string>
#include <utility>

#include <di/ContainerImpl.h>
#include <di/Export.h>
#include <di/Graph.h>
#include <di/docs/examples/AsyncServer.h>
#include <di/docs/examples/Cycles.h>
#include <di/docs/examples/FirstService.h>
#include <di/docs/examples/Gate.h>
#include <di/docs/examples/Harness.h>
#include <di/docs/examples/Layers.h>
#include <di/docs/examples/Migrating.h>
#include <di/docs/examples/Pitch.h>
#include <di/docs/examples/Placement.h>
#include <di/docs/examples/ProbeGuide.h>
#include <di/docs/examples/Runtime.h>
#include <di/docs/examples/Scopes.h>
#include <di/docs/examples/StartupFailure.h>
#include <di/docs/examples/StaticPolicy.h>
#include <di/docs/examples/Teams.h>
#include <di/docs/examples/UnitTests.h>
#include <di/docs/examples/Units.h>
#include <folly/json/dynamic.h>
#include <folly/json/json.h>

namespace {

namespace di = facebook::di;

using GraphFn = const di::GraphInfo& (*)();

const std::pair<const char*, GraphFn> kGraphs[] = {
    {"cycles.CallbackModule", &di::graphInfo<cycles::CallbackModule>},
    {"cycles.MatchModule", &di::graphInfo<cycles::MatchModule>},
    {"cycles.SplitModule", &di::graphInfo<cycles::SplitModule>},
    {"first.App", &di::graphInfo<first::App>},
    {"harness.FrozenReads", &di::graphInfo<harness::FrozenReads>},
    {"harness.NotifierHarness", &di::graphInfo<harness::NotifierHarness>},
    {"policy.FrozenTimeHarness", &di::graphInfo<policy::FrozenTimeHarness>},
    {"policy.LimiterModule", &di::graphInfo<policy::LimiterModule>},
    {"unit.MessagingModule", &di::graphInfo<unit::MessagingModule>},
    {"units.App", &di::graphInfo<units::App>},
    {"gate.Feed", &di::graphInfo<gate::Feed>},
    {"layers.App", &di::graphInfo<layers::App>},
    {"migrate.AppModule", &di::graphInfo<migrate::AppModule>},
    {"migrate.GatewayModule", &di::graphInfo<migrate::GatewayModule>},
    {"migrate.StorageModule", &di::graphInfo<migrate::StorageModule>},
    {"placement.LegacyModule", &di::graphInfo<placement::LegacyModule>},
    {"placement.NetworkModule", &di::graphInfo<placement::NetworkModule>},
    {"runtime.JobModule", &di::graphInfo<runtime::JobModule>},
    {"runtime.RouterModule", &di::graphInfo<runtime::RouterModule>},
    {"runtime.SchedulerModule", &di::graphInfo<runtime::SchedulerModule>},
    {"pitch.Cli", &di::graphInfo<pitch::Cli>},
    {"probed.App", &di::graphInfo<probed::App>},
    {"pitch.Injected", &di::graphInfo<pitch::Injected>},
    {"pitch.MediaBinary", &di::graphInfo<pitch::MediaBinary>},
    {"pitch.Server", &di::graphInfo<pitch::ServerModule>},
    {"scopes.AccountApp", &di::graphInfo<scopes::AccountApp>},
    {"scopes.App", &di::graphInfo<scopes::App>},
    {"server.ServerModule", &di::graphInfo<server::ServerModule>},
    {"failing.Failing", &di::graphInfo<failing::Failing>},
    {"teams.App", &di::graphInfo<teams::App>},
    {"teams.CacheModule", &di::graphInfo<teams::CacheModule>},
    {"teams.ReplicationModule", &di::graphInfo<teams::ReplicationModule>},
    {"teams.ReportCli", &di::graphInfo<teams::ReportCli>},
    {"teams.UploadModule", &di::graphInfo<teams::UploadModule>},
};

} // namespace

int main() {
  folly::dynamic out = folly::dynamic::object;
  for (const auto& [name, graph] : kGraphs) {
    out[name] = di::toMermaid(graph());
  }
  folly::json::serialization_opts opts;
  opts.pretty_formatting = true;
  opts.sort_keys = true;
  std::cout << folly::json::serialize(out, opts) << "\n";
  return 0;
}
