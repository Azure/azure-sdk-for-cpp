// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.

#include "../../src/private/avro_parser.hpp"

#include <azure/core/io/body_stream.hpp>

#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace Azure { namespace Storage { namespace Test {

  namespace {
    using namespace Azure::Storage::Blobs::_detail;

    void AppendZigZag(std::vector<uint8_t>& out, int64_t value)
    {
      uint64_t encoded = (static_cast<uint64_t>(value) << 1) ^ static_cast<uint64_t>(value >> 63);
      while (encoded >= 0x80)
      {
        out.push_back(static_cast<uint8_t>((encoded & 0x7f) | 0x80));
        encoded >>= 7;
      }
      out.push_back(static_cast<uint8_t>(encoded));
    }

    void AppendBytes(std::vector<uint8_t>& out, const std::string& s)
    {
      AppendZigZag(out, static_cast<int64_t>(s.size()));
      out.insert(out.end(), s.begin(), s.end());
    }

    const std::string QuerySchemaJson = R"json([
      {
        "type": "record",
        "name": "com.microsoft.azure.storage.queryBlobContents.resultData",
        "fields": [
          {"name": "data", "type": "bytes"}
        ]
      },
      {
        "type": "record",
        "name": "com.microsoft.azure.storage.queryBlobContents.progress",
        "fields": [
          {"name": "bytesScanned", "type": "long"},
          {"name": "totalBytes", "type": "long"}
        ]
      },
      {
        "type": "record",
        "name": "com.microsoft.azure.storage.queryBlobContents.error",
        "fields": [
          {"name": "fatal", "type": "boolean"},
          {"name": "name", "type": "string"},
          {"name": "description", "type": "string"},
          {"name": "position", "type": "long"}
        ]
      }
    ])json";

    const std::string DefaultSyncMarker = "0123456789abcdef";

    std::vector<uint8_t> BuildAvroHeader(
        const std::string& schemaJson,
        bool useNegativeMapCount = false,
        bool includeSchema = true)
    {
      std::vector<uint8_t> out = {'O', 'b', 'j', 0x01};
      std::vector<uint8_t> entries;
      int64_t entryCount = 0;
      if (includeSchema)
      {
        AppendBytes(entries, "avro.schema");
        AppendBytes(entries, schemaJson);
        ++entryCount;
      }
      AppendBytes(entries, "avro.codec");
      AppendBytes(entries, "null");
      ++entryCount;

      if (useNegativeMapCount)
      {
        AppendZigZag(out, -entryCount);
        AppendZigZag(out, static_cast<int64_t>(entries.size()));
      }
      else
      {
        AppendZigZag(out, entryCount);
      }
      out.insert(out.end(), entries.begin(), entries.end());
      AppendZigZag(out, 0);
      out.insert(out.end(), DefaultSyncMarker.begin(), DefaultSyncMarker.end());
      return out;
    }

    void AppendAvroBlock(
        std::vector<uint8_t>& out,
        int64_t objectCount,
        const std::vector<uint8_t>& blockPayload,
        const std::string& syncMarker = DefaultSyncMarker)
    {
      AppendZigZag(out, objectCount);
      AppendZigZag(out, static_cast<int64_t>(blockPayload.size()));
      out.insert(out.end(), blockPayload.begin(), blockPayload.end());
      out.insert(out.end(), syncMarker.begin(), syncMarker.end());
    }

    class FragmentedBodyStream final : public Azure::Core::IO::BodyStream {
    public:
      FragmentedBodyStream(std::vector<uint8_t> data, size_t maxChunkSize)
          : m_data(std::move(data)), m_maxChunkSize(maxChunkSize)
      {
      }

      int64_t Length() const override { return static_cast<int64_t>(m_data.size()); }
      void Rewind() override { m_offset = 0; }

    private:
      size_t OnRead(uint8_t* buffer, size_t count, const Azure::Core::Context&) override
      {
        if (m_offset >= m_data.size())
        {
          return 0;
        }
        size_t toRead = (std::min)(count, (std::min)(m_maxChunkSize, m_data.size() - m_offset));
        std::memcpy(buffer, m_data.data() + m_offset, toRead);
        m_offset += toRead;
        return toRead;
      }

      std::vector<uint8_t> m_data;
      size_t m_maxChunkSize;
      size_t m_offset = 0;
    };

    class OverReportingBodyStream final : public Azure::Core::IO::BodyStream {
    public:
      int64_t Length() const override { return -1; }
      void Rewind() override {}

    private:
      size_t OnRead(uint8_t*, size_t count, const Azure::Core::Context&) override
      {
        return count + 1;
      }
    };
  } // namespace

  TEST(AvroParserTest, ValidQueryStreamWithCallbacksAndFragmentedReads)
  {
    auto avro = BuildAvroHeader(QuerySchemaJson, /*useNegativeMapCount=*/true);

    std::vector<uint8_t> block1;
    // Empty resultData record
    AppendZigZag(block1, 0);
    AppendBytes(block1, "");
    // Non-empty resultData record
    AppendZigZag(block1, 0);
    AppendBytes(block1, "hello, ");
    // Progress record
    AppendZigZag(block1, 1);
    AppendZigZag(block1, 42);
    AppendZigZag(block1, 100);
    AppendAvroBlock(avro, 3, block1);

    std::vector<uint8_t> block2;
    // Error record
    AppendZigZag(block2, 2);
    block2.push_back(1);
    AppendBytes(block2, "TestError");
    AppendBytes(block2, "TestDescription");
    AppendZigZag(block2, 7);
    // Final resultData record
    AppendZigZag(block2, 0);
    AppendBytes(block2, "world!");
    AppendAvroBlock(avro, 2, block2);

    int64_t reportedScanned = -1;
    int64_t reportedTotal = -1;
    Blobs::BlobQueryError reportedError;
    bool errorSeen = false;

    AvroStreamParser parser(
        std::make_unique<FragmentedBodyStream>(avro, 1),
        [&](int64_t scanned, int64_t total) {
          reportedScanned = scanned;
          reportedTotal = total;
        },
        [&](Blobs::BlobQueryError err) {
          reportedError = std::move(err);
          errorSeen = true;
        });

    auto output = parser.ReadToEnd();
    EXPECT_EQ(std::string(output.begin(), output.end()), "hello, world!");
    EXPECT_EQ(reportedScanned, 42);
    EXPECT_EQ(reportedTotal, 100);
    EXPECT_TRUE(errorSeen);
    EXPECT_TRUE(reportedError.IsFatal);
    EXPECT_EQ(reportedError.Name, "TestError");
    EXPECT_EQ(reportedError.Description, "TestDescription");
    EXPECT_EQ(reportedError.Position, 7);
  }

  TEST(AvroParserTest, RejectsNegativeStringAndBytesLengthWithTrailingData)
  {
    auto avro = BuildAvroHeader(QuerySchemaJson);

    std::vector<uint8_t> payload;
    // Union index 0 (resultData), negative bytes length (-100) followed by trailing bytes
    AppendZigZag(payload, 0);
    AppendZigZag(payload, -100);
    payload.insert(payload.end(), 64, static_cast<uint8_t>('A'));
    AppendAvroBlock(avro, 1, payload);

    AvroStreamParser parser(
        std::make_unique<Azure::Core::IO::MemoryBodyStream>(avro), nullptr, nullptr);
    EXPECT_THROW(parser.ReadToEnd(), std::runtime_error);
  }

  TEST(AvroParserTest, RejectsOversizedPositiveLengthOnTruncatedStream)
  {
    auto avro = BuildAvroHeader(QuerySchemaJson);

    std::vector<uint8_t> payload;
    AppendZigZag(payload, 0);
    AppendZigZag(payload, (std::numeric_limits<int64_t>::max)());
    payload.insert(payload.end(), 16, static_cast<uint8_t>('B'));
    AppendAvroBlock(avro, 1, payload);

    AvroStreamParser parser(
        std::make_unique<Azure::Core::IO::MemoryBodyStream>(avro), nullptr, nullptr);
    EXPECT_THROW(parser.ReadToEnd(), std::runtime_error);
  }

  TEST(AvroParserTest, RejectsInvalidContainerBlockHeadersAndBoundaries)
  {
    // Negative block size
    {
      auto avro = BuildAvroHeader(QuerySchemaJson);
      AppendZigZag(avro, 1);
      AppendZigZag(avro, -5);
      avro.insert(avro.end(), 32, static_cast<uint8_t>('C'));

      AvroStreamParser parser(
          std::make_unique<Azure::Core::IO::MemoryBodyStream>(avro), nullptr, nullptr);
      EXPECT_THROW(parser.ReadToEnd(), std::runtime_error);
    }

    // Negative object count
    {
      auto avro = BuildAvroHeader(QuerySchemaJson);
      AppendZigZag(avro, -1);
      AppendZigZag(avro, 4);
      avro.insert(avro.end(), 4, 0);
      avro.insert(avro.end(), DefaultSyncMarker.begin(), DefaultSyncMarker.end());

      AvroStreamParser parser(
          std::make_unique<Azure::Core::IO::MemoryBodyStream>(avro), nullptr, nullptr);
      EXPECT_THROW(parser.ReadToEnd(), std::runtime_error);
    }

    // Zero object count
    {
      auto avro = BuildAvroHeader(QuerySchemaJson);
      AppendZigZag(avro, 0);
      AppendZigZag(avro, 0);
      avro.insert(avro.end(), DefaultSyncMarker.begin(), DefaultSyncMarker.end());

      AvroStreamParser parser(
          std::make_unique<Azure::Core::IO::MemoryBodyStream>(avro), nullptr, nullptr);
      EXPECT_THROW(parser.ReadToEnd(), std::runtime_error);
    }

    // Object reads past declared block size
    {
      auto avro = BuildAvroHeader(QuerySchemaJson);
      std::vector<uint8_t> payload;
      AppendZigZag(payload, 0);
      AppendBytes(payload, "abcdefgh");
      // Declare smaller block size than actual payload
      AppendZigZag(avro, 1);
      AppendZigZag(avro, 2);
      avro.insert(avro.end(), payload.begin(), payload.end());
      avro.insert(avro.end(), DefaultSyncMarker.begin(), DefaultSyncMarker.end());

      AvroStreamParser parser(
          std::make_unique<Azure::Core::IO::MemoryBodyStream>(avro), nullptr, nullptr);
      EXPECT_THROW(parser.ReadToEnd(), std::runtime_error);
    }

    // Trailing unconsumed bytes inside declared block size
    {
      auto avro = BuildAvroHeader(QuerySchemaJson);
      std::vector<uint8_t> payload;
      AppendZigZag(payload, 0);
      AppendBytes(payload, "ok");
      payload.push_back(0x00); // Extra unconsumed byte
      AppendAvroBlock(avro, 1, payload);

      AvroStreamParser parser(
          std::make_unique<Azure::Core::IO::MemoryBodyStream>(avro), nullptr, nullptr);
      EXPECT_THROW(parser.ReadToEnd(), std::runtime_error);
    }
  }

  TEST(AvroParserTest, RejectsInvalidVarints)
  {
    // 11 continuation bytes
    {
      std::vector<uint8_t> badVarint(11, 0x80);
      badVarint.push_back(0x00);
      Azure::Core::IO::MemoryBodyStream stream(badVarint);
      AvroStreamReader reader(stream);
      EXPECT_THROW(reader.ParseInt(Azure::Core::Context()), std::runtime_error);
    }

    // 10th byte > 1 (overflows uint64_t)
    {
      std::vector<uint8_t> badVarint(9, 0x80);
      badVarint.push_back(0x02);
      Azure::Core::IO::MemoryBodyStream stream(badVarint);
      AvroStreamReader reader(stream);
      EXPECT_THROW(reader.ParseInt(Azure::Core::Context()), std::runtime_error);
    }

    // Truncated varint in ReaderPos
    {
      std::vector<uint8_t> truncated = {0x80};
      AvroStreamReader::ReaderPos pos{&truncated, 0};
      AvroDatum datum(AvroSchema::LongSchema);
      EXPECT_THROW(datum.Fill(pos), std::runtime_error);
    }
  }

  TEST(AvroParserTest, RejectsInvalidUnionIndices)
  {
    for (int64_t badIndex : std::vector<int64_t>{-1, 3, 100})
    {
      auto avro = BuildAvroHeader(QuerySchemaJson);
      std::vector<uint8_t> payload;
      AppendZigZag(payload, badIndex);
      AppendBytes(payload, "data");
      AppendAvroBlock(avro, 1, payload);

      AvroStreamParser parser(
          std::make_unique<Azure::Core::IO::MemoryBodyStream>(avro), nullptr, nullptr);
      EXPECT_THROW(parser.ReadToEnd(), std::runtime_error);
    }
  }

  TEST(AvroParserTest, RejectsInvalidFixedAndSchemaDefinitions)
  {
    EXPECT_THROW(AvroSchema::FixedSchema("BadFixed", -1), std::runtime_error);

    // Missing avro.schema metadata
    {
      auto avro = BuildAvroHeader(QuerySchemaJson, false, /*includeSchema=*/false);
      AvroStreamParser parser(
          std::make_unique<Azure::Core::IO::MemoryBodyStream>(avro), nullptr, nullptr);
      EXPECT_THROW(parser.ReadToEnd(), std::runtime_error);
    }

    // Negative fixed size in JSON schema
    {
      auto avro = BuildAvroHeader(R"json({"type":"fixed","name":"F","size":-4})json");
      AvroStreamParser parser(
          std::make_unique<Azure::Core::IO::MemoryBodyStream>(avro), nullptr, nullptr);
      EXPECT_THROW(parser.ReadToEnd(), std::runtime_error);
    }

    // Unrecognized schema type
    {
      auto avro = BuildAvroHeader(R"json("nonexistent_type")json");
      AvroStreamParser parser(
          std::make_unique<Azure::Core::IO::MemoryBodyStream>(avro), nullptr, nullptr);
      EXPECT_THROW(parser.ReadToEnd(), std::runtime_error);
    }
  }

  TEST(AvroParserTest, RejectsInvalidMapAndArrayBlockCountsAndSizes)
  {
    // INT64_MIN map block count
    {
      std::vector<uint8_t> data;
      AppendZigZag(data, (std::numeric_limits<int64_t>::min)());
      AppendZigZag(data, 0);
      Azure::Core::IO::MemoryBodyStream stream(data);
      AvroStreamReader reader(stream);
      AvroDatum datum(AvroSchema::MapSchema(AvroSchema::BytesSchema));
      EXPECT_THROW(datum.Fill(reader, Azure::Core::Context()), std::runtime_error);
    }

    // Negative array block size with negative count
    {
      std::vector<uint8_t> data;
      AppendZigZag(data, -1);
      AppendZigZag(data, -10);
      Azure::Core::IO::MemoryBodyStream stream(data);
      AvroStreamReader reader(stream);
      AvroDatum datum(AvroSchema::ArraySchema(AvroSchema::StringSchema));
      EXPECT_THROW(datum.Fill(reader, Azure::Core::Context()), std::runtime_error);
    }

    // Map block size mismatch in Value<AvroMap>()
    {
      std::vector<uint8_t> entry;
      AppendBytes(entry, "k");
      AppendBytes(entry, "v");

      std::vector<uint8_t> data;
      AppendZigZag(data, -1);
      AppendZigZag(data, static_cast<int64_t>(entry.size() + 1)); // Declared 1 byte too large
      data.insert(data.end(), entry.begin(), entry.end());
      data.push_back(0x00); // Consumed as part of block, then terminating 0
      AppendZigZag(data, 0);

      Azure::Core::IO::MemoryBodyStream stream(data);
      AvroStreamReader reader(stream);
      AvroDatum datum(AvroSchema::MapSchema(AvroSchema::BytesSchema));
      datum.Fill(reader, Azure::Core::Context());
      EXPECT_THROW(datum.Value<AvroMap>(), std::runtime_error);
    }
  }

  TEST(AvroParserTest, StreamReaderHandlesPreloadOverflowAndInvalidReadCount)
  {
    {
      std::vector<uint8_t> data = {1, 2, 3, 4};
      Azure::Core::IO::MemoryBodyStream stream(data);
      AvroStreamReader reader(stream);
      EXPECT_THROW(
          reader.Preload((std::numeric_limits<size_t>::max)(), Azure::Core::Context()),
          std::runtime_error);
    }

    {
      OverReportingBodyStream badStream;
      AvroStreamReader reader(badStream);
      EXPECT_THROW(reader.TryPreload(16, Azure::Core::Context()), std::runtime_error);
    }
  }

}}} // namespace Azure::Storage::Test
