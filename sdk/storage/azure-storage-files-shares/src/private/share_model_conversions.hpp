// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.

#pragma once

#include "../generated/file_client.hpp"
#include "azure/storage/files/shares/share_responses.hpp"

#include <azure/core/base64.hpp>
#include <azure/storage/common/internal/storage_protocol.hpp>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace Azure { namespace Storage { namespace Files { namespace Shares { namespace _detail {

  namespace PublicModels = Azure::Storage::Files::Shares::Models;

  template <typename TargetEnum, typename SourceEnum>
  inline Nullable<TargetEnum> ToNullableEnum(const Nullable<SourceEnum>& value)
  {
    if (!value.HasValue())
    {
      return {};
    }
    return TargetEnum(value.Value().ToString());
  }

  template <typename TargetEnum>
  inline Nullable<TargetEnum> ToNullableEnumFromString(const Nullable<std::string>& value)
  {
    if (!value.HasValue())
    {
      return {};
    }
    return TargetEnum(value.Value());
  }

  inline Nullable<Core::CaseInsensitiveMap> ToGeneratedMetadata(const Storage::Metadata& metadata)
  {
    if (metadata.empty())
    {
      return {};
    }
    return metadata;
  }

  inline Nullable<std::string> ToNullableFileAttributes(
      const PublicModels::FileAttributes& attributes)
  {
    auto value = attributes.ToString();
    if (value.empty())
    {
      return {};
    }
    return value;
  }

  inline Nullable<std::string> ToNonEmptyNullable(const Nullable<std::string>& value)
  {
    if (!value.HasValue() || value.Value().empty())
    {
      return {};
    }
    return value;
  }

  inline Storage::ContentHash DecodeContentHash(
      const Nullable<std::string>& base64Value,
      HashAlgorithm algorithm)
  {
    Storage::ContentHash hash;
    if (base64Value.HasValue() && !base64Value.Value().empty())
    {
      hash.Value = Core::Convert::Base64Decode(base64Value.Value());
      hash.Algorithm = algorithm;
    }
    return hash;
  }

  inline std::string DecodeStringEncoded(Models::StringEncoded value)
  {
    if (value.Encoded.ValueOr(false))
    {
      return Core::Url::Decode(value.Content.ValueOr(std::string()));
    }
    return value.Content.ValueOr(std::string());
  }

  inline Nullable<std::vector<Models::ListSharesIncludeType>> ToGeneratedListSharesInclude(
      const Nullable<PublicModels::ListSharesIncludeFlags>& flags)
  {
    if (!flags.HasValue() || flags.Value() == PublicModels::ListSharesIncludeFlags::None)
    {
      return {};
    }
    std::vector<Models::ListSharesIncludeType> result;
    const auto val = flags.Value();
    if ((val & PublicModels::ListSharesIncludeFlags::Snapshots)
        == PublicModels::ListSharesIncludeFlags::Snapshots)
    {
      result.emplace_back(Models::ListSharesIncludeType::Snapshots);
    }
    if ((val & PublicModels::ListSharesIncludeFlags::Metadata)
        == PublicModels::ListSharesIncludeFlags::Metadata)
    {
      result.emplace_back(Models::ListSharesIncludeType::Metadata);
    }
    if ((val & PublicModels::ListSharesIncludeFlags::Deleted)
        == PublicModels::ListSharesIncludeFlags::Deleted)
    {
      result.emplace_back(Models::ListSharesIncludeType::Deleted);
    }
    if (result.empty())
    {
      return {};
    }
    return result;
  }

  inline Nullable<std::vector<Models::ListFilesIncludeType>> ToGeneratedListFilesInclude(
      const Nullable<PublicModels::ListFilesIncludeFlags>& flags)
  {
    if (!flags.HasValue() || flags.Value() == PublicModels::ListFilesIncludeFlags::None)
    {
      return {};
    }
    std::vector<Models::ListFilesIncludeType> result;
    const auto val = flags.Value();
    if ((val & PublicModels::ListFilesIncludeFlags::Timestamps)
        == PublicModels::ListFilesIncludeFlags::Timestamps)
    {
      result.emplace_back(Models::ListFilesIncludeType::Timestamps);
    }
    if ((val & PublicModels::ListFilesIncludeFlags::ETag)
        == PublicModels::ListFilesIncludeFlags::ETag)
    {
      result.emplace_back(Models::ListFilesIncludeType::Etag);
    }
    if ((val & PublicModels::ListFilesIncludeFlags::Attributes)
        == PublicModels::ListFilesIncludeFlags::Attributes)
    {
      result.emplace_back(Models::ListFilesIncludeType::Attributes);
    }
    if ((val & PublicModels::ListFilesIncludeFlags::PermissionKey)
        == PublicModels::ListFilesIncludeFlags::PermissionKey)
    {
      result.emplace_back(Models::ListFilesIncludeType::PermissionKey);
    }
    if (result.empty())
    {
      return {};
    }
    return result;
  }

  inline Models::RetentionPolicy ToGenerated(PublicModels::RetentionPolicy value)
  {
    Models::RetentionPolicy result;
    result.Enabled = value.Enabled;
    result.Days = value.Days;
    return result;
  }

  inline PublicModels::RetentionPolicy ToPublic(Models::RetentionPolicy value)
  {
    PublicModels::RetentionPolicy result;
    result.Enabled = value.Enabled;
    result.Days = value.Days;
    return result;
  }

  inline Models::Metrics ToGenerated(PublicModels::Metrics value)
  {
    Models::Metrics result;
    result.Version = std::move(value.Version);
    result.Enabled = value.Enabled;
    result.IncludeApis = value.IncludeApis;
    result.RetentionPolicy = ToGenerated(std::move(value.RetentionPolicy));
    return result;
  }

  inline PublicModels::Metrics ToPublic(Models::Metrics value)
  {
    PublicModels::Metrics result;
    result.Version = std::move(value.Version);
    result.Enabled = value.Enabled;
    result.IncludeApis = value.IncludeApis;
    if (value.RetentionPolicy.HasValue())
    {
      result.RetentionPolicy = ToPublic(std::move(value.RetentionPolicy.Value()));
    }
    return result;
  }

  inline Models::CorsRule ToGenerated(PublicModels::CorsRule value)
  {
    Models::CorsRule result;
    result.AllowedOrigins = std::move(value.AllowedOrigins);
    result.AllowedMethods = std::move(value.AllowedMethods);
    result.AllowedHeaders = std::move(value.AllowedHeaders);
    result.ExposedHeaders = std::move(value.ExposedHeaders);
    result.MaxAgeInSeconds = value.MaxAgeInSeconds;
    return result;
  }

  inline PublicModels::CorsRule ToPublic(Models::CorsRule value)
  {
    PublicModels::CorsRule result;
    result.AllowedOrigins = std::move(value.AllowedOrigins);
    result.AllowedMethods = std::move(value.AllowedMethods);
    result.AllowedHeaders = std::move(value.AllowedHeaders);
    result.ExposedHeaders = std::move(value.ExposedHeaders);
    result.MaxAgeInSeconds = value.MaxAgeInSeconds;
    return result;
  }

  inline Models::ShareProtocolSettings ToGenerated(PublicModels::ProtocolSettings value)
  {
    Models::ShareProtocolSettings result;
    if (value.Settings.HasValue())
    {
      Models::ShareSmbSettings smb;
      if (value.Settings.Value().Multichannel.HasValue())
      {
        Models::SmbMultichannel multichannel;
        multichannel.Enabled = value.Settings.Value().Multichannel.Value().Enabled;
        smb.Multichannel = std::move(multichannel);
      }
      if (value.Settings.Value().EncryptionInTransit.HasValue())
      {
        Models::ShareSmbSettingsEncryptionInTransit encryption;
        encryption.Required = value.Settings.Value().EncryptionInTransit.Value().Required;
        smb.EncryptionInTransit = std::move(encryption);
      }
      result.Smb = std::move(smb);
    }
    if (value.NfsSettings.HasValue())
    {
      Models::ShareNfsSettings nfs;
      if (value.NfsSettings.Value().EncryptionInTransit.HasValue())
      {
        Models::ShareNfsSettingsEncryptionInTransit encryption;
        encryption.Required = value.NfsSettings.Value().EncryptionInTransit.Value().Required;
        nfs.EncryptionInTransit = std::move(encryption);
      }
      result.Nfs = std::move(nfs);
    }
    return result;
  }

  inline PublicModels::ProtocolSettings ToPublic(Models::ShareProtocolSettings value)
  {
    PublicModels::ProtocolSettings result;
    if (value.Smb.HasValue())
    {
      PublicModels::SmbSettings smb;
      if (value.Smb.Value().Multichannel.HasValue())
      {
        PublicModels::SmbMultichannel multichannel;
        multichannel.Enabled = value.Smb.Value().Multichannel.Value().Enabled.ValueOr(false);
        smb.Multichannel = std::move(multichannel);
      }
      if (value.Smb.Value().EncryptionInTransit.HasValue())
      {
        PublicModels::SmbEncryptionInTransit encryption;
        encryption.Required = value.Smb.Value().EncryptionInTransit.Value().Required.ValueOr(false);
        smb.EncryptionInTransit = std::move(encryption);
      }
      result.Settings = std::move(smb);
    }
    if (value.Nfs.HasValue())
    {
      PublicModels::NfsSettings nfs;
      if (value.Nfs.Value().EncryptionInTransit.HasValue())
      {
        PublicModels::NfsEncryptionInTransit encryption;
        encryption.Required = value.Nfs.Value().EncryptionInTransit.Value().Required.ValueOr(false);
        nfs.EncryptionInTransit = std::move(encryption);
      }
      result.NfsSettings = std::move(nfs);
    }
    return result;
  }

  inline Models::StorageServiceProperties ToGenerated(PublicModels::ShareServiceProperties value)
  {
    Models::StorageServiceProperties result;
    result.HourMetrics = ToGenerated(std::move(value.HourMetrics));
    result.MinuteMetrics = ToGenerated(std::move(value.MinuteMetrics));
    std::vector<Models::CorsRule> cors;
    cors.reserve(value.Cors.size());
    for (auto& rule : value.Cors)
    {
      cors.emplace_back(ToGenerated(std::move(rule)));
    }
    result.Cors = std::move(cors);
    if (value.Protocol.HasValue())
    {
      result.Protocol = ToGenerated(std::move(value.Protocol.Value()));
    }
    return result;
  }

  inline PublicModels::ShareServiceProperties ToPublic(Models::GetPropertiesServiceResult value)
  {
    PublicModels::ShareServiceProperties result;
    if (value.HourMetrics.HasValue())
    {
      result.HourMetrics = ToPublic(std::move(value.HourMetrics.Value()));
    }
    if (value.MinuteMetrics.HasValue())
    {
      result.MinuteMetrics = ToPublic(std::move(value.MinuteMetrics.Value()));
    }
    if (value.Cors.HasValue())
    {
      result.Cors.reserve(value.Cors.Value().size());
      for (auto& rule : value.Cors.Value())
      {
        result.Cors.emplace_back(ToPublic(std::move(rule)));
      }
    }
    if (value.Protocol.HasValue())
    {
      result.Protocol = ToPublic(std::move(value.Protocol.Value()));
    }
    return result;
  }

  inline PublicModels::ShareItem ToPublic(Models::ShareItemInternal value)
  {
    PublicModels::ShareItem result;
    result.Name = std::move(value.Name);
    result.Snapshot = value.Snapshot.ValueOr(std::string());
    result.Deleted = value.Deleted.ValueOr(false);
    result.Version = value.Version.ValueOr(std::string());
    if (value.Metadata.HasValue())
    {
      for (auto& kv : value.Metadata.Value())
      {
        result.Metadata.emplace(kv.first, std::move(kv.second));
      }
    }

    auto& src = value.Properties;
    auto& dst = result.Details;
    dst.LastModified = std::move(src.LastModified);
    dst.CreatedOn = std::move(src.CreationTime);
    dst.Etag = std::move(src.ETag);
    dst.Quota = src.Quota;
    dst.ProvisionedIops = src.ProvisionedIops;
    dst.ProvisionedIngressMBps = src.ProvisionedIngressMBps;
    dst.ProvisionedEgressMBps = src.ProvisionedEgressMBps;
    dst.ProvisionedBandwidthMBps = src.ProvisionedBandwidthMiBps;
    dst.NextAllowedQuotaDowngradeTime = std::move(src.NextAllowedQuotaDowngradeTime);
    dst.DeletedOn = std::move(src.DeletedTime);
    dst.RemainingRetentionDays = src.RemainingRetentionDays.ValueOr(0);
    dst.AccessTier = ToNullableEnumFromString<PublicModels::AccessTier>(src.AccessTier);
    dst.AccessTierChangedOn = std::move(src.AccessTierChangeTime);
    dst.AccessTierTransitionState = std::move(src.AccessTierTransitionState);
    if (src.LeaseStatus.HasValue())
    {
      dst.LeaseStatus = PublicModels::LeaseStatus(src.LeaseStatus.Value().ToString());
    }
    if (src.LeaseState.HasValue())
    {
      dst.LeaseState = PublicModels::LeaseState(src.LeaseState.Value().ToString());
    }
    if (src.LeaseDuration.HasValue())
    {
      dst.LeaseDuration = PublicModels::LeaseDurationType(src.LeaseDuration.Value().ToString());
    }
    dst.EnabledProtocols
        = ToNullableEnumFromString<PublicModels::ShareProtocols>(src.EnabledProtocols);
    dst.RootSquash = ToNullableEnum<PublicModels::ShareRootSquash>(src.RootSquash);
    dst.EnableSnapshotVirtualDirectoryAccess = src.EnableSnapshotVirtualDirectoryAccess;
    dst.PaidBurstingEnabled = src.PaidBurstingEnabled;
    dst.PaidBurstingMaxIops = src.PaidBurstingMaxIops;
    dst.PaidBurstingMaxBandwidthMibps = src.PaidBurstingMaxBandwidthMibps;
    dst.IncludedBurstIops = src.IncludedBurstIops;
    dst.MaxBurstCreditsForIops = src.MaxBurstCreditsForIops;
    dst.NextAllowedProvisionedIopsDowngradeTime
        = std::move(src.NextAllowedProvisionedIopsDowngradeTime);
    dst.NextAllowedProvisionedBandwidthDowngradeTime
        = std::move(src.NextAllowedProvisionedBandwidthDowngradeTime);
    return result;
  }

  inline PublicModels::UserDelegationKey ToPublic(Models::GetUserDelegationKeyServiceResult value)
  {
    PublicModels::UserDelegationKey result;
    result.SignedObjectId = std::move(value.SignedOid);
    result.SignedTenantId = std::move(value.SignedTid);
    result.SignedStartsOn = std::move(value.SignedStart);
    result.SignedExpiresOn = std::move(value.SignedExpiry);
    result.SignedService = std::move(value.SignedService);
    result.SignedVersion = std::move(value.SignedVersion);
    result.SignedDelegatedUserTid = std::move(value.SignedDelegatedUserTid);
    result.Value = std::move(value.Value);
    return result;
  }

  inline PublicModels::ShareProperties ToPublic(Models::GetPropertiesShareResult value)
  {
    PublicModels::ShareProperties result;
    result.AccessTier = ToNullableEnumFromString<PublicModels::AccessTier>(value.AccessTier);
    if (value.Metadata.HasValue())
    {
      result.Metadata = std::move(value.Metadata.Value());
    }
    result.ETag = value.Etag.ValueOr(Azure::ETag());
    result.LastModified = value.LastModified.ValueOr(DateTime());
    result.CreatedOn = std::move(value.CreationTime);
    result.Quota = value.Quota.ValueOr(0);
    if (value.ProvisionedIops.HasValue())
    {
      result.ProvisionedIops = static_cast<std::int32_t>(value.ProvisionedIops.Value());
    }
    if (value.ProvisionedIngressMBps.HasValue())
    {
      result.ProvisionedIngressMBps
          = static_cast<std::int32_t>(value.ProvisionedIngressMBps.Value());
    }
    if (value.ProvisionedEgressMBps.HasValue())
    {
      result.ProvisionedEgressMBps = static_cast<std::int32_t>(value.ProvisionedEgressMBps.Value());
    }
    result.NextAllowedQuotaDowngradeTime = std::move(value.NextAllowedQuotaDowngradeTime);
    if (value.ProvisionedBandwidthMibps.HasValue())
    {
      result.ProvisionedBandwidthMBps
          = static_cast<std::int32_t>(value.ProvisionedBandwidthMibps.Value());
    }
    result.LeaseDuration
        = ToNullableEnumFromString<PublicModels::LeaseDurationType>(value.LeaseDuration);
    result.LeaseState = ToNullableEnumFromString<PublicModels::LeaseState>(value.LeaseState);
    result.LeaseStatus = ToNullableEnumFromString<PublicModels::LeaseStatus>(value.LeaseStatus);
    result.AccessTierChangedOn = std::move(value.AccessTierChangeTime);
    result.AccessTierTransitionState = std::move(value.AccessTierTransitionState);
    result.EnabledProtocols
        = ToNullableEnumFromString<PublicModels::ShareProtocols>(value.EnabledProtocols);
    result.RootSquash = ToNullableEnumFromString<PublicModels::ShareRootSquash>(value.RootSquash);
    result.EnableSnapshotVirtualDirectoryAccess = value.EnableSnapshotVirtualDirectoryAccess;
    result.PaidBurstingEnabled = value.PaidBurstingEnabled;
    result.PaidBurstingMaxIops = value.PaidBurstingMaxIops;
    result.PaidBurstingMaxBandwidthMibps = value.PaidBurstingMaxBandwidthMibps;
    result.IncludedBurstIops = value.IncludedBurstIops;
    result.MaxBurstCreditsForIops = value.MaxBurstCreditsForIops;
    result.NextAllowedProvisionedIopsDowngradeTime
        = std::move(value.NextAllowedProvisionedIopsDowngradeTime);
    result.NextAllowedProvisionedBandwidthDowngradeTime
        = std::move(value.NextAllowedProvisionedBandwidthDowngradeTime);
    result.IsChangeFeedEnabled = value.EnableChangeFeed;
    result.ChangeFeedRetentionInDays = value.ChangeFeedRetentionInDays;
    result.ChangeFeedBlobContainerName = std::move(value.ChangeFeedBlobContainerName);
    return result;
  }

  inline std::vector<Models::SignedIdentifier> ToGeneratedSignedIdentifiers(
      const std::vector<PublicModels::SignedIdentifier>& identifiers)
  {
    std::vector<Models::SignedIdentifier> result;
    result.reserve(identifiers.size());
    for (const auto& identifier : identifiers)
    {
      Models::SignedIdentifier item;
      item.Id = identifier.Id;
      Models::AccessPolicy policy;
      policy.Start = identifier.Policy.StartsOn;
      policy.Expiry = identifier.Policy.ExpiresOn;
      if (!identifier.Policy.Permission.empty())
      {
        policy.Permission = identifier.Policy.Permission;
      }
      item.AccessPolicy = std::move(policy);
      result.emplace_back(std::move(item));
    }
    return result;
  }

  inline PublicModels::ShareAccessPolicy ToPublic(Models::GetAccessPolicyShareResult value)
  {
    PublicModels::ShareAccessPolicy result;
    result.SignedIdentifiers.reserve(value.Items.size());
    for (auto& item : value.Items)
    {
      PublicModels::SignedIdentifier identifier;
      identifier.Id = std::move(item.Id);
      if (item.AccessPolicy.HasValue())
      {
        identifier.Policy.StartsOn = std::move(item.AccessPolicy.Value().Start);
        identifier.Policy.ExpiresOn = std::move(item.AccessPolicy.Value().Expiry);
        identifier.Policy.Permission = item.AccessPolicy.Value().Permission.ValueOr(std::string());
      }
      result.SignedIdentifiers.emplace_back(std::move(identifier));
    }
    return result;
  }

  inline PublicModels::ShareStatistics ToPublic(Models::GetStatisticsShareResult value)
  {
    PublicModels::ShareStatistics result;
    result.ShareUsageInBytes = value.ShareUsageBytes;
    result.ETag = value.Etag.ValueOr(Azure::ETag());
    result.LastModified = value.LastModified.ValueOr(DateTime());
    return result;
  }

  inline PublicModels::FileSmbProperties ToPublicSmbProperties(
      Nullable<std::string> permissionKey,
      Nullable<std::string> attributes,
      Nullable<DateTime> createdOn,
      Nullable<DateTime> lastWrittenOn,
      Nullable<DateTime> changedOn,
      Nullable<std::string> fileId,
      Nullable<std::string> parentFileId)
  {
    PublicModels::FileSmbProperties smb;
    smb.PermissionKey = std::move(permissionKey);
    if (attributes.HasValue())
    {
      smb.Attributes = PublicModels::FileAttributes(attributes.Value());
    }
    smb.CreatedOn = std::move(createdOn);
    smb.LastWrittenOn = std::move(lastWrittenOn);
    smb.ChangedOn = std::move(changedOn);
    smb.FileId = fileId.ValueOr(std::string());
    smb.ParentFileId = parentFileId.ValueOr(std::string());
    return smb;
  }

  inline PublicModels::DirectoryItem ToPublicDirectoryItem(Models::DirectoryItem value)
  {
    PublicModels::DirectoryItem result;
    result.Name = DecodeStringEncoded(std::move(value.Name));
    result.Details.SmbProperties.FileId = value.FileId.ValueOr(std::string());
    if (value.Attributes.HasValue())
    {
      result.Details.SmbProperties.Attributes
          = PublicModels::FileAttributes(value.Attributes.Value());
    }
    result.Details.SmbProperties.PermissionKey = std::move(value.PermissionKey);
    if (value.Properties.HasValue())
    {
      auto& props = value.Properties.Value();
      result.Details.LastAccessedOn = std::move(props.LastAccessTime);
      result.Details.LastModified = props.LastModified.ValueOr(DateTime());
      result.Details.Etag = std::move(props.ETag);
      result.Details.SmbProperties.CreatedOn = std::move(props.CreationTime);
      result.Details.SmbProperties.LastWrittenOn = std::move(props.LastWriteTime);
      result.Details.SmbProperties.ChangedOn = std::move(props.ChangeTime);
    }
    return result;
  }

  inline PublicModels::FileItem ToPublicFileItem(Models::FileItem value)
  {
    PublicModels::FileItem result;
    result.Name = DecodeStringEncoded(std::move(value.Name));
    result.Details.SmbProperties.FileId = value.FileId.ValueOr(std::string());
    if (value.Attributes.HasValue())
    {
      result.Details.SmbProperties.Attributes
          = PublicModels::FileAttributes(value.Attributes.Value());
    }
    result.Details.SmbProperties.PermissionKey = std::move(value.PermissionKey);
    result.Details.FileSize = value.Properties.ContentLength;
    result.Details.LastAccessedOn = std::move(value.Properties.LastAccessTime);
    result.Details.LastModified = value.Properties.LastModified.ValueOr(DateTime());
    result.Details.Etag = std::move(value.Properties.ETag);
    result.Details.SmbProperties.CreatedOn = std::move(value.Properties.CreationTime);
    result.Details.SmbProperties.LastWrittenOn = std::move(value.Properties.LastWriteTime);
    result.Details.SmbProperties.ChangedOn = std::move(value.Properties.ChangeTime);
    return result;
  }

  inline PublicModels::HandleItem ToPublicHandleItem(Models::HandleItem value)
  {
    PublicModels::HandleItem result;
    result.Path = DecodeStringEncoded(std::move(value.Path));
    result.ClientIp = std::move(value.ClientIp);
    result.ClientName = std::move(value.ClientName);
    result.FileId = std::move(value.FileId);
    result.HandleId = std::move(value.HandleId);
    result.LastReconnectedOn = value.LastReconnectTime.ValueOr(DateTime());
    result.OpenedOn = std::move(value.OpenTime);
    result.ParentId = value.ParentId.ValueOr(std::string());
    result.SessionId = std::move(value.SessionId);
    if (value.AccessRightList.HasValue() && !value.AccessRightList.Value().empty())
    {
      PublicModels::ShareFileHandleAccessRights accessRights;
      for (const auto& accessRight : value.AccessRightList.Value())
      {
        accessRights |= PublicModels::ShareFileHandleAccessRights(accessRight.ToString());
      }
      result.AccessRights = std::move(accessRights);
    }
    return result;
  }

  template <typename RangeItem>
  inline std::vector<Core::Http::HttpRange> ToPublicHttpRanges(
      const Nullable<std::vector<RangeItem>>& ranges)
  {
    std::vector<Core::Http::HttpRange> result;
    if (!ranges.HasValue())
    {
      return result;
    }
    result.reserve(ranges.Value().size());
    for (const auto& range : ranges.Value())
    {
      result.push_back(Core::Http::HttpRange{range.Start, range.End - range.Start + 1});
    }
    return result;
  }

}}}}} // namespace Azure::Storage::Files::Shares::_detail
