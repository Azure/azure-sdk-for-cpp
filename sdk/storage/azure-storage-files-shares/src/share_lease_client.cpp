// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.

#include "azure/storage/files/shares/share_lease_client.hpp"

#include "private/share_model_conversions.hpp"

#include <azure/core/uuid.hpp>

namespace Azure { namespace Storage { namespace Files { namespace Shares {

  const std::chrono::seconds ShareLeaseClient::InfiniteLeaseDuration{-1};

  std::string ShareLeaseClient::CreateUniqueLeaseId()
  {
    return Azure::Core::Uuid::CreateUuid().ToString();
  }

  Azure::Response<Models::AcquireLeaseResult> ShareLeaseClient::Acquire(
      std::chrono::seconds duration,
      const AcquireLeaseOptions& options,
      const Azure::Core::Context& context)
  {
    (void)options;
    if (m_fileClient.HasValue())
    {
      _detail::AssertPathAddressed(m_fileClient.Value().m_fileId, "AcquireLease");
      _detail::FileClientAcquireLeaseFileOptions protocolLayerOptions;
      protocolLayerOptions.XMsProposedLeaseId = GetLeaseId();
      protocolLayerOptions.XMsLeaseDuration = static_cast<int32_t>(duration.count());
      protocolLayerOptions.XMsAllowTrailingDot
          = m_fileClient.Value().m_clientConfiguration.AllowTrailingDot;
      protocolLayerOptions.XMsFileRequestIntent
          = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
              m_fileClient.Value().m_clientConfiguration.ShareTokenIntent);

      auto response = _internal::InvokeStorageProtocol([&] {
        return _detail::FileClient(
                   m_fileClient.Value().m_shareFileUrl, m_fileClient.Value().m_pipeline)
            .AcquireLeaseFile(protocolLayerOptions, context);
      });

      Models::AcquireLeaseResult ret;
      ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
      ret.LastModified = response.Value.LastModified.ValueOr(DateTime());
      ret.LeaseId = response.Value.LeaseId.ValueOr(std::string());

      return Azure::Response<Models::AcquireLeaseResult>(
          std::move(ret), std::move(response.RawResponse));
    }
    else if (m_shareClient.HasValue())
    {
      _detail::FileClientAcquireLeaseShareOptions protocolLayerOptions;
      protocolLayerOptions.XMsProposedLeaseId = GetLeaseId();
      protocolLayerOptions.XMsLeaseDuration = static_cast<int32_t>(duration.count());
      protocolLayerOptions.XMsFileRequestIntent
          = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
              m_shareClient.Value().m_clientConfiguration.ShareTokenIntent);

      auto response = _internal::InvokeStorageProtocol([&] {
        return _detail::FileClient(
                   m_shareClient.Value().m_shareUrl, m_shareClient.Value().m_pipeline)
            .AcquireLeaseShare(protocolLayerOptions, context);
      });

      Models::AcquireLeaseResult ret;
      ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
      ret.LastModified = response.Value.LastModified.ValueOr(DateTime());
      ret.LeaseId = response.Value.LeaseId.ValueOr(std::string());

      return Azure::Response<Models::AcquireLeaseResult>(
          std::move(ret), std::move(response.RawResponse));
    }
    else
    {
      AZURE_UNREACHABLE_CODE();
    }
  }

  Azure::Response<Models::RenewLeaseResult> ShareLeaseClient::Renew(
      const RenewLeaseOptions& options,
      const Azure::Core::Context& context)
  {
    (void)options;
    if (m_fileClient.HasValue())
    {
      _detail::AssertPathAddressed(m_fileClient.Value().m_fileId, "RenewLease");
      AZURE_ASSERT_MSG(false, "File lease doesn't support renew");
      AZURE_NOT_IMPLEMENTED();
    }
    else if (m_shareClient.HasValue())
    {
      _detail::FileClientRenewLeaseShareOptions protocolLayerOptions;
      protocolLayerOptions.XMsFileRequestIntent
          = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
              m_shareClient.Value().m_clientConfiguration.ShareTokenIntent);

      auto response = _internal::InvokeStorageProtocol([&] {
        return _detail::FileClient(
                   m_shareClient.Value().m_shareUrl, m_shareClient.Value().m_pipeline)
            .RenewLeaseShare(GetLeaseId(), protocolLayerOptions, context);
      });

      Models::RenewLeaseResult ret;
      ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
      ret.LastModified = response.Value.LastModified.ValueOr(DateTime());
      ret.LeaseId = response.Value.LeaseId.ValueOr(std::string());

      return Azure::Response<Models::RenewLeaseResult>(
          std::move(ret), std::move(response.RawResponse));
    }
    else
    {
      AZURE_UNREACHABLE_CODE();
    }
  }

  Azure::Response<Models::ReleaseLeaseResult> ShareLeaseClient::Release(
      const ReleaseLeaseOptions& options,
      const Azure::Core::Context& context)
  {
    (void)options;
    if (m_fileClient.HasValue())
    {
      _detail::AssertPathAddressed(m_fileClient.Value().m_fileId, "ReleaseLease");
      _detail::FileClientReleaseLeaseFileOptions protocolLayerOptions;
      protocolLayerOptions.XMsAllowTrailingDot
          = m_fileClient.Value().m_clientConfiguration.AllowTrailingDot;
      protocolLayerOptions.XMsFileRequestIntent
          = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
              m_fileClient.Value().m_clientConfiguration.ShareTokenIntent);

      auto response = _internal::InvokeStorageProtocol([&] {
        return _detail::FileClient(
                   m_fileClient.Value().m_shareFileUrl, m_fileClient.Value().m_pipeline)
            .ReleaseLeaseFile(GetLeaseId(), protocolLayerOptions, context);
      });

      Models::ReleaseLeaseResult ret;
      ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
      ret.LastModified = response.Value.LastModified.ValueOr(DateTime());

      return Azure::Response<Models::ReleaseLeaseResult>(
          std::move(ret), std::move(response.RawResponse));
    }
    else if (m_shareClient.HasValue())
    {
      _detail::FileClientReleaseLeaseShareOptions protocolLayerOptions;
      protocolLayerOptions.XMsFileRequestIntent
          = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
              m_shareClient.Value().m_clientConfiguration.ShareTokenIntent);

      auto response = _internal::InvokeStorageProtocol([&] {
        return _detail::FileClient(
                   m_shareClient.Value().m_shareUrl, m_shareClient.Value().m_pipeline)
            .ReleaseLeaseShare(GetLeaseId(), protocolLayerOptions, context);
      });

      Models::ReleaseLeaseResult ret;
      ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
      ret.LastModified = response.Value.LastModified.ValueOr(DateTime());

      return Azure::Response<Models::ReleaseLeaseResult>(
          std::move(ret), std::move(response.RawResponse));
    }
    else
    {
      AZURE_UNREACHABLE_CODE();
    }
  }

  Azure::Response<Models::ChangeLeaseResult> ShareLeaseClient::Change(
      const std::string& proposedLeaseId,
      const ChangeLeaseOptions& options,
      const Azure::Core::Context& context)
  {
    (void)options;
    if (m_fileClient.HasValue())
    {
      _detail::AssertPathAddressed(m_fileClient.Value().m_fileId, "ChangeLease");
      _detail::FileClientChangeLeaseFileOptions protocolLayerOptions;
      protocolLayerOptions.XMsProposedLeaseId = proposedLeaseId;
      protocolLayerOptions.XMsAllowTrailingDot
          = m_fileClient.Value().m_clientConfiguration.AllowTrailingDot;
      protocolLayerOptions.XMsFileRequestIntent
          = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
              m_fileClient.Value().m_clientConfiguration.ShareTokenIntent);

      auto response = _internal::InvokeStorageProtocol([&] {
        return _detail::FileClient(
                   m_fileClient.Value().m_shareFileUrl, m_fileClient.Value().m_pipeline)
            .ChangeLeaseFile(GetLeaseId(), protocolLayerOptions, context);
      });

      auto leaseId = response.Value.LeaseId.ValueOr(std::string());
      {
        std::lock_guard<std::mutex> guard(m_mutex);
        m_leaseId = leaseId;
      }

      Models::ChangeLeaseResult ret;
      ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
      ret.LastModified = response.Value.LastModified.ValueOr(DateTime());
      ret.LeaseId = std::move(leaseId);

      return Azure::Response<Models::ChangeLeaseResult>(
          std::move(ret), std::move(response.RawResponse));
    }
    else if (m_shareClient.HasValue())
    {
      _detail::FileClientChangeLeaseShareOptions protocolLayerOptions;
      protocolLayerOptions.XMsProposedLeaseId = proposedLeaseId;
      protocolLayerOptions.XMsFileRequestIntent
          = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
              m_shareClient.Value().m_clientConfiguration.ShareTokenIntent);

      auto response = _internal::InvokeStorageProtocol([&] {
        return _detail::FileClient(
                   m_shareClient.Value().m_shareUrl, m_shareClient.Value().m_pipeline)
            .ChangeLeaseShare(GetLeaseId(), protocolLayerOptions, context);
      });

      auto leaseId = response.Value.LeaseId.ValueOr(std::string());
      {
        std::lock_guard<std::mutex> guard(m_mutex);
        m_leaseId = leaseId;
      }

      Models::ChangeLeaseResult ret;
      ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
      ret.LastModified = response.Value.LastModified.ValueOr(DateTime());
      ret.LeaseId = std::move(leaseId);

      return Azure::Response<Models::ChangeLeaseResult>(
          std::move(ret), std::move(response.RawResponse));
    }
    else
    {
      AZURE_UNREACHABLE_CODE();
    }
  }

  Azure::Response<Models::BreakLeaseResult> ShareLeaseClient::Break(
      const BreakLeaseOptions& options,
      const Azure::Core::Context& context)
  {
    (void)options;
    if (m_fileClient.HasValue())
    {
      _detail::AssertPathAddressed(m_fileClient.Value().m_fileId, "BreakLease");
      _detail::FileClientBreakLeaseFileOptions protocolLayerOptions;
      protocolLayerOptions.XMsAllowTrailingDot
          = m_fileClient.Value().m_clientConfiguration.AllowTrailingDot;
      protocolLayerOptions.XMsFileRequestIntent
          = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
              m_fileClient.Value().m_clientConfiguration.ShareTokenIntent);

      auto response = _internal::InvokeStorageProtocol([&] {
        return _detail::FileClient(
                   m_fileClient.Value().m_shareFileUrl, m_fileClient.Value().m_pipeline)
            .BreakLeaseFile(protocolLayerOptions, context);
      });

      Models::BreakLeaseResult ret;
      ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
      ret.LastModified = response.Value.LastModified.ValueOr(DateTime());

      return Azure::Response<Models::BreakLeaseResult>(
          std::move(ret), std::move(response.RawResponse));
    }
    else if (m_shareClient.HasValue())
    {
      _detail::FileClientBreakLeaseShareOptions protocolLayerOptions;
      protocolLayerOptions.XMsFileRequestIntent
          = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
              m_shareClient.Value().m_clientConfiguration.ShareTokenIntent);

      auto response = _internal::InvokeStorageProtocol([&] {
        return _detail::FileClient(
                   m_shareClient.Value().m_shareUrl, m_shareClient.Value().m_pipeline)
            .BreakLeaseShare(protocolLayerOptions, context);
      });

      Models::BreakLeaseResult ret;
      ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
      ret.LastModified = response.Value.LastModified.ValueOr(DateTime());

      return Azure::Response<Models::BreakLeaseResult>(
          std::move(ret), std::move(response.RawResponse));
    }
    else
    {
      AZURE_UNREACHABLE_CODE();
    }
  }
}}}} // namespace Azure::Storage::Files::Shares
