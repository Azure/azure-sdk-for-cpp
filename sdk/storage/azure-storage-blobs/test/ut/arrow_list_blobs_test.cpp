// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.

#include <azure/storage/blobs/blob_responses.hpp>
#include <azure/storage/common/storage_exception.hpp>

#include <limits>

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 6385)
#pragma warning(disable : 28251)
#endif

#include <nanoarrow/nanoarrow.hpp>
#include <nanoarrow/nanoarrow_ipc.hpp>

#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <gtest/gtest.h>

namespace Azure { namespace Storage { namespace Test {

  class ArrowListBlobsTest : public testing::Test {
  protected:
    nanoarrow::UniqueSchema m_schema;
    nanoarrow::UniqueArray m_array;
    nanoarrow::UniqueArrayView m_view;
    std::vector<uint8_t> m_body;

    void SetUp() override
    {
      ArrowSchemaInit(m_schema.get());
      ASSERT_EQ(ArrowSchemaSetTypeStruct(m_schema.get(), 2), NANOARROW_OK);
      ASSERT_EQ(ArrowSchemaSetType(m_schema->children[0], NANOARROW_TYPE_STRING), NANOARROW_OK);
      ASSERT_EQ(ArrowSchemaSetName(m_schema->children[0], "Name"), NANOARROW_OK);
      auto metadata = m_schema->children[1];
      ASSERT_EQ(ArrowSchemaSetType(metadata, NANOARROW_TYPE_MAP), NANOARROW_OK);
      ASSERT_EQ(ArrowSchemaSetName(metadata, "Metadata"), NANOARROW_OK);
      ASSERT_EQ(
          ArrowSchemaSetType(metadata->children[0]->children[0], NANOARROW_TYPE_STRING),
          NANOARROW_OK);
      ASSERT_EQ(
          ArrowSchemaSetType(metadata->children[0]->children[1], NANOARROW_TYPE_STRING),
          NANOARROW_OK);
    }

    void BuildArray()
    {
      ASSERT_EQ(ArrowArrayInitFromSchema(m_array.get(), m_schema.get(), nullptr), NANOARROW_OK);
      ASSERT_EQ(ArrowArrayStartAppending(m_array.get()), NANOARROW_OK);
      for (int i = 0; i < 3; ++i)
      {
        ASSERT_EQ(
            ArrowArrayAppendString(m_array->children[0], ArrowCharView("blob")), NANOARROW_OK);
        auto metadata = m_array->children[1];
        auto entries = metadata->children[0];
        ASSERT_EQ(ArrowArrayAppendString(entries->children[0], ArrowCharView("key")), NANOARROW_OK);
        ASSERT_EQ(
            ArrowArrayAppendString(entries->children[1], ArrowCharView("value")), NANOARROW_OK);
        ASSERT_EQ(ArrowArrayFinishElement(entries), NANOARROW_OK);
        ASSERT_EQ(ArrowArrayFinishElement(metadata), NANOARROW_OK);
        ASSERT_EQ(ArrowArrayFinishElement(m_array.get()), NANOARROW_OK);
      }
      ASSERT_EQ(ArrowArrayFinishBuildingDefault(m_array.get(), nullptr), NANOARROW_OK);
      ASSERT_EQ(ArrowArrayViewInitFromSchema(m_view.get(), m_schema.get(), nullptr), NANOARROW_OK);
      ASSERT_EQ(ArrowArrayViewSetArray(m_view.get(), m_array.get(), nullptr), NANOARROW_OK);
    }

    void Serialize(Blobs::Models::_detail::ListBlobsResult& result)
    {
      nanoarrow::UniqueBuffer buffer;
      nanoarrow::ipc::UniqueOutputStream output;
      nanoarrow::ipc::UniqueWriter writer;
      ASSERT_EQ(ArrowIpcOutputStreamInitBuffer(output.get(), buffer.get()), NANOARROW_OK);
      ASSERT_EQ(ArrowIpcWriterInit(writer.get(), output.get()), NANOARROW_OK);
      ASSERT_EQ(ArrowIpcWriterWriteSchema(writer.get(), m_schema.get(), nullptr), NANOARROW_OK);
      if (m_view->storage_type != NANOARROW_TYPE_UNINITIALIZED)
      {
        ASSERT_EQ(ArrowIpcWriterWriteArrayView(writer.get(), m_view.get(), nullptr), NANOARROW_OK);
      }
      ASSERT_EQ(ArrowIpcWriterWriteArrayView(writer.get(), nullptr, nullptr), NANOARROW_OK);
      m_body.assign(buffer->data, buffer->data + buffer->size_bytes);
      result.ContentType = "application/vnd.apache.arrow.stream";
      result.BodyStream = std::make_unique<Core::IO::MemoryBodyStream>(m_body);
    }
  };

  TEST_F(ArrowListBlobsTest, ParsesValidStringsMapsAndContinuation)
  {
    nanoarrow::UniqueBuffer metadata;
    ASSERT_EQ(ArrowMetadataBuilderInit(metadata.get(), nullptr), NANOARROW_OK);
    ASSERT_EQ(
        ArrowMetadataBuilderAppend(
            metadata.get(), ArrowCharView("NextMarker"), ArrowCharView("next-page")),
        NANOARROW_OK);
    ASSERT_EQ(
        ArrowSchemaSetMetadata(m_schema.get(), reinterpret_cast<const char*>(metadata->data)),
        NANOARROW_OK);
    ASSERT_NO_FATAL_FAILURE(BuildArray());
    Blobs::Models::_detail::ListBlobsResult result;
    ASSERT_NO_FATAL_FAILURE(Serialize(result));
    Blobs::_detail::ParseListBlobsResult(result);
    ASSERT_EQ(result.Items.size(), 3U);
    ASSERT_TRUE(result.ContinuationToken.HasValue());
    EXPECT_EQ(result.ContinuationToken.Value(), "next-page");
    for (const auto& item : result.Items)
    {
      EXPECT_EQ(item.Name.Content, "blob");
      EXPECT_EQ(item.Details.Metadata.at("key"), "value");
    }
  }

  TEST_F(ArrowListBlobsTest, DoesNotAllocateFromRecordCountMetadata)
  {
    nanoarrow::UniqueBuffer metadata;
    ASSERT_EQ(ArrowMetadataBuilderInit(metadata.get(), nullptr), NANOARROW_OK);
    ASSERT_EQ(
        ArrowMetadataBuilderAppend(
            metadata.get(),
            ArrowCharView("NumberOfRecords"),
            ArrowCharView("18446744073709551615")),
        NANOARROW_OK);
    ASSERT_EQ(
        ArrowSchemaSetMetadata(m_schema.get(), reinterpret_cast<const char*>(metadata->data)),
        NANOARROW_OK);
    Blobs::Models::_detail::ListBlobsResult result;
    ASSERT_NO_FATAL_FAILURE(Serialize(result));
    EXPECT_NO_THROW(Blobs::_detail::ParseListBlobsResult(result));
    EXPECT_TRUE(result.Items.empty());
    EXPECT_EQ(result.Items.capacity(), 0U);
  }

  TEST_F(ArrowListBlobsTest, RejectsUnnamedColumns)
  {
    ASSERT_EQ(ArrowSchemaSetName(m_schema->children[0], ""), NANOARROW_OK);
    Blobs::Models::_detail::ListBlobsResult result;
    ASSERT_NO_FATAL_FAILURE(Serialize(result));
    EXPECT_THROW(Blobs::_detail::ParseListBlobsResult(result), StorageException);
  }

  TEST_F(ArrowListBlobsTest, RejectsNonStringMapChildren)
  {
    for (int child = 0; child < 2; ++child)
    {
      SCOPED_TRACE(child);
      auto field = m_schema->children[1]->children[0]->children[child];
      ASSERT_EQ(ArrowSchemaSetType(field, NANOARROW_TYPE_INT64), NANOARROW_OK);
      Blobs::Models::_detail::ListBlobsResult result;
      ASSERT_NO_FATAL_FAILURE(Serialize(result));
      EXPECT_THROW(Blobs::_detail::ParseListBlobsResult(result), StorageException);
      ASSERT_EQ(ArrowSchemaSetType(field, NANOARROW_TYPE_STRING), NANOARROW_OK);
    }
  }

  TEST_F(ArrowListBlobsTest, RequiresStringNameColumn)
  {
    ASSERT_EQ(ArrowSchemaSetName(m_schema->children[0], "Unknown"), NANOARROW_OK);
    ASSERT_NO_FATAL_FAILURE(BuildArray());
    Blobs::Models::_detail::ListBlobsResult missingName;
    ASSERT_NO_FATAL_FAILURE(Serialize(missingName));
    EXPECT_THROW(Blobs::_detail::ParseListBlobsResult(missingName), StorageException);

    ASSERT_EQ(ArrowSchemaSetName(m_schema->children[0], "Name"), NANOARROW_OK);
    ASSERT_EQ(ArrowSchemaSetType(m_schema->children[0], NANOARROW_TYPE_INT64), NANOARROW_OK);
    m_view.reset();
    Blobs::Models::_detail::ListBlobsResult invalidNameType;
    ASSERT_NO_FATAL_FAILURE(Serialize(invalidNameType));
    EXPECT_THROW(Blobs::_detail::ParseListBlobsResult(invalidNameType), StorageException);
  }

  TEST_F(ArrowListBlobsTest, RejectsInvalidRecordCounts)
  {
    ASSERT_NO_FATAL_FAILURE(BuildArray());
    for (const int64_t length : {int64_t(-1), (std::numeric_limits<int64_t>::max)()})
    {
      SCOPED_TRACE(length);
      m_view->length = length;
      Blobs::Models::_detail::ListBlobsResult result;
      ASSERT_NO_FATAL_FAILURE(Serialize(result));
      EXPECT_THROW(Blobs::_detail::ParseListBlobsResult(result), StorageException);
      EXPECT_TRUE(result.Items.empty());
    }
  }

  TEST_F(ArrowListBlobsTest, AcceptsNullMapColumns)
  {
    ASSERT_NO_FATAL_FAILURE(BuildArray());
    auto metadata = m_view->children[1];
    const uint8_t validity = 0x05;
    metadata->buffer_views[0].data.as_uint8 = &validity;
    metadata->buffer_views[0].size_bytes = 1;
    metadata->null_count = 1;
    Blobs::Models::_detail::ListBlobsResult result;
    ASSERT_NO_FATAL_FAILURE(Serialize(result));
    EXPECT_NO_THROW(Blobs::_detail::ParseListBlobsResult(result));
    ASSERT_EQ(result.Items.size(), 3U);
    EXPECT_EQ(result.Items[0].Details.Metadata.at("key"), "value");
    EXPECT_TRUE(result.Items[1].Details.Metadata.empty());
    EXPECT_EQ(result.Items[2].Details.Metadata.at("key"), "value");
  }

  TEST_F(ArrowListBlobsTest, RejectsInvalidStringOffsets)
  {
    ASSERT_NO_FATAL_FAILURE(BuildArray());
    // Keep the first/last offsets valid so default validation cannot detect the bad middle offset.
    auto offsets = reinterpret_cast<int32_t*>(ArrowArrayBuffer(m_array->children[0], 1)->data);
    for (const auto offset : {9, 13, -1})
    {
      SCOPED_TRACE(offset);
      offsets[1] = offset;
      offsets[2] = 8;
      Blobs::Models::_detail::ListBlobsResult result;
      ASSERT_NO_FATAL_FAILURE(Serialize(result));
      EXPECT_THROW(Blobs::_detail::ParseListBlobsResult(result), StorageException);
    }
  }

  TEST_F(ArrowListBlobsTest, RejectsInvalidMapOffsets)
  {
    ASSERT_NO_FATAL_FAILURE(BuildArray());
    auto offsets = reinterpret_cast<int32_t*>(ArrowArrayBuffer(m_array->children[1], 1)->data);
    for (const auto offset : {2, 4, -1})
    {
      SCOPED_TRACE(offset);
      offsets[1] = offset;
      offsets[2] = 1;
      Blobs::Models::_detail::ListBlobsResult result;
      ASSERT_NO_FATAL_FAILURE(Serialize(result));
      EXPECT_THROW(Blobs::_detail::ParseListBlobsResult(result), StorageException);
    }
  }

  TEST_F(ArrowListBlobsTest, RejectsNullMapEntries)
  {
    ASSERT_NO_FATAL_FAILURE(BuildArray());
    for (int child = -1; child < 2; ++child)
    {
      auto entries = m_view->children[1]->children[0];
      auto field = child < 0 ? entries : entries->children[child];
      const uint8_t validity = 0x05;
      field->buffer_views[0].data.as_uint8 = &validity;
      field->buffer_views[0].size_bytes = 1;
      field->null_count = 1;
      Blobs::Models::_detail::ListBlobsResult result;
      ASSERT_NO_FATAL_FAILURE(Serialize(result));
      EXPECT_THROW(Blobs::_detail::ParseListBlobsResult(result), StorageException);
      field->buffer_views[0].data.as_uint8 = nullptr;
      field->buffer_views[0].size_bytes = 0;
      field->null_count = 0;
    }
  }

}}} // namespace Azure::Storage::Test
