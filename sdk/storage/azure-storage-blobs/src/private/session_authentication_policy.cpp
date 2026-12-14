// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.

#include "session_authentication_policy.hpp"

#include "token_credential_session_cache.hpp"

#include <azure/storage/common/internal/constants.hpp>
#include <azure/storage/common/internal/shared_key_policy.hpp>
#include <azure/storage/common/internal/storage_url.hpp>

#include <stdexcept>

namespace Azure { namespace Storage { namespace Blobs { namespace _detail {

  namespace {
    const Azure::Core::Context::Key SessionContextKey;
  }

  class SessionSigningPolicy final : public Azure::Core::Http::Policies::HttpPolicy {
  public:
    explicit SessionSigningPolicy(std::string accountName) : m_accountName(std::move(accountName))
    {
    }

    std::unique_ptr<HttpPolicy> Clone() const override
    {
      return std::make_unique<SessionSigningPolicy>(*this);
    }

    std::unique_ptr<Azure::Core::Http::RawResponse> Send(
        Azure::Core::Http::Request& request,
        Azure::Core::Http::Policies::NextHttpPolicy nextPolicy,
        Azure::Core::Context const& context) const override
    {
      SessionTokenInfo session;
      if (context.TryGetValue(SessionContextKey, session))
      {
        request.RemoveHeader(Azure::Storage::_internal::HttpHeaderAuthorization);
        request.SetHeader(
            Azure::Storage::_internal::HttpHeaderAuthorization,
            "Session " + session.Token + ":"
                + Azure::Storage::_internal::SharedKeyPolicy::GetSignature(
                    request, m_accountName, session.Key));
      }
      return nextPolicy.Send(request, context);
    }

  private:
    std::string m_accountName;
  };

  class SessionAuthenticationPolicy final
      : public Azure::Storage::_internal::StorageBearerTokenAuthenticationPolicy {
  public:
    SessionAuthenticationPolicy(
        std::shared_ptr<const Azure::Core::Credentials::TokenCredential> credential,
        Azure::Core::Credentials::TokenRequestContext tokenRequestContext,
        bool enableTenantDiscovery,
        std::shared_ptr<Blobs::SessionCache> cache)
        : StorageBearerTokenAuthenticationPolicy(
              std::move(credential),
              std::move(tokenRequestContext),
              enableTenantDiscovery),
          m_cache(cache->m_cache)
    {
    }

    std::unique_ptr<HttpPolicy> Clone() const override
    {
      return std::make_unique<SessionAuthenticationPolicy>(*this);
    }

  private:
    std::shared_ptr<TokenCredentialSessionCache> m_cache;

    bool IsRequestEligible(
        const Azure::Core::Http::Request& request,
        const Azure::Core::Url& requestUrl) const
    {
      if (request.GetMethod() != Azure::Core::Http::HttpMethod::Get)
      {
        return false;
      }

      const auto& serviceUrl = m_cache->GetServiceUrl();
      if (requestUrl.GetHost() != serviceUrl.GetHost())
      {
        return false;
      }

      const auto query = requestUrl.GetQueryParameters();
      if (query.count("comp") != 0 || query.count("restype") != 0)
      {
        return false;
      }

      const auto& path = requestUrl.GetPath();
      const auto& servicePath = serviceUrl.GetPath();
      size_t start = 0;
      if (!servicePath.empty() && path.compare(0, servicePath.size(), servicePath) == 0)
      {
        start = servicePath.size();
      }
      while (start < path.size() && path[start] == '/')
      {
        ++start;
      }
      const auto containerEnd = path.find('/', start);
      if (containerEnd == std::string::npos || containerEnd == start)
      {
        return false;
      }
      return containerEnd + 1 < path.size();
    }

    std::unique_ptr<Azure::Core::Http::RawResponse> AuthorizeAndSendRequest(
        Azure::Core::Http::Request& request,
        Azure::Core::Http::Policies::NextHttpPolicy& nextPolicy,
        Azure::Core::Context const& context) const override
    {
      SessionContext sessionRequestContext{request.GetUrl()};
      const auto hostHeader = request.GetHeader("Host");
      if (hostHeader.HasValue())
      {
        sessionRequestContext.Url.SetHost(
            Azure::Core::Url(request.GetUrl().GetScheme() + "://" + hostHeader.Value()).GetHost());
      }

      if (!IsRequestEligible(request, sessionRequestContext.Url))
      {
        return StorageBearerTokenAuthenticationPolicy::AuthorizeAndSendRequest(
            request, nextPolicy, context);
      }

      auto session = m_cache->GetSession(sessionRequestContext, context);
      if (!session.HasValue())
      {
        return StorageBearerTokenAuthenticationPolicy::AuthorizeAndSendRequest(
            request, nextPolicy, context);
      }

      auto sessionContext = context.WithValue(SessionContextKey, SessionTokenInfo(session.Value()));
      auto response = nextPolicy.Send(request, sessionContext);
      if (response->GetStatusCode() != Azure::Core::Http::HttpStatusCode::Unauthorized)
      {
        return response;
      }

      m_cache->InvalidateSession(sessionRequestContext, session.Value());
      request.RemoveHeader(Azure::Storage::_internal::HttpHeaderAuthorization);
      return StorageBearerTokenAuthenticationPolicy::AuthorizeAndSendRequest(
          request, nextPolicy, context);
    }
  };

  TokenAuthenticationPolicies CreateTokenAuthenticationPolicies(
      const std::string& clientUrl,
      std::shared_ptr<const Azure::Core::Credentials::TokenCredential> credential,
      Azure::Core::Credentials::TokenRequestContext tokenRequestContext,
      bool enableTenantDiscovery,
      const BlobClientOptions& options)
  {
    const auto createBearerPolicy = [&credential,
                                     &tokenRequestContext,
                                     enableTenantDiscovery]() -> TokenAuthenticationPolicies {
      TokenAuthenticationPolicies policies;
      policies.TokenAuthPolicy
          = std::make_unique<Azure::Storage::_internal::StorageBearerTokenAuthenticationPolicy>(
              std::move(credential), std::move(tokenRequestContext), enableTenantDiscovery);
      return policies;
    };

    if (options.Session.Mode != SessionMode::Enabled)
    {
      return createBearerPolicy();
    }

    auto cache = options.Session.Cache;
    auto accountName = options.Session.AccountName;
    if (!cache || accountName.empty())
    {
      auto urlParts = Azure::Storage::_internal::ParseStorageUrl(Azure::Core::Url(clientUrl));
      if (!urlParts.HasValue())
      {
        throw std::invalid_argument(
            "SessionOptions.AccountName and the Blob service URL could not be determined from the "
            "client URL. Specify both SessionOptions.AccountName and SessionOptions.Cache for "
            "custom endpoints.");
      }
      if (!accountName.empty() && accountName != urlParts.Value().AccountName)
      {
        throw std::invalid_argument(
            "SessionOptions.AccountName does not match the account name in the client URL.");
      }
      accountName = std::move(urlParts.Value().AccountName);
      if (!cache)
      {
        cache = std::make_shared<Blobs::TokenCredentialSessionCache>(
            urlParts.Value().ServiceUrl, credential, options);
      }
    }
    TokenAuthenticationPolicies policies;
    policies.TokenAuthPolicy = std::make_unique<SessionAuthenticationPolicy>(
        std::move(credential),
        std::move(tokenRequestContext),
        enableTenantDiscovery,
        std::move(cache));
    policies.FinalAuthPolicy = std::make_unique<SessionSigningPolicy>(std::move(accountName));
    return policies;
  }

}}}} // namespace Azure::Storage::Blobs::_detail
