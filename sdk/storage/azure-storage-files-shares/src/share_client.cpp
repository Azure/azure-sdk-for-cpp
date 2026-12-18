// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.

#include "azure/storage/files/shares/share_client.hpp"

#include "azure/storage/files/shares/share_constants.hpp"
#include "azure/storage/files/shares/share_directory_client.hpp"
#include "azure/storage/files/shares/share_file_client.hpp"
#include "private/package_version.hpp"
#include "private/share_model_conversions.hpp"

#include <azure/core/credentials/credentials.hpp>
#include <azure/core/http/policies/policy.hpp>
#include <azure/core/internal/strings.hpp>
#include <azure/storage/common/crypt.hpp>
#include <azure/storage/common/internal/constants.hpp>
#include <azure/storage/common/internal/shared_key_policy.hpp>
#include <azure/storage/common/internal/storage_pipeline.hpp>
#include <azure/storage/common/storage_common.hpp>
#include <azure/storage/common/storage_exception.hpp>

namespace Azure { namespace Storage { namespace Files { namespace Shares {

  ShareClient ShareClient::CreateFromConnectionString(
      const std::string& connectionString,
      const std::string& shareName,
      const ShareClientOptions& options)
  {
    auto parsedConnectionString = _internal::ParseConnectionString(connectionString);
    auto shareUrl = std::move(parsedConnectionString.FileServiceUrl);
    shareUrl.AppendPath(_internal::UrlEncodePath(shareName));

    if (parsedConnectionString.KeyCredential)
    {
      return ShareClient(shareUrl.GetAbsoluteUrl(), parsedConnectionString.KeyCredential, options);
    }
    else
    {
      return ShareClient(shareUrl.GetAbsoluteUrl(), options);
    }
  }

  ShareClient::ShareClient(
      const std::string& shareUrl,
      std::shared_ptr<StorageSharedKeyCredential> credential,
      const ShareClientOptions& options)
      : m_shareUrl(shareUrl)
  {
    m_clientConfiguration.AllowTrailingDot = options.AllowTrailingDot;
    m_clientConfiguration.AllowSourceTrailingDot = options.AllowSourceTrailingDot;
    m_clientConfiguration.ShareTokenIntent = options.ShareTokenIntent;
    m_clientConfiguration.UploadValidationOptions = options.UploadValidationOptions;
    m_clientConfiguration.DownloadValidationOptions = options.DownloadValidationOptions;

    _internal::BuildStoragePipelineOptions pipelineOptions;
    pipelineOptions.PackageName = _internal::FileServicePackageName;
    pipelineOptions.PackageVersion = _detail::PackageVersion::ToString();
    pipelineOptions.PrimaryHost = m_shareUrl.GetHost();
    pipelineOptions.ApiVersion = options.ApiVersion;
    pipelineOptions.SharedKeyAuthPolicy = std::make_unique<_internal::SharedKeyPolicy>(credential);

    m_pipeline = std::make_shared<Azure::Core::Http::_internal::HttpPipeline>(
        _internal::BuildHttpPipelinePolicies(options, std::move(pipelineOptions)));
  }

  ShareClient::ShareClient(
      const std::string& shareUrl,
      std::shared_ptr<const Core::Credentials::TokenCredential> credential,
      const ShareClientOptions& options)
      : m_shareUrl(shareUrl)
  {
    m_clientConfiguration.AllowTrailingDot = options.AllowTrailingDot;
    m_clientConfiguration.AllowSourceTrailingDot = options.AllowSourceTrailingDot;
    m_clientConfiguration.ShareTokenIntent = options.ShareTokenIntent;
    m_clientConfiguration.UploadValidationOptions = options.UploadValidationOptions;
    m_clientConfiguration.DownloadValidationOptions = options.DownloadValidationOptions;

    _internal::BuildStoragePipelineOptions pipelineOptions;
    pipelineOptions.PackageName = _internal::FileServicePackageName;
    pipelineOptions.PackageVersion = _detail::PackageVersion::ToString();
    pipelineOptions.PrimaryHost = m_shareUrl.GetHost();
    pipelineOptions.ApiVersion = options.ApiVersion;
    {
      Azure::Core::Credentials::TokenRequestContext tokenContext;
      tokenContext.Scopes.emplace_back(
          options.Audience.HasValue()
              ? _internal::GetDefaultScopeForAudience(options.Audience.Value().ToString())
              : _internal::StorageScope);
      pipelineOptions.TokenAuthPolicy = std::make_unique<
          Azure::Core::Http::Policies::_internal::BearerTokenAuthenticationPolicy>(
          credential, tokenContext);
    }

    m_pipeline = std::make_shared<Azure::Core::Http::_internal::HttpPipeline>(
        _internal::BuildHttpPipelinePolicies(options, std::move(pipelineOptions)));
  }

  ShareClient::ShareClient(const std::string& shareUrl, const ShareClientOptions& options)
      : m_shareUrl(shareUrl)
  {
    m_clientConfiguration.AllowTrailingDot = options.AllowTrailingDot;
    m_clientConfiguration.AllowSourceTrailingDot = options.AllowSourceTrailingDot;
    m_clientConfiguration.ShareTokenIntent = options.ShareTokenIntent;
    m_clientConfiguration.UploadValidationOptions = options.UploadValidationOptions;
    m_clientConfiguration.DownloadValidationOptions = options.DownloadValidationOptions;

    _internal::BuildStoragePipelineOptions pipelineOptions;
    pipelineOptions.PackageName = _internal::FileServicePackageName;
    pipelineOptions.PackageVersion = _detail::PackageVersion::ToString();
    pipelineOptions.PrimaryHost = m_shareUrl.GetHost();
    pipelineOptions.ApiVersion = options.ApiVersion;

    m_pipeline = std::make_shared<Azure::Core::Http::_internal::HttpPipeline>(
        _internal::BuildHttpPipelinePolicies(options, std::move(pipelineOptions)));
  }

  ShareDirectoryClient ShareClient::GetRootDirectoryClient() const
  {
    return ShareDirectoryClient(m_shareUrl, m_pipeline, m_clientConfiguration);
  }

  ShareFileClient ShareClient::GetFileClientByFileId(const std::string& fileId) const
  {
    if (fileId.empty())
    {
      throw std::invalid_argument("File ID cannot be empty.");
    }
    Core::Url fileUrl(m_shareUrl);
    fileUrl.AppendQueryParameter(
        _detail::FileIdQueryParameter, _internal::UrlEncodeQueryParameter(fileId));
    return ShareFileClient(std::move(fileUrl), m_pipeline, m_clientConfiguration);
  }

  ShareDirectoryClient ShareClient::GetDirectoryClientByFileId(const std::string& fileId) const
  {
    if (fileId.empty())
    {
      throw std::invalid_argument("File ID cannot be empty.");
    }
    Core::Url directoryUrl(m_shareUrl);
    directoryUrl.AppendQueryParameter(
        _detail::FileIdQueryParameter, _internal::UrlEncodeQueryParameter(fileId));
    return ShareDirectoryClient(std::move(directoryUrl), m_pipeline, m_clientConfiguration);
  }

  ShareClient ShareClient::WithSnapshot(const std::string& snapshot) const
  {
    ShareClient newClient(*this);
    if (snapshot.empty())
    {
      newClient.m_shareUrl.RemoveQueryParameter(_detail::ShareSnapshotQueryParameter);
    }
    else
    {
      newClient.m_shareUrl.AppendQueryParameter(
          _detail::ShareSnapshotQueryParameter, _internal::UrlEncodeQueryParameter(snapshot));
    }
    return newClient;
  }

  Azure::Response<Models::CreateShareResult> ShareClient::Create(
      const CreateShareOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::FileClientCreateShareOptions protocolLayerOptions;
    protocolLayerOptions.Metadata = _detail::ToGeneratedMetadata(options.Metadata);
    protocolLayerOptions.XMsShareQuota = options.ShareQuotaInGiB;
    protocolLayerOptions.XMsAccessTier
        = _detail::ToNullableEnum<_detail::Models::ShareAccessTier>(options.AccessTier);
    if (options.EnabledProtocols.HasValue())
    {
      protocolLayerOptions.XMsEnabledProtocols = options.EnabledProtocols.Value().ToString();
    }
    protocolLayerOptions.XMsRootSquash
        = _detail::ToNullableEnum<_detail::Models::ShareRootSquash>(options.RootSquash);
    protocolLayerOptions.XMsEnableSnapshotVirtualDirectoryAccess
        = options.EnableSnapshotVirtualDirectoryAccess;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    protocolLayerOptions.XMsSharePaidBurstingEnabled = options.EnablePaidBursting;
    protocolLayerOptions.XMsSharePaidBurstingMaxIops = options.PaidBurstingMaxIops;
    protocolLayerOptions.XMsSharePaidBurstingMaxBandwidthMibps
        = options.PaidBurstingMaxBandwidthMibps;
    protocolLayerOptions.XMsShareProvisionedIops = options.ProvisionedMaxIops;
    protocolLayerOptions.XMsShareProvisionedBandwidthMibps = options.ProvisionedMaxBandwidthMibps;
    protocolLayerOptions.XMsFileEnableChangeFeed = options.EnableChangeFeed;
    protocolLayerOptions.XMsFileChangeFeedRetentionInDays = options.ChangeFeedRetentionInDays;
    auto result = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareUrl, m_pipeline).CreateShare(protocolLayerOptions, context);
    });
    Models::CreateShareResult ret;
    ret.Created = true;
    ret.ETag = result.Value.Etag.ValueOr(Azure::ETag());
    ret.LastModified = result.Value.LastModified.ValueOr(DateTime());
    ret.ShareProvisionedIops = result.Value.ShareProvisionedIops;
    ret.ShareProvisionedBandwidthMibps = result.Value.ShareProvisionedBandwidthMibps;
    ret.ShareIncludedBurstIops = result.Value.ShareIncludedBurstIops;
    ret.MaxBurstCreditsForIops = result.Value.MaxBurstCreditsForIops;
    ret.Quota = result.Value.Quota;
    return Azure::Response<Models::CreateShareResult>(
        std::move(ret), std::move(result.RawResponse));
  }

  Azure::Response<Models::CreateShareResult> ShareClient::CreateIfNotExists(
      const CreateShareOptions& options,
      const Azure::Core::Context& context) const
  {
    try
    {
      return Create(options, context);
    }
    catch (StorageException& e)
    {
      if (e.ErrorCode == _detail::ShareAlreadyExists)
      {
        Models::CreateShareResult ret;
        ret.Created = false;
        return Azure::Response<Models::CreateShareResult>(std::move(ret), std::move(e.RawResponse));
      }
      throw;
    }
  }

  Azure::Response<Models::DeleteShareResult> ShareClient::Delete(
      const DeleteShareOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::FileClientDeleteShareOptions protocolLayerOptions;
    if (options.DeleteSnapshots.HasValue() && options.DeleteSnapshots.Value())
    {
      protocolLayerOptions.XMsDeleteSnapshots = _detail::Models::DeleteSnapshotsOptionType::Include;
    }
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto result = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareUrl, m_pipeline).DeleteShare(protocolLayerOptions, context);
    });
    Models::DeleteShareResult ret;
    ret.Deleted = true;
    ret.ShareUsageBytes = result.Value.ShareUsageBytes;
    ret.ShareSnapshotUsageBytes = result.Value.ShareSnapshotUsageBytes;
    return Azure::Response<Models::DeleteShareResult>(
        std::move(ret), std::move(result.RawResponse));
  }

  Azure::Response<Models::DeleteShareResult> ShareClient::DeleteIfExists(
      const DeleteShareOptions& options,
      const Azure::Core::Context& context) const
  {
    try
    {
      return Delete(options, context);
    }
    catch (StorageException& e)
    {
      if (e.ErrorCode == _detail::ShareNotFound || e.ErrorCode == _detail::ShareSnapshotNotFound)
      {
        Models::DeleteShareResult ret;
        ret.Deleted = false;
        return Azure::Response<Models::DeleteShareResult>(std::move(ret), std::move(e.RawResponse));
      }
      throw;
    }
  }

  Azure::Response<Models::CreateShareSnapshotResult> ShareClient::CreateSnapshot(
      const CreateShareSnapshotOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::FileClientCreateSnapshotShareOptions protocolLayerOptions;
    protocolLayerOptions.Metadata = _detail::ToGeneratedMetadata(options.Metadata);
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareUrl, m_pipeline)
          .CreateSnapshotShare(protocolLayerOptions, context);
    });
    Models::CreateShareSnapshotResult ret;
    ret.Snapshot = std::move(response.Value.Snapshot);
    ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
    ret.LastModified = response.Value.LastModified.ValueOr(DateTime());
    return Azure::Response<Models::CreateShareSnapshotResult>(
        std::move(ret), std::move(response.RawResponse));
  }

  Azure::Response<Models::ShareProperties> ShareClient::GetProperties(
      const GetSharePropertiesOptions& options,
      const Azure::Core::Context& context) const
  {
    (void)options;
    _detail::FileClientGetPropertiesShareOptions protocolLayerOptions;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareUrl, m_pipeline)
          .GetPropertiesShare(protocolLayerOptions, context);
    });
    auto ret = _detail::ToPublic(std::move(response.Value));
    return Azure::Response<Models::ShareProperties>(
        std::move(ret), std::move(response.RawResponse));
  }

  Azure::Response<Models::SetSharePropertiesResult> ShareClient::SetProperties(
      const SetSharePropertiesOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::FileClientSetPropertiesShareOptions protocolLayerOptions;
    protocolLayerOptions.XMsShareQuota = options.ShareQuotaInGiB;
    protocolLayerOptions.XMsAccessTier
        = _detail::ToNullableEnum<_detail::Models::ShareAccessTier>(options.AccessTier);
    protocolLayerOptions.XMsRootSquash
        = _detail::ToNullableEnum<_detail::Models::ShareRootSquash>(options.RootSquash);
    protocolLayerOptions.XMsEnableSnapshotVirtualDirectoryAccess
        = options.EnableSnapshotVirtualDirectoryAccess;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    protocolLayerOptions.XMsSharePaidBurstingEnabled = options.EnablePaidBursting;
    protocolLayerOptions.XMsSharePaidBurstingMaxIops = options.PaidBurstingMaxIops;
    protocolLayerOptions.XMsSharePaidBurstingMaxBandwidthMibps
        = options.PaidBurstingMaxBandwidthMibps;
    protocolLayerOptions.XMsShareProvisionedIops = options.ProvisionedMaxIops;
    protocolLayerOptions.XMsShareProvisionedBandwidthMibps = options.ProvisionedMaxBandwidthMibps;
    protocolLayerOptions.XMsFileEnableChangeFeed = options.EnableChangeFeed;
    protocolLayerOptions.XMsFileChangeFeedRetentionInDays = options.ChangeFeedRetentionInDays;
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareUrl, m_pipeline)
          .SetPropertiesShare(protocolLayerOptions, context);
    });
    Models::SetSharePropertiesResult ret;
    ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
    ret.LastModified = response.Value.LastModified.ValueOr(DateTime());
    ret.Quota = response.Value.Quota;
    ret.ProvisionedIops = response.Value.ProvisionedIops;
    ret.ProvisionedBandwidthMibps = response.Value.ProvisionedBandwidthMibps;
    ret.IncludedBurstIops = response.Value.IncludedBurstIops;
    ret.MaxBurstCreditsForIops = response.Value.MaxBurstCreditsForIops;
    ret.NextAllowedQuotaDowngradeTime = std::move(response.Value.NextAllowedQuotaDowngradeTime);
    ret.NextAllowedProvisionedIopsDowngradeTime
        = std::move(response.Value.NextAllowedProvisionedIopsDowngradeTime);
    ret.NextAllowedProvisionedBandwidthDowngradeTime
        = std::move(response.Value.NextAllowedProvisionedBandwidthDowngradeTime);
    return Azure::Response<Models::SetSharePropertiesResult>(
        std::move(ret), std::move(response.RawResponse));
  }

  Azure::Response<Models::SetShareMetadataResult> ShareClient::SetMetadata(
      Storage::Metadata metadata,
      const SetShareMetadataOptions& options,
      const Azure::Core::Context& context) const
  {
    (void)options;
    _detail::FileClientSetMetadataShareOptions protocolLayerOptions;
    protocolLayerOptions.Metadata = _detail::ToGeneratedMetadata(metadata);
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareUrl, m_pipeline)
          .SetMetadataShare(protocolLayerOptions, context);
    });
    Models::SetShareMetadataResult ret;
    ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
    ret.LastModified = response.Value.LastModified.ValueOr(DateTime());
    return Azure::Response<Models::SetShareMetadataResult>(
        std::move(ret), std::move(response.RawResponse));
  }

  Azure::Response<Models::ShareAccessPolicy> ShareClient::GetAccessPolicy(
      const GetShareAccessPolicyOptions& options,
      const Azure::Core::Context& context) const
  {
    (void)options;
    _detail::FileClientGetAccessPolicyShareOptions protocolLayerOptions;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareUrl, m_pipeline)
          .GetAccessPolicyShare(protocolLayerOptions, context);
    });
    return Azure::Response<Models::ShareAccessPolicy>(
        _detail::ToPublic(std::move(response.Value)), std::move(response.RawResponse));
  }

  Azure::Response<Models::SetShareAccessPolicyResult> ShareClient::SetAccessPolicy(
      const std::vector<Models::SignedIdentifier>& accessPolicy,
      const SetShareAccessPolicyOptions& options,
      const Azure::Core::Context& context) const
  {
    (void)options;
    _detail::FileClientSetAccessPolicyShareOptions protocolLayerOptions;
    _detail::Models::SignedIdentifiers signedIdentifiers;
    signedIdentifiers.Items = _detail::ToGeneratedSignedIdentifiers(accessPolicy);
    protocolLayerOptions.ShareAcl = std::move(signedIdentifiers);
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareUrl, m_pipeline)
          .SetAccessPolicyShare(protocolLayerOptions, context);
    });
    Models::SetShareAccessPolicyResult ret;
    ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
    ret.LastModified = response.Value.LastModified.ValueOr(DateTime());
    return Azure::Response<Models::SetShareAccessPolicyResult>(
        std::move(ret), std::move(response.RawResponse));
  }

  Azure::Response<Models::ShareStatistics> ShareClient::GetStatistics(
      const GetShareStatisticsOptions& options,
      const Azure::Core::Context& context) const
  {
    (void)options;
    _detail::FileClientGetStatisticsShareOptions protocolLayerOptions;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareUrl, m_pipeline)
          .GetStatisticsShare(protocolLayerOptions, context);
    });
    return Azure::Response<Models::ShareStatistics>(
        _detail::ToPublic(std::move(response.Value)), std::move(response.RawResponse));
  }

  Azure::Response<Models::CreateSharePermissionResult> ShareClient::CreatePermission(
      const std::string& permission,
      const CreateSharePermissionOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::FileClientCreatePermissionShareOptions protocolLayerOptions;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    _detail::Models::SharePermission sharePermission;
    sharePermission.Permission = permission;
    sharePermission.Format = _detail::ToNullableEnum<_detail::Models::FilePermissionFormat>(
        options.FilePermissionFormat);
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareUrl, m_pipeline)
          .CreatePermissionShare(sharePermission, protocolLayerOptions, context);
    });
    Models::CreateSharePermissionResult ret;
    ret.FilePermissionKey = std::move(response.Value.FilePermissionKey);
    return Azure::Response<Models::CreateSharePermissionResult>(
        std::move(ret), std::move(response.RawResponse));
  }

  Azure::Response<std::string> ShareClient::GetPermission(
      const std::string& permissionKey,
      const GetSharePermissionOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::FileClientGetPermissionShareOptions protocolLayerOptions;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    protocolLayerOptions.XMsFilePermissionFormat
        = _detail::ToNullableEnum<_detail::Models::FilePermissionFormat>(
            options.FilePermissionFormat);
    auto result = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareUrl, m_pipeline)
          .GetPermissionShare(permissionKey, protocolLayerOptions, context);
    });

    return Azure::Response<std::string>(
        std::move(result.Value.Permission), std::move(result.RawResponse));
  }

}}}} // namespace Azure::Storage::Files::Shares
