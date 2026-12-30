// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.

#pragma once

#include <azure/core/context.hpp>
#include <azure/core/credentials/credentials.hpp>
#include <azure/storage/blobs/blob_options.hpp>

#include <map>
#include <mutex>

namespace Azure { namespace Core { namespace Http { namespace _internal {
  class HttpPipeline;
}}}} // namespace Azure::Core::Http::_internal

namespace Azure { namespace Storage { namespace Blobs { namespace _detail {

  struct SessionContext final
  {
    Azure::Core::Url Url;
  };

  struct SessionTokenInfo final
  {
    std::string Token;
    std::string Key;
    Azure::DateTime ExpiresOn;
  };

  class TokenCredentialSessionCache final {
  public:
    TokenCredentialSessionCache(
        const std::string& serviceUrl,
        std::shared_ptr<const Azure::Core::Credentials::TokenCredential> credential,
        const BlobClientOptions& options);

    const Azure::Core::Url& GetServiceUrl() const { return m_serviceUrl; }

    Azure::Nullable<SessionTokenInfo> GetSession(
        const SessionContext& sessionContext,
        const Azure::Core::Context& context);

    void InvalidateSession(const SessionContext& sessionContext, const SessionTokenInfo& session);

  private:
    struct CacheEntry
    {
      std::mutex Mutex;
      // Serializes initial creation and refresh for this container.
      std::timed_mutex SessionCreationMutex;
      Azure::Nullable<SessionTokenInfo> Current;
      Azure::DateTime CooldownUntil;
      // When the last Create Session attempt began, used to suppress rapid retries.
      Azure::DateTime LastRefreshStarted;
    };

    Azure::Core::Url m_serviceUrl;
    std::shared_ptr<Azure::Core::Http::_internal::HttpPipeline> m_pipeline;
    std::mutex m_cacheMutex;
    std::map<std::string, std::shared_ptr<CacheEntry>> m_cache;

    std::string GetContainerUrl(const Azure::Core::Url& url) const;
    std::shared_ptr<CacheEntry> GetCacheEntry(const std::string& containerUrl);
    SessionTokenInfo CreateSession(
        const std::string& containerUrl,
        const Azure::Core::Context& context);
  };

}}}} // namespace Azure::Storage::Blobs::_detail
