// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.

// Useful utilities for the Event Hubs Clients.
#pragma once

#include "azure/messaging/eventhubs/event_data_batch.hpp"
#include "azure/messaging/eventhubs/eventhubs_exception.hpp"
#include "azure/messaging/eventhubs/models/management_models.hpp"
#include "azure/messaging/eventhubs/partition_client.hpp"
#include "package_version.hpp"

#include <azure/core/amqp/internal/connection.hpp>
#include <azure/core/amqp/internal/management.hpp>
#include <azure/core/amqp/internal/session.hpp>
#include <azure/core/context.hpp>
#include <azure/core/credentials/credentials.hpp>
#include <azure/core/http/http.hpp>
#include <azure/core/internal/diagnostics/log.hpp>

#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

using namespace Azure::Core::Amqp::Models;

namespace Azure { namespace Messaging { namespace EventHubs { namespace _detail {

  constexpr bool EnableAmqpTrace = true;

  struct ConnectionStringDetails final
  {
    std::shared_ptr<const Azure::Core::Credentials::TokenCredential> Credential;
    std::string EventHub;
    std::string FullyQualifiedNamespace;
    std::string ServiceScheme;
    std::uint16_t Port;
  };

  class EventHubsExceptionFactory {
  public:
    /**
     * @brief Constructs a #EventHubsException with a message, an error condition, and an HTTP
     * status code.
     *
     * This constructor is primarily intended for use by the EventHubs Properties events, which
     * report their status using HTTP status codes.
     *
     * @param error The AMQP error indicating the error.
     * @param statusCode The HTTP status code associated with the error.
     */
    static EventHubsException CreateEventHubsException(
        Azure::Core::Amqp::Models::_internal::AmqpError const& error,
        std::uint32_t statusCode)
    {
      EventHubsException rv(error.Description);
      rv.ErrorCondition = error.Condition.ToString();
      rv.ErrorDescription = error.Description;
      rv.StatusCode = statusCode;
      rv.IsTransient = IsErrorTransient(error.Condition);
      return rv;
    }
    /**
     * @brief Constructs a #EventHubsException with an error condition.
     *
     * @param error The AMQP Error indicating the error.
     */
    static EventHubsException CreateEventHubsException(
        Azure::Core::Amqp::Models::_internal::AmqpError const& error)
    {
      EventHubsException rv(error.Description);
      Azure::Core::Diagnostics::_internal::Log::Stream(
          Azure::Core::Diagnostics::Logger::Level::Error)
          << "Creating EventHubsException with error condition: " << error;
      ;
      rv.ErrorCondition = error.Condition.ToString();
      rv.ErrorDescription = error.Description;
      rv.IsTransient = IsErrorTransient(error.Condition);
      return rv;
    }

  private:
    static bool IsErrorTransient(
        Azure::Core::Amqp::Models::_internal::AmqpErrorCondition const& condition);
  };

  // A condition such as amqp:link:stolen describes a state a new attach cannot fix.
  inline bool ShouldRebuildReceiver(EventHubsException const& exception)
  {
    return exception.IsTransient || exception.ErrorCondition.empty();
  }

  // On uAMQP this type also covers a dead $cbs link (#7330), so keep the condition empty
  // and let the rebuild budget decide whether another attach is worth trying.
  inline EventHubsException TranslateAuthenticationFailure(
      Azure::Core::Credentials::AuthenticationException const& failure)
  {
    return EventHubsException{failure.what()};
  }

  // The service keeps the link attached when it rejects an oversized transfer or reports
  // that it is busy. Every other failure can mean a dead link, session, or connection.
  inline bool ShouldInvalidateSender(EventHubsException const& exception)
  {
    using Azure::Core::Amqp::Models::_internal::AmqpErrorCondition;
    return exception.ErrorCondition != AmqpErrorCondition::LinkPayloadSizeExceeded.ToString()
        && exception.ErrorCondition != AmqpErrorCondition::ServerBusyError.ToString();
  }

  // A rebuild starts after the last delivered offset, so the caller sees no duplicate
  // event. Before the first delivery there is no offset yet, so keep the original position.
  inline Models::StartPosition ResumeStartPosition(
      Models::StartPosition const& originalPosition,
      Azure::Nullable<std::string> const& lastReceivedOffset)
  {
    if (!lastReceivedOffset.HasValue())
    {
      return originalPosition;
    }

    Models::StartPosition resumePosition;
    resumePosition.Offset = lastReceivedOffset.Value();
    resumePosition.Inclusive = false;
    return resumePosition;
  }

  class EventDataBatchFactory final {
  public:
    static EventDataBatch CreateEventDataBatch(EventDataBatchOptions const& options);
    EventDataBatchFactory() = delete;
  };

  class PartitionClientFactory final {
  public:
    static PartitionClient CreatePartitionClient(
        Azure::Core::Amqp::_internal::Session const& session,
        std::string const& partitionUrl,
        std::string const& receiverName,
        std::string clientIdentifier,
        std::string partitionId,
        PartitionClientOptions options,
        Azure::Core::Http::Policies::RetryOptions retryOptions,
        Azure::Core::Tracing::_internal::TracingContextFactory tracingFactory,
        std::string eventHubName,
        std::string fullyQualifiedNamespace,
        Azure::Core::Context const& context);
    PartitionClientFactory() = delete;
  };

  class EventHubsPropertiesClient {
  public:
    using ManagementClientFactory = Azure::Core::Amqp::_internal::ManagementClient (*)(
        Azure::Core::Amqp::_internal::Session const&,
        std::string const&,
        Azure::Core::Amqp::_internal::ManagementClientOptions const&);

    static Azure::Core::Amqp::_internal::ManagementClient CreateManagementClient(
        Azure::Core::Amqp::_internal::Session const& session,
        std::string const& eventHub,
        Azure::Core::Amqp::_internal::ManagementClientOptions const& options)
    {
      return session.CreateManagementClient(eventHub, options);
    }

    // Internal injection point for failures between beginning the session and assigning the client.
    EventHubsPropertiesClient(
        Azure::Core::Amqp::_internal::Session session,
        std::string eventHubName,
        ManagementClientFactory createManagementClient = CreateManagementClient)
        : m_session{std::move(session)}, m_eventHub{std::move(eventHubName)},
          m_createManagementClient{createManagementClient}
    {
    }

    EventHubsPropertiesClient(
        const Azure::Core::Amqp::_internal::Connection& connection,
        std::string eventHubName)
        : EventHubsPropertiesClient(connection.CreateSession(), std::move(eventHubName)) {};

    ~EventHubsPropertiesClient()
    {
      // Finish both management and session cleanup, including partially initialized clients.
      // Explicit Close and destruction use the same ownership checks.
      try
      {
        Close({});
      }
      catch (std::exception const& ex)
      {
        Azure::Core::Diagnostics::_internal::Log::Stream(
            Azure::Core::Diagnostics::Logger::Level::Warning)
            << "Exception in EventHubsPropertiesClient::~EventHubsPropertiesClient(): "
            << ex.what();
      }
    }

    Models::EventHubProperties GetEventHubsProperties(
        std::string const& eventHubName,
        Core::Context const& context)
    {

#if defined(ENABLE_UAMQP)
      auto lock = AcquireManagementLock(context);
      auto operationContext = CreateOperationContext(context);
#else
      auto const* operationContext = &context;
#endif
      EnsureManagementClient(*operationContext);

      // Send a message to the management endpoint to retrieve the properties of the eventhub.
      Azure::Core::Amqp::Models::AmqpMessage message;
      message.ApplicationProperties["name"]
          = static_cast<Azure::Core::Amqp::Models::AmqpValue>(eventHubName);
      message.SetBody(Azure::Core::Amqp::Models::AmqpValue{});
      auto result = m_managementClient->ExecuteOperation(
          "READ" /* operation */,
          "com.microsoft:eventhub" /* type of operation */,
          "" /* locales */,
          message,
          *operationContext);

      Models::EventHubProperties properties;
      if (result.Status != Azure::Core::Amqp::_internal::ManagementOperationStatus::Ok)
      {
        Azure::Core::Diagnostics::_internal::Log::Stream(
            Azure::Core::Diagnostics::Logger::Level::Warning)
            << "Management operation failed. StatusCode: " << result.StatusCode
            << " Error: " << result.Error;
        throw _detail::EventHubsExceptionFactory::CreateEventHubsException(
            result.Error, result.StatusCode);
      }
      else
      {
        if (result.Message->BodyType != Azure::Core::Amqp::Models::MessageBodyType::Value)
        {
          throw std::runtime_error("Unexpected body type");
        }

        auto const& body = result.Message->GetBodyAsAmqpValue();
        if (body.GetType() != Azure::Core::Amqp::Models::AmqpValueType::Map)
        {
          throw std::runtime_error("Unexpected body type");
        }
        auto bodyMap = body.AsMap();
        properties.Name = static_cast<std::string>(bodyMap["name"]);
        properties.CreatedOn = Azure::DateTime(
            std::chrono::system_clock::from_time_t(
                std::chrono::duration_cast<std::chrono::seconds>(
                    static_cast<std::chrono::milliseconds>(bodyMap["created_at"].AsTimestamp()))
                    .count()));
        auto partitions = bodyMap["partition_ids"].AsArray();
        for (const auto& partition : partitions)
        {
          properties.PartitionIds.push_back(static_cast<std::string>(partition));
        }
      }
      return properties;
    }

    Models::EventHubPartitionProperties GetEventHubsPartitionProperties(
        std::string const& eventHubName,
        std::string const& partitionId,
        Core::Context const& context)
    {
#if defined(ENABLE_UAMQP)
      auto lock = AcquireManagementLock(context);
      auto operationContext = CreateOperationContext(context);
#else
      auto const* operationContext = &context;
#endif
      EnsureManagementClient(*operationContext);

      // Send a message to the management endpoint to retrieve the properties of the eventhub.
      Azure::Core::Amqp::Models::AmqpMessage message;
      message.ApplicationProperties["name"]
          = static_cast<Azure::Core::Amqp::Models::AmqpValue>(eventHubName);
      message.ApplicationProperties["partition"]
          = Azure::Core::Amqp::Models::AmqpValue{partitionId};
      message.SetBody(Azure::Core::Amqp::Models::AmqpValue{});
      auto result = m_managementClient->ExecuteOperation(
          "READ" /* operation */,
          "com.microsoft:partition" /* type of operation */,
          "" /* locales */,
          message,
          *operationContext);

      Models::EventHubPartitionProperties properties;
      if (result.Status != Azure::Core::Amqp::_internal::ManagementOperationStatus::Ok)
      {
        throw _detail::EventHubsExceptionFactory::CreateEventHubsException(
            result.Error, result.StatusCode);
      }
      else
      {
        if (result.Message->BodyType != Azure::Core::Amqp::Models::MessageBodyType::Value)
        {
          throw std::runtime_error("Unexpected body type");
        }

        auto const& body = result.Message->GetBodyAsAmqpValue();
        if (body.GetType() != Azure::Core::Amqp::Models::AmqpValueType::Map)
        {
          throw std::runtime_error("Unexpected body type");
        }
        auto bodyMap = body.AsMap();
        properties.Name = static_cast<std::string>(bodyMap["name"]);
        properties.PartitionId = static_cast<std::string>(bodyMap["partition"]);
        properties.BeginningSequenceNumber = bodyMap["begin_sequence_number"];
        properties.LastEnqueuedSequenceNumber = bodyMap["last_enqueued_sequence_number"];
        // For <reasons> the last enqueued offset is returned as a string. Convert to an int64.
        properties.LastEnqueuedOffset = static_cast<std::string>(bodyMap["last_enqueued_offset"]);

        properties.LastEnqueuedTimeUtc = Azure::DateTime(
            std::chrono::system_clock::from_time_t(
                std::chrono::duration_cast<std::chrono::seconds>(
                    static_cast<std::chrono::milliseconds>(
                        bodyMap["last_enqueued_time_utc"].AsTimestamp()))
                    .count()));
        properties.IsEmpty = bodyMap["is_partition_empty"];
      }
      return properties;
    }

    void Close(Azure::Core::Context const& context)
    {
#if defined(ENABLE_UAMQP)
      {
        // Cancel before waiting for the operation lock: a query may have no caller deadline.
        // Reject queries on stale references once producer/consumer invalidation starts.
        std::lock_guard<std::mutex> cancellationLock(m_operationContextMutex);
        m_isClosed = true;
        if (auto operationContext = m_operationContext.lock())
        {
          operationContext->Cancel();
        }
      }
#endif
      std::unique_lock<std::timed_mutex> lock(m_managementClientMutex);
      if (m_managementClientIsOpen)
      {
        // ManagementClient::Close releases its links even when it reports a close failure.
        m_managementClientIsOpen = false;
        try
        {
          m_managementClient->Close(context);
        }
        catch (std::exception const& ex)
        {
          Azure::Core::Diagnostics::_internal::Log::Stream(
              Azure::Core::Diagnostics::Logger::Level::Warning)
              << "Exception while closing the management client: " << ex.what();
        }
      }
      // Drop link ownership before ending the session. Its native end frees link endpoints.
      m_managementClient.reset();
      // Beginning the session precedes management creation, which can throw before assignment.
      if (m_sessionIsBegun)
      {
        try
        {
          m_session.End(context);
          m_sessionIsBegun = false;
        }
        catch (std::exception const& ex)
        {
          Azure::Core::Diagnostics::_internal::Log::Stream(
              Azure::Core::Diagnostics::Logger::Level::Warning)
              << "Exception while ending the properties client session: " << ex.what();
        }
      }
    }

  private:
#if defined(ENABLE_UAMQP)
    std::unique_lock<std::timed_mutex> AcquireManagementLock(Azure::Core::Context const& context)
    {
      context.ThrowIfCancelled();
      std::unique_lock<std::timed_mutex> lock(m_managementClientMutex, std::defer_lock);
      // A query waiting behind an unanswered operation must still observe its own cancellation.
      while (!lock.try_lock_for(std::chrono::milliseconds(10)))
      {
        context.ThrowIfCancelled();
      }
      context.ThrowIfCancelled();
      return lock;
    }

    std::shared_ptr<Azure::Core::Context> CreateOperationContext(
        Azure::Core::Context const& context)
    {
      std::lock_guard<std::mutex> lock(m_operationContextMutex);
      if (m_isClosed)
      {
        throw Azure::Core::OperationCancelledException("Properties client is closed.");
      }
      // A child inherits caller cancellation but can be cancelled without changing the caller.
      auto operationContext
          = std::make_shared<Azure::Core::Context>(context.WithDeadline(context.GetDeadline()));
      m_operationContext = operationContext;
      return operationContext;
    }
#endif

    void EnsureManagementClient(Azure::Core::Context const& context)
    {
#if !defined(ENABLE_UAMQP)
      // Rust management calls do not yet observe cancellation of the child context.
      // Keep the lock limited to initialization until that support is available.
      std::unique_lock<std::timed_mutex> lock(m_managementClientMutex);
#endif
      // With uAMQP, the getter holds this lock through operation completion.
      if (!m_managementClient)
      {
        if (!m_sessionIsBegun)
        {
          m_session.Begin(context);
          m_sessionIsBegun = true;
        }

        // Create a management client off the session.
        // Eventhubs management APIs return a status code in the "status-code" application
        // properties.
        Azure::Core::Amqp::_internal::ManagementClientOptions managementClientOptions;
        managementClientOptions.EnableTrace = _detail::EnableAmqpTrace;
        managementClientOptions.ExpectedStatusCodeKeyName = "status-code";
        m_managementClient = std::make_unique<Azure::Core::Amqp::_internal::ManagementClient>(
            m_createManagementClient(m_session, m_eventHub, managementClientOptions));

        auto openResult{m_managementClient->Open(context)};
        if (openResult != Azure::Core::Amqp::_internal::ManagementOpenStatus::Ok)
        {
          throw std::runtime_error("Could not open Management client");
        }
        m_managementClientIsOpen = true;
      }
    }

    std::timed_mutex m_managementClientMutex;
#if defined(ENABLE_UAMQP)
    std::mutex m_operationContextMutex;
    std::weak_ptr<Azure::Core::Context> m_operationContext;
    bool m_isClosed{false};
#endif
    Azure::Core::Amqp::_internal::Session m_session;
    std::unique_ptr<Azure::Core::Amqp::_internal::ManagementClient> m_managementClient;
    bool m_managementClientIsOpen{false};
    bool m_sessionIsBegun{false};
    std::string m_eventHub;
    ManagementClientFactory m_createManagementClient;
  };

  class EventHubsUtilities {

  public:
    static ConnectionStringDetails CreateConnectionStringDetails(
        std::string const& connectionString,
        std::string const& eventHub);

    template <typename T>
    static void SetUserAgent(T& options, std::string const& applicationId, long cplusplusValue)
    {
      constexpr const char* packageName = "azure-messaging-eventhubs-cpp";

      options.Properties.emplace(AmqpSymbol{"product"}, packageName);
      options.Properties.emplace(AmqpSymbol{"version"}, PackageVersion::ToString());
#if defined(AZ_PLATFORM_WINDOWS)
      options.Properties.emplace(AmqpSymbol{"platform"}, "Windows");
#elif defined(AZ_PLATFORM_LINUX)
      options.Properties.emplace(AmqpSymbol{"platform"}, "Linux");
#elif defined(AZ_PLATFORM_MAC)
      options.Properties.emplace(AmqpSymbol{"platform"}, "Mac");
#endif
      options.Properties.emplace(
          AmqpSymbol{"user-agent"},
          Azure::Core::Http::_internal::HttpShared::GenerateUserAgent(
              packageName, PackageVersion::ToString(), applicationId, cplusplusValue));
    }

    static void LogRawBuffer(std::ostream& os, std::vector<uint8_t> const& buffer);
    ~EventHubsUtilities() = delete;
  };

}}}} // namespace Azure::Messaging::EventHubs::_detail
