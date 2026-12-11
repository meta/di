/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <di/docs/examples/Teams.h>

#include <string>
#include <vector>

#include <di/ContainerImpl.h>
#include <folly/portability/GTest.h>

template class facebook::di::Container<teams::App>;
template class facebook::di::Container<teams::ReportCli>;
template class facebook::di::Container<teams::ReplicationModule>;
template class facebook::di::Container<teams::CacheModule>;
template class facebook::di::Container<teams::UploadModule>;

namespace {

namespace di = facebook::di;

TEST(Teams, MessengerUsesTheStorageTeamsStore) {
  teams::Built built;
  // [doc:provide]
  di::Container<teams::App> app{
      di::provide(teams::StoreConfig{.prefix = "users/"}), di::provide(built)};
  app.build();
  // [/doc:provide]
  EXPECT_EQ(app.get<teams::IMessenger>().send("ana"), "sent to users/ana");
  EXPECT_EQ(app.get<teams::ReportJob>().run(), "report of users/daily");
}

TEST(Teams, RootsBuildOnlyWhatTheyReach) {
  teams::Built built;
  di::Container<teams::ReportCli> cli{
      di::provide(teams::StoreConfig{.prefix = "users/"}), di::provide(built)};
  cli.build();
  const std::vector<std::string> expected{"SqlStore", "ReportJob"};
  EXPECT_EQ(*built.names, expected);
}

TEST(Teams, NamedKeysAreDistinct) {
  di::Container<teams::ReplicationModule> c{
      di::provide(di::Named<teams::Endpoint, "primary">{{"db1"}}),
      di::provide(di::Named<teams::Endpoint, "replica">{{"db2"}})};
  c.build();
  EXPECT_EQ(c.get<teams::Replicator>().route(), "db1 -> db2");
}

TEST(Teams, AliasSharesOneObject) {
  di::Container<teams::CacheModule> c;
  c.build();
  c.get<teams::IWriter>().put(1);
  EXPECT_EQ(c.get<teams::IReader>().size(), 1);
  EXPECT_EQ(
      dynamic_cast<teams::Cache*>(&c.get<teams::IWriter>()),
      dynamic_cast<const teams::Cache*>(&c.get<teams::IReader>()));
}

TEST(Teams, AbsentKeyIsAnEmptyOptional) {
  di::Container<teams::UploadModule> c;
  c.build();
  EXPECT_FALSE(c.get<teams::Uploader>().hasMetrics());
  EXPECT_TRUE(c.get<teams::Uploader>().upload());
}

} // namespace
