// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.

#include <azure/storage/files/shares/share_options.hpp>
#include <azure/storage/files/shares/share_responses.hpp>

#include <gtest/gtest.h>

namespace Azure { namespace Storage { namespace Test {

  TEST(ShareModels, Defaults)
  {
    namespace Models = Files::Shares::Models;
    Models::RetentionPolicy retention;
    EXPECT_FALSE(retention.Enabled);
    EXPECT_FALSE(retention.Days.HasValue());
    Models::Metrics metrics;
    EXPECT_TRUE(metrics.Version.empty());
    EXPECT_FALSE(metrics.Enabled);
    EXPECT_FALSE(metrics.IncludeApis.HasValue());
    EXPECT_FALSE(metrics.RetentionPolicy.Enabled);
    EXPECT_EQ(Models::CorsRule().MaxAgeInSeconds, 0);
    Models::ShareServiceProperties serviceProperties;
    EXPECT_TRUE(serviceProperties.Cors.empty());
    EXPECT_FALSE(serviceProperties.Protocol.HasValue());
    Models::SignedIdentifier identifier;
    EXPECT_TRUE(identifier.Id.empty());
    EXPECT_FALSE(identifier.Policy.StartsOn.HasValue());
    EXPECT_FALSE(identifier.Policy.ExpiresOn.HasValue());
    EXPECT_TRUE(identifier.Policy.Permission.empty());
    EXPECT_TRUE(Models::ShareAccessPolicy().SignedIdentifiers.empty());
    EXPECT_TRUE(Models::CreateShareResult().Created);
    EXPECT_TRUE(Models::DeleteShareResult().Deleted);
    EXPECT_TRUE(Models::CreateDirectoryResult().Created);
    EXPECT_TRUE(Models::DeleteDirectoryResult().Deleted);
    EXPECT_TRUE(Models::DeleteFileResult().Deleted);
    EXPECT_FALSE(Models::FileSmbProperties().PermissionKey.HasValue());
    EXPECT_FALSE(Models::FilePosixProperties().FileMode.HasValue());
    EXPECT_EQ(Models::DirectoryItem().Name, "");
    EXPECT_EQ(Models::FileItem().Details.FileSize, 0);
    EXPECT_EQ(Models::HandleItem().HandleId, "");
    Files::Shares::ListSharesOptions listShares;
    EXPECT_FALSE(listShares.Prefix.HasValue());
    EXPECT_FALSE(listShares.ContinuationToken.HasValue());
    EXPECT_FALSE(listShares.PageSizeHint.HasValue());
    EXPECT_FALSE(listShares.ListSharesIncludeFlags.HasValue());
    Files::Shares::ListFilesAndDirectoriesOptions listFiles;
    EXPECT_FALSE(listFiles.Prefix.HasValue());
    EXPECT_FALSE(listFiles.ContinuationToken.HasValue());
    EXPECT_FALSE(listFiles.PageSizeHint.HasValue());
    EXPECT_EQ(listFiles.Include, Models::ListFilesIncludeFlags::None);
    EXPECT_FALSE(listFiles.IncludeExtendedInfo.HasValue());
  }

  TEST(ShareModels, MetadataIsCaseInsensitive)
  {
    Files::Shares::Models::ShareProperties shareProperties;
    Files::Shares::Models::DirectoryProperties directoryProperties;
    Files::Shares::Models::FileProperties fileProperties;
    for (auto* metadata :
         {&shareProperties.Metadata, &directoryProperties.Metadata, &fileProperties.Metadata})
    {
      EXPECT_TRUE(metadata->emplace("MixedCase", "original").second);
      auto const found = metadata->find("mixedcase");
      ASSERT_NE(found, metadata->end());
      EXPECT_EQ(found->second, "original");
      EXPECT_FALSE(metadata->emplace("MIXEDCASE", "duplicate").second);
      EXPECT_EQ(metadata->size(), 1U);
      (*metadata)["mIxEdCaSe"] = "updated";
      EXPECT_EQ(metadata->size(), 1U);
      EXPECT_EQ(metadata->at("MIXEDCASE"), "updated");
      EXPECT_EQ(metadata->at("mixedcase"), "updated");
    }
  }

  TEST(ShareModels, EnumerationsAndFlags)
  {
    namespace Models = Files::Shares::Models;
    EXPECT_EQ(Models::AccessTier::TransactionOptimized, Models::AccessTier("TransactionOptimized"));
    EXPECT_EQ(Models::AccessTier::Hot, Models::AccessTier("Hot"));
    EXPECT_EQ(Models::AccessTier::Cool, Models::AccessTier("Cool"));
    EXPECT_EQ(Models::AccessTier::Premium, Models::AccessTier("Premium"));
    EXPECT_EQ(Models::ShareRootSquash::NoRootSquash, Models::ShareRootSquash("NoRootSquash"));
    EXPECT_EQ(Models::ShareRootSquash::RootSquash, Models::ShareRootSquash("RootSquash"));
    EXPECT_EQ(Models::ShareRootSquash::AllSquash, Models::ShareRootSquash("AllSquash"));
    EXPECT_EQ(Models::ShareTokenIntent::Backup, Models::ShareTokenIntent("backup"));
    EXPECT_EQ(Models::CopyStatus::Success, Models::CopyStatus("success"));
    EXPECT_EQ(Models::LeaseStatus::Locked, Models::LeaseStatus("locked"));
    EXPECT_EQ(Models::LeaseState::Available, Models::LeaseState("available"));
    EXPECT_EQ(Models::LeaseDurationType::Infinite, Models::LeaseDurationType("infinite"));
    EXPECT_EQ(Models::FilePermissionFormat::Sddl, Models::FilePermissionFormat("sddl"));
    EXPECT_EQ(Models::FilePermissionFormat::Binary, Models::FilePermissionFormat("binary"));
    EXPECT_EQ(Models::NfsFileType::Regular, Models::NfsFileType("Regular"));

    auto shareFlags = Models::ListSharesIncludeFlags::None;
    shareFlags |= Models::ListSharesIncludeFlags::Snapshots;
    shareFlags |= Models::ListSharesIncludeFlags::Metadata;
    EXPECT_EQ(
        shareFlags & Models::ListSharesIncludeFlags::Snapshots,
        Models::ListSharesIncludeFlags::Snapshots);
    EXPECT_EQ(
        shareFlags & Models::ListSharesIncludeFlags::Metadata,
        Models::ListSharesIncludeFlags::Metadata);
    shareFlags &= Models::ListSharesIncludeFlags::Metadata;
    EXPECT_EQ(shareFlags, Models::ListSharesIncludeFlags::Metadata);

    auto fileFlags = Models::ListFilesIncludeFlags::None;
    fileFlags |= Models::ListFilesIncludeFlags::Timestamps;
    fileFlags |= Models::ListFilesIncludeFlags::ETag;
    EXPECT_EQ(
        fileFlags & Models::ListFilesIncludeFlags::Timestamps,
        Models::ListFilesIncludeFlags::Timestamps);
    EXPECT_EQ(fileFlags & Models::ListFilesIncludeFlags::ETag, Models::ListFilesIncludeFlags::ETag);
    fileFlags &= Models::ListFilesIncludeFlags::ETag;
    EXPECT_EQ(fileFlags, Models::ListFilesIncludeFlags::ETag);
  }

}}} // namespace Azure::Storage::Test
