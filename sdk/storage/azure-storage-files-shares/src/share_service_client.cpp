// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.

#include "azure/storage/files/shares/share_service_client.hpp"

#include "azure/storage/files/shares/share_client.hpp"
#include "private/package_version.hpp"
#include "private/share_model_conversions.hpp"

#include <azure/core/credentials/credentials.hpp>
#include <azure/core/http/policies/policy.hpp>
#include <azure/storage/common/crypt.hpp>
#include <azure/storage/common/internal/constants.hpp>
#include <azure/storage/common/internal/shared_key_policy.hpp>
#include <azure/storage/common/internal/storage_pipeline.hpp>
#include <azure/storage/common/storage_common.hpp>
#include <azure/storage/common/storage_credential.hpp>

namespace Azure { namespace Storage { namespace Files { namespace Shares {
  ShareServiceClient ShareServiceClient::CreateFromConnectionString(
      const std::string& connectionString,
      const ShareClientOptions& options)
  {
    auto parsedConnectionString = _internal::ParseConnectionString(connectionString);
    auto serviceUrl = std::move(parsedConnectionString.FileServiceUrl);

    if (parsedConnectionString.KeyCredential)
    {
      return ShareServiceClient(
          serviceUrl.GetAbsoluteUrl(), parsedConnectionString.KeyCredential, options);
    }
    else
    {
      return ShareServiceClient(serviceUrl.GetAbsoluteUrl(), options);
    }
  }

  ShareServiceClient::ShareServiceClient(
      const std::string& serviceUrl,
      std::shared_ptr<StorageSharedKeyCredential> credential,
      const ShareClientOptions& options)
      : m_serviceUrl(serviceUrl)
  {
    m_clientConfiguration.AllowTrailingDot = options.AllowTrailingDot;
    m_clientConfiguration.AllowSourceTrailingDot = options.AllowSourceTrailingDot;
    m_clientConfiguration.ShareTokenIntent = options.ShareTokenIntent;
    m_clientConfiguration.UploadValidationOptions = options.UploadValidationOptions;
    m_clientConfiguration.DownloadValidationOptions = options.DownloadValidationOptions;

    _internal::BuildStoragePipelineOptions pipelineOptions;
    pipelineOptions.PackageName = _internal::FileServicePackageName;
    pipelineOptions.PackageVersion = _detail::PackageVersion::ToString();
    pipelineOptions.PrimaryHost = m_serviceUrl.GetHost();
    pipelineOptions.ApiVersion = options.ApiVersion;
    pipelineOptions.SharedKeyAuthPolicy = std::make_unique<_internal::SharedKeyPolicy>(credential);

    m_pipeline = std::make_shared<Azure::Core::Http::_internal::HttpPipeline>(
        _internal::BuildHttpPipelinePolicies(options, std::move(pipelineOptions)));
  }

  ShareServiceClient::ShareServiceClient(
      const std::string& serviceUrl,
      std::shared_ptr<const Core::Credentials::TokenCredential> credential,
      const ShareClientOptions& options)
      : m_serviceUrl(serviceUrl)
  {
    m_clientConfiguration.AllowTrailingDot = options.AllowTrailingDot;
    m_clientConfiguration.AllowSourceTrailingDot = options.AllowSourceTrailingDot;
    m_clientConfiguration.ShareTokenIntent = options.ShareTokenIntent;
    m_clientConfiguration.UploadValidationOptions = options.UploadValidationOptions;
    m_clientConfiguration.DownloadValidationOptions = options.DownloadValidationOptions;

    _internal::BuildStoragePipelineOptions pipelineOptions;
    pipelineOptions.PackageName = _internal::FileServicePackageName;
    pipelineOptions.PackageVersion = _detail::PackageVersion::ToString();
    pipelineOptions.PrimaryHost = m_serviceUrl.GetHost();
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

  ShareServiceClient::ShareServiceClient(
      const std::string& serviceUrl,
      const ShareClientOptions& options)
      : m_serviceUrl(serviceUrl)
  {
    m_clientConfiguration.AllowTrailingDot = options.AllowTrailingDot;
    m_clientConfiguration.AllowSourceTrailingDot = options.AllowSourceTrailingDot;
    m_clientConfiguration.ShareTokenIntent = options.ShareTokenIntent;
    m_clientConfiguration.UploadValidationOptions = options.UploadValidationOptions;
    m_clientConfiguration.DownloadValidationOptions = options.DownloadValidationOptions;

    _internal::BuildStoragePipelineOptions pipelineOptions;
    pipelineOptions.PackageName = _internal::FileServicePackageName;
    pipelineOptions.PackageVersion = _detail::PackageVersion::ToString();
    pipelineOptions.PrimaryHost = m_serviceUrl.GetHost();
    pipelineOptions.ApiVersion = options.ApiVersion;

    m_pipeline = std::make_shared<Azure::Core::Http::_internal::HttpPipeline>(
        _internal::BuildHttpPipelinePolicies(options, std::move(pipelineOptions)));
  }

  ShareClient ShareServiceClient::GetShareClient(const std::string& shareName) const
  {
    auto builder = m_serviceUrl;
    builder.AppendPath(_internal::UrlEncodePath(shareName));
    return ShareClient(builder, m_pipeline, m_clientConfiguration);
  }

  ListSharesPagedResponse ShareServiceClient::ListShares(
      const ListSharesOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::FileClientListSharesSegmentServiceOptions protocolLayerOptions;
    protocolLayerOptions.Include
        = _detail::ToGeneratedListSharesInclude(options.ListSharesIncludeFlags);
    protocolLayerOptions.Marker = options.ContinuationToken;
    protocolLayerOptions.Maxresults = options.PageSizeHint;
    protocolLayerOptions.Prefix = options.Prefix;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_serviceUrl, m_pipeline)
          .ListSharesSegmentService(protocolLayerOptions, context);
    });

    ListSharesPagedResponse pagedResponse;
    pagedResponse.ServiceEndpoint = std::move(response.Value.ServiceEndpoint);
    pagedResponse.Prefix = response.Value.Prefix.ValueOr(std::string());
    if (response.Value.ShareItems.HasValue())
    {
      pagedResponse.Shares.reserve(response.Value.ShareItems.Value().size());
      for (auto& share : response.Value.ShareItems.Value())
      {
        pagedResponse.Shares.emplace_back(_detail::ToPublic(std::move(share)));
      }
    }
    pagedResponse.m_shareServiceClient = std::make_shared<ShareServiceClient>(*this);
    pagedResponse.m_operationOptions = options;
    pagedResponse.CurrentPageToken = options.ContinuationToken.ValueOr(std::string());
    if (!response.Value.NextMarker.empty())
    {
      pagedResponse.NextPageToken = std::move(response.Value.NextMarker);
    }
    pagedResponse.RawResponse = std::move(response.RawResponse);

    return pagedResponse;
  }

  Azure::Response<Models::SetServicePropertiesResult> ShareServiceClient::SetProperties(
      Models::ShareServiceProperties properties,
      const SetServicePropertiesOptions& options,
      const Azure::Core::Context& context) const
  {
    (void)options;
    _detail::FileClientSetPropertiesServiceOptions protocolLayerOptions;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto body = _detail::ToGenerated(std::move(properties));
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_serviceUrl, m_pipeline)
          .SetPropertiesService(body, protocolLayerOptions, context);
    });
    return Azure::Response<Models::SetServicePropertiesResult>(
        Models::SetServicePropertiesResult{}, std::move(response.RawResponse));
  }

  Azure::Response<Models::ShareServiceProperties> ShareServiceClient::GetProperties(
      const GetServicePropertiesOptions& options,
      const Azure::Core::Context& context) const
  {
    (void)options;
    _detail::FileClientGetPropertiesServiceOptions protocolLayerOptions;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto result = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_serviceUrl, m_pipeline)
          .GetPropertiesService(protocolLayerOptions, context);
    });
    return Azure::Response<Models::ShareServiceProperties>(
        _detail::ToPublic(std::move(result.Value)), std::move(result.RawResponse));
  }

  Azure::Response<Models::UserDelegationKey> ShareServiceClient::GetUserDelegationKey(
      const Azure::DateTime& expiresOn,
      const GetUserDelegationKeyOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::Models::KeyInfo keyInfo;
    keyInfo.Start = options.StartsOn.ToString(
        Azure::DateTime::DateFormat::Rfc3339, Azure::DateTime::TimeFractionFormat::Truncate);
    keyInfo.Expiry = expiresOn.ToString(
        Azure::DateTime::DateFormat::Rfc3339, Azure::DateTime::TimeFractionFormat::Truncate);
    keyInfo.DelegatedUserTid = options.DelegatedUserTid;
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_serviceUrl, m_pipeline)
          .GetUserDelegationKeyService(keyInfo, {}, context);
    });
    return Azure::Response<Models::UserDelegationKey>(
        _detail::ToPublic(std::move(response.Value)), std::move(response.RawResponse));
  }

}}}} // namespace Azure::Storage::Files::Shares
