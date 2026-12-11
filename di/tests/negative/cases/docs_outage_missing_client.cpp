/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

// docs/README.md: a binary that links the media provider but never binds the
// client the provider needs.

#include <di/ContainerImpl.h>

namespace di = facebook::di;

namespace di_diag_test {
struct IBlobClient {
  virtual ~IBlobClient() = default;
};
struct MediaUploaderDeps {
  IBlobClient& client;
};
struct MediaUploader {
  using Deps = MediaUploaderDeps;
  explicit MediaUploader(MediaUploaderDeps) {}
};
struct ChatBackup {
  explicit ChatBackup(MediaUploader&) {}
};
struct MediaModule : di::Module<di::Bind<MediaUploader, MediaUploader>> {};
struct MessagingBinary
    : di::Module<
          MediaModule,
          di::Bind<ChatBackup, ChatBackup, di::Ctor<MediaUploader&>>> {};
} // namespace di_diag_test

template class facebook::di::Container<di_diag_test::MessagingBinary>;
