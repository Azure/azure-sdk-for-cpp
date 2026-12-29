// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.

#include "azure/messaging/eventhubs/checkpointstore_blob/blob_checkpoint_store.hpp"
#include "eventhubs_test_base.hpp"

namespace Azure { namespace Messaging { namespace EventHubs { namespace Test {

  namespace {
    class ClaimTransport final : public Azure::Core::Http::HttpTransport {
    public:
      std::string ErrorCode = "ConditionNotMet";

      std::unique_ptr<Azure::Core::Http::RawResponse> Send(
          Azure::Core::Http::Request& request,
          Azure::Core::Context const&) override
      {
        using namespace Azure::Core::Http;
        // The store creates the container before updating blob metadata.
        if (request.GetUrl().GetQueryParameters().count("comp") == 0)
        {
          auto response = std::make_unique<RawResponse>(1, 1, HttpStatusCode::Created, "Created");
          response->SetHeader("etag", "etag");
          response->SetHeader("last-modified", "Wed, 21 Oct 2015 07:28:00 GMT");
          response->SetBodyStream(std::make_unique<Azure::Core::IO::MemoryBodyStream>(nullptr, 0));
          return response;
        }
        auto response = std::make_unique<RawResponse>(
            1, 1, HttpStatusCode::PreconditionFailed, "Precondition Failed");
        response->SetHeader("x-ms-error-code", ErrorCode);
        response->SetBodyStream(std::make_unique<Azure::Core::IO::MemoryBodyStream>(nullptr, 0));
        return response;
      }
    };
  } // namespace

  TEST(BlobOwnershipTest, OnlySkipEtagConflicts)
  {
    auto transport = std::make_shared<ClaimTransport>();
    Azure::Storage::Blobs::BlobClientOptions options;
    options.Transport.Transport = transport;
    Azure::Storage::Blobs::BlobContainerClient container(
        "https://example.blob.core.windows.net/checkpoints", options);
    BlobCheckpointStore store(container);
    std::vector<Models::Ownership> claims{
        Models::Ownership{"group", "hub", "namespace", "0", "owner", Azure::ETag("stale")}};

    EXPECT_TRUE(store.ClaimOwnership(claims).empty());
    transport->ErrorCode = "LeaseIdMissing";
    try
    {
      store.ClaimOwnership(claims);
      FAIL() << "Expected the lease error to reach the caller";
    }
    catch (Azure::Core::RequestFailedException const& ex)
    {
      EXPECT_EQ(Azure::Core::Http::HttpStatusCode::PreconditionFailed, ex.StatusCode);
      EXPECT_EQ("LeaseIdMissing", ex.ErrorCode);
    }
  }

  class BlobCheckpointStoreTest : public EventHubsTestBase {
    virtual void SetUp() override
    {
      EventHubsTestBase::SetUp();
      m_blobClientOptions = InitClientOptions<Azure::Storage::Blobs::BlobClientOptions>();
    }

  protected:
    std::string GetRandomName()
    {
      std::string name = "checkpoint";
      if (m_testContext.IsLiveMode())
      {
        name.append(Azure::Core::Uuid::CreateUuid().ToString());
      }
      else
      {
        name.append("-recording");
      }
      return name;
    }

    Azure::Storage::Blobs::BlobContainerClient CreateBlobContainerClient(
        std::string const& testName)
    {
      if (GetParam() == AuthType::ManagedIdentity)
      {
        return Azure::Storage::Blobs::BlobContainerClient(
            GetEnv("CHECKPOINTSTORE_STORAGE_URL") + "/" + testName,
            GetTestCredential(),
            m_blobClientOptions);
      }
      else
      {
        throw std::runtime_error("AuthType not supported");
      }
    }

    Azure::Storage::Blobs::BlobClientOptions m_blobClientOptions;
  };

  TEST_P(BlobCheckpointStoreTest, TestCheckpoints)
  {
    std::string const testName = GetRandomName();
    std::string consumerGroup = GetEnv("EVENTHUB_CONSUMER_GROUP");

    auto containerClient{CreateBlobContainerClient(testName)};

    std::shared_ptr<CheckpointStore> checkpointStore{
        std::make_shared<Azure::Messaging::EventHubs::BlobCheckpointStore>(containerClient)};

    auto checkpoints = checkpointStore->ListCheckpoints(
        "fully-qualified-namespace", "event-hub-name", "consumer-group");

    EXPECT_EQ(0ul, checkpoints.size());

    checkpointStore->UpdateCheckpoint(Azure::Messaging::EventHubs::Models::Checkpoint{
        consumerGroup,
        "event-hub-name",
        "ns.servicebus.windows.net",
        "partition-id",
        std::string("101"),
        202,
    });

    {
      // There still should be no checkpoints in the partition we first queried.
      checkpoints = checkpointStore->ListCheckpoints(
          "fully-qualified-namespace", "event-hub-name", "consumer-group");
      EXPECT_EQ(0ul, checkpoints.size());
    }

    checkpoints = checkpointStore->ListCheckpoints(
        "ns.servicebus.windows.net", "event-hub-name", consumerGroup);
    EXPECT_EQ(checkpoints.size(), 1ul);
    EXPECT_EQ(consumerGroup, checkpoints[0].ConsumerGroup);
    EXPECT_EQ("event-hub-name", checkpoints[0].EventHubName);
    EXPECT_EQ("ns.servicebus.windows.net", checkpoints[0].FullyQualifiedNamespaceName);
    EXPECT_EQ("partition-id", checkpoints[0].PartitionId);
    EXPECT_EQ(202, checkpoints[0].SequenceNumber.Value());
    EXPECT_EQ("101", checkpoints[0].Offset.Value());

    checkpointStore->UpdateCheckpoint(Azure::Messaging::EventHubs::Models::Checkpoint{
        consumerGroup,
        "event-hub-name",
        "ns.servicebus.windows.net",
        "partition-id",
        std::string("102"),
        203,
    });

    checkpoints = checkpointStore->ListCheckpoints(
        "ns.servicebus.windows.net", "event-hub-name", consumerGroup);
    EXPECT_EQ(checkpoints.size(), 1ul);
    EXPECT_EQ(consumerGroup, checkpoints[0].ConsumerGroup);
    EXPECT_EQ("event-hub-name", checkpoints[0].EventHubName);
    EXPECT_EQ("ns.servicebus.windows.net", checkpoints[0].FullyQualifiedNamespaceName);
    EXPECT_EQ("partition-id", checkpoints[0].PartitionId);
    EXPECT_EQ(203, checkpoints[0].SequenceNumber.Value());
    EXPECT_EQ("102", checkpoints[0].Offset.Value());
  }

  TEST_P(BlobCheckpointStoreTest, TestOwnerships)
  {
    std::string const testName = GetRandomName();

    auto containerClient{CreateBlobContainerClient(testName)};

    std::shared_ptr<CheckpointStore> checkpointStore{
        std::make_shared<Azure::Messaging::EventHubs::BlobCheckpointStore>(containerClient)};

    auto ownerships = checkpointStore->ListOwnership(
        "fully-qualified-namespace", "event-hub-name", "consumer-group");
    EXPECT_EQ(0ul, ownerships.size());

    ownerships = checkpointStore->ClaimOwnership(
        std::vector<Azure::Messaging::EventHubs::Models::Ownership>{});
    EXPECT_EQ(0ul, ownerships.size());

    ownerships = checkpointStore->ClaimOwnership(
        std::vector<Azure::Messaging::EventHubs::Models::Ownership>{
            Azure::Messaging::EventHubs::Models::Ownership{
                "$Default",
                "event-hub-name",
                "ns.servicebus.windows.net",
                "partition-id",
                "owner-id"}});

    // Fail the test immediately if there isn't an entry in the ownerships vector.
    ASSERT_EQ(1ul, ownerships.size());
    EXPECT_EQ("$Default", ownerships[0].ConsumerGroup);
    EXPECT_EQ("event-hub-name", ownerships[0].EventHubName);
    EXPECT_EQ("ns.servicebus.windows.net", ownerships[0].FullyQualifiedNamespace);
    EXPECT_EQ("partition-id", ownerships[0].PartitionId);
    EXPECT_EQ("owner-id", ownerships[0].OwnerId);
    EXPECT_TRUE(ownerships[0].ETag.HasValue());
    EXPECT_TRUE(ownerships[0].LastModifiedTime.HasValue());
    Azure::ETag validEtag = ownerships[0].ETag.Value();
    //    Azure::DateTime lastDatetime = ownerships[0].LastModifiedTime.Value();
    //
    // This ownership should NOT take precedence over the previous ownership, so the set of
    // ownerships returned should be empty.
    ownerships = checkpointStore->ClaimOwnership(
        std::vector<Azure::Messaging::EventHubs::Models::Ownership>{
            Azure::Messaging::EventHubs::Models::Ownership{
                "$Default",
                "event-hub-name",
                "ns.servicebus.windows.net",
                "partition-id",
                "owner-id",
                Azure::ETag("randomETAG")}});
    EXPECT_EQ(0ul, ownerships.size());

    ownerships = checkpointStore->ClaimOwnership(
        std::vector<Azure::Messaging::EventHubs::Models::Ownership>{
            Azure::Messaging::EventHubs::Models::Ownership{
                "$Default",
                "event-hub-name",
                "ns.servicebus.windows.net",
                "partition-id",
                "owner-id",
                validEtag}});

    EXPECT_EQ(1ul, ownerships.size());
    EXPECT_NE(validEtag, ownerships[0].ETag.Value());
    EXPECT_EQ("$Default", ownerships[0].ConsumerGroup);
    EXPECT_EQ("event-hub-name", ownerships[0].EventHubName);
    EXPECT_EQ("ns.servicebus.windows.net", ownerships[0].FullyQualifiedNamespace);
    EXPECT_EQ("partition-id", ownerships[0].PartitionId);
    EXPECT_EQ("owner-id", ownerships[0].OwnerId);
  }

  namespace {
    static std::string GetSuffix(const testing::TestParamInfo<AuthType>& info)
    {
      std::string stringValue = "";
      switch (info.param)
      {
        case AuthType::ManagedIdentity:
          stringValue = "ManagedIdentity";
          break;
      }
      return stringValue;
    }
  } // namespace
  INSTANTIATE_TEST_SUITE_P(
      EventHubs,
      BlobCheckpointStoreTest,
      ::testing::Values(AuthType::ManagedIdentity),
      GetSuffix);

}}}} // namespace Azure::Messaging::EventHubs::Test
