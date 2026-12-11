// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.

#include "avro_parser.hpp"

#include <azure/core/azure_assert.hpp>
#include <azure/core/internal/json/json.hpp>

#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace Azure { namespace Storage { namespace Blobs { namespace _detail {

  namespace {
    size_t ToSizeT(int64_t value, const char* what)
    {
      if (value < 0)
      {
        throw std::runtime_error(std::string("Invalid negative ") + what + " in Avro stream.");
      }
      if (static_cast<uint64_t>(value)
          > static_cast<uint64_t>((std::numeric_limits<size_t>::max)()))
      {
        throw std::runtime_error(std::string("Avro ") + what + " exceeds maximum size.");
      }
      return static_cast<size_t>(value);
    }

    size_t RemainingBytes(const AvroStreamReader::ReaderPos& data)
    {
      if (data.BufferPtr == nullptr)
      {
        throw std::runtime_error("Invalid Avro reader position.");
      }
      const size_t effectiveEnd = (std::min)(data.BufferPtr->size(), data.EndOffset);
      if (data.Offset > effectiveEnd)
      {
        throw std::runtime_error("Unexpected EOF of Avro stream.");
      }
      return effectiveEnd - data.Offset;
    }

    void AdvancePos(AvroStreamReader::ReaderPos& data, size_t n)
    {
      if (n > RemainingBytes(data))
      {
        throw std::runtime_error("Unexpected EOF of Avro stream.");
      }
      data.Offset += n;
    }

    int64_t DecodeZigZag(uint64_t r)
    {
      return static_cast<int64_t>((r >> 1) ^ (0ULL - (r & 1ULL)));
    }

    int64_t parseInt(AvroStreamReader::ReaderPos& data)
    {
      uint64_t r = 0;
      int nb = 0;
      while (true)
      {
        if (RemainingBytes(data) < 1)
        {
          throw std::runtime_error("Unexpected EOF of Avro stream.");
        }
        uint8_t c = (*data.BufferPtr)[data.Offset++];
        if (nb == 9)
        {
          if (c > 1)
          {
            throw std::runtime_error("Invalid Avro varint.");
          }
          r |= static_cast<uint64_t>(c) << 63;
          break;
        }
        r |= (static_cast<uint64_t>(c) & 0x7f) << (nb * 7);
        if (c & 0x80)
        {
          ++nb;
          continue;
        }
        break;
      }
      return DecodeZigZag(r);
    }

    AvroSchema ParseSchemaFromJsonString(const std::string& jsonSchema)
    {
      const static std::map<std::string, AvroSchema> BuiltinNameSchemaMap = {
          {"string", AvroSchema::StringSchema},
          {"bytes", AvroSchema::BytesSchema},
          {"int", AvroSchema::IntSchema},
          {"long", AvroSchema::LongSchema},
          {"float", AvroSchema::FloatSchema},
          {"double", AvroSchema::DoubleSchema},
          {"boolean", AvroSchema::BoolSchema},
          {"null", AvroSchema::NullSchema},
      };
      std::map<std::string, AvroSchema> nameSchemaMap = BuiltinNameSchemaMap;
      constexpr size_t MaxSchemaDepth = 64;

      std::function<AvroSchema(const Core::Json::_internal::json& obj, size_t depth)>
          parseSchemaFromJsonObject;
      parseSchemaFromJsonObject
          = [&](const Core::Json::_internal::json& obj, size_t depth) -> AvroSchema {
        if (depth > MaxSchemaDepth)
        {
          throw std::runtime_error("Avro schema nesting depth exceeded.");
        }
        if (obj.is_string())
        {
          auto typeName = obj.get<std::string>();
          auto it = nameSchemaMap.find(typeName);
          if (it == nameSchemaMap.end())
          {
            throw std::runtime_error("Unrecognized type " + typeName + " in Avro schema.");
          }
          return it->second;
        }
        else if (obj.is_array())
        {
          std::vector<AvroSchema> unionSchemas;
          for (const auto& s : obj)
          {
            unionSchemas.push_back(parseSchemaFromJsonObject(s, depth + 1));
          }
          return AvroSchema::UnionSchema(std::move(unionSchemas));
        }
        else if (obj.is_object())
        {
          if (obj.count("namespace") != 0)
          {
            throw std::runtime_error("Namespace isn't supported yet in Avro schema.");
          }
          if (obj.count("aliases") != 0)
          {
            throw std::runtime_error("Alias isn't supported yet in Avro schema.");
          }
          auto typeName = obj["type"].get<std::string>();
          auto i = nameSchemaMap.find(typeName);
          if (i != nameSchemaMap.end())
          {
            return i->second;
          }
          if (typeName == "record")
          {
            std::vector<std::pair<std::string, AvroSchema>> fieldsSchema;
            for (const auto& field : obj["fields"])
            {
              fieldsSchema.push_back(
                  std::make_pair(
                      field["name"].get<std::string>(),
                      parseSchemaFromJsonObject(field["type"], depth + 1)));
            }

            const std::string recordName = obj["name"].get<std::string>();
            auto recordSchema = AvroSchema::RecordSchema(recordName, std::move(fieldsSchema));
            nameSchemaMap.insert(std::make_pair(recordName, recordSchema));
            return recordSchema;
          }
          else if (typeName == "enum")
          {
            throw std::runtime_error("Enum type isn't supported yet in Avro schema.");
          }
          else if (typeName == "array")
          {
            return AvroSchema::ArraySchema(parseSchemaFromJsonObject(obj["items"], depth + 1));
          }
          else if (typeName == "map")
          {
            const auto& valueSchema = obj.count("values") != 0 ? obj["values"] : obj["items"];
            return AvroSchema::MapSchema(parseSchemaFromJsonObject(valueSchema, depth + 1));
          }
          else if (typeName == "fixed")
          {
            const std::string fixedName = obj["name"].get<std::string>();
            auto fixedSchema = AvroSchema::FixedSchema(fixedName, obj["size"].get<int64_t>());
            nameSchemaMap.insert(std::make_pair(fixedName, fixedSchema));
            return fixedSchema;
          }
          else
          {
            throw std::runtime_error("Unrecognized type " + typeName + " in Avro schema.");
          }
        }
        throw std::runtime_error("Invalid Avro schema definition.");
      };

      auto jsonRoot = Core::Json::_internal::json::parse(jsonSchema.begin(), jsonSchema.end());
      return parseSchemaFromJsonObject(jsonRoot, 0);
    }
  } // namespace

  int64_t AvroStreamReader::ParseInt(const Core::Context& context)
  {
    uint64_t r = 0;
    int nb = 0;
    while (true)
    {
      if (m_hasReadLimit && m_pos.Offset >= m_readLimit)
      {
        throw std::runtime_error("Avro block exceeds declared size.");
      }
      Preload(1, context);
      uint8_t c = m_streambuffer[m_pos.Offset++];

      if (nb == 9)
      {
        if (c > 1)
        {
          throw std::runtime_error("Invalid Avro varint.");
        }
        r |= static_cast<uint64_t>(c) << 63;
        break;
      }
      r |= (static_cast<uint64_t>(c) & 0x7f) << (nb * 7);
      if (c & 0x80)
      {
        ++nb;
        continue;
      }
      break;
    }
    return DecodeZigZag(r);
  }

  void AvroStreamReader::Advance(size_t n, const Core::Context& context)
  {
    if (m_hasReadLimit && n > m_readLimit - m_pos.Offset)
    {
      throw std::runtime_error("Avro block exceeds declared size.");
    }
    Preload(n, context);
    m_pos.Offset += n;
  }

  size_t AvroStreamReader::Preload(size_t n, const Core::Context& context)
  {
    if (n > m_streambuffer.max_size() - m_pos.Offset)
    {
      throw std::runtime_error("Avro stream buffer size overflow.");
    }
    size_t oldAvailable = AvailableBytes();
    while (true)
    {
      size_t newAvailable = TryPreload(n, context);
      if (newAvailable >= n)
      {
        return newAvailable;
      }
      if (oldAvailable == newAvailable)
      {
        throw std::runtime_error("Unexpected EOF of Avro stream.");
      }
      oldAvailable = newAvailable;
    }
    AZURE_UNREACHABLE_CODE();
  }

  size_t AvroStreamReader::TryPreload(size_t n, const Core::Context& context)
  {
    size_t availableBytes = AvailableBytes();
    if (availableBytes >= n)
    {
      return availableBytes;
    }
    constexpr size_t MinRead = 4096;
    constexpr size_t MaxReadChunk = 4 * 1024 * 1024;
    size_t neededBytes = n - availableBytes;
    size_t tryReadSize = (std::min)((std::max)(neededBytes, MinRead), MaxReadChunk);
    size_t currSize = m_streambuffer.size();
    if (tryReadSize > m_streambuffer.max_size() - currSize)
    {
      throw std::runtime_error("Avro stream buffer size overflow.");
    }
    m_streambuffer.resize(currSize + tryReadSize);
    size_t actualReadSize = m_stream->Read(m_streambuffer.data() + currSize, tryReadSize, context);
    if (actualReadSize > tryReadSize)
    {
      m_streambuffer.resize(currSize);
      throw std::runtime_error("Invalid read size from Avro stream.");
    }
    m_streambuffer.resize(currSize + actualReadSize);
    return AvailableBytes();
  }

  void AvroStreamReader::Discard()
  {
    constexpr size_t MinimumReleaseMemory = 128 * 1024;
    if (m_pos.Offset < MinimumReleaseMemory)
    {
      return;
    }
    const size_t availableBytes = AvailableBytes();
    if (availableBytes > 0)
    {
      std::memmove(m_streambuffer.data(), m_streambuffer.data() + m_pos.Offset, availableBytes);
    }
    m_streambuffer.resize(availableBytes);
    m_pos.Offset = 0;
  }

  void AvroStreamReader::SetReadLimit(size_t maxBytes)
  {
    if (maxBytes > (std::numeric_limits<size_t>::max)() - m_pos.Offset)
    {
      throw std::runtime_error("Avro stream read limit overflow.");
    }
    m_hasReadLimit = true;
    m_readLimit = m_pos.Offset + maxBytes;
  }

  void AvroStreamReader::ClearReadLimit()
  {
    m_hasReadLimit = false;
    m_readLimit = 0;
  }

  const AvroSchema AvroSchema::StringSchema(AvroDatumType::String);
  const AvroSchema AvroSchema::BytesSchema(AvroDatumType::Bytes);
  const AvroSchema AvroSchema::IntSchema(AvroDatumType::Int);
  const AvroSchema AvroSchema::LongSchema(AvroDatumType::Long);
  const AvroSchema AvroSchema::FloatSchema(AvroDatumType::Float);
  const AvroSchema AvroSchema::DoubleSchema(AvroDatumType::Double);
  const AvroSchema AvroSchema::BoolSchema(AvroDatumType::Bool);
  const AvroSchema AvroSchema::NullSchema(AvroDatumType::Null);

  AvroSchema AvroSchema::RecordSchema(
      std::string name,
      const std::vector<std::pair<std::string, AvroSchema>>& fieldsSchema)
  {
    AvroSchema recordSchema(AvroDatumType::Record);
    recordSchema.m_name = std::move(name);
    recordSchema.m_status = std::make_shared<SharedStatus>();
    for (auto& i : fieldsSchema)
    {
      recordSchema.m_status->m_keys.push_back(i.first);
      recordSchema.m_status->m_schemas.push_back(i.second);
    }
    return recordSchema;
  }

  AvroSchema AvroSchema::ArraySchema(AvroSchema elementSchema)
  {
    AvroSchema arraySchema(AvroDatumType::Array);
    arraySchema.m_status = std::make_shared<SharedStatus>();
    arraySchema.m_status->m_schemas.push_back(std::move(elementSchema));
    return arraySchema;
  }

  AvroSchema AvroSchema::MapSchema(AvroSchema elementSchema)
  {
    AvroSchema mapSchema(AvroDatumType::Map);
    mapSchema.m_status = std::make_shared<SharedStatus>();
    mapSchema.m_status->m_schemas.push_back(std::move(elementSchema));
    return mapSchema;
  }

  AvroSchema AvroSchema::UnionSchema(std::vector<AvroSchema> schemas)
  {
    AvroSchema unionSchema(AvroDatumType::Union);
    unionSchema.m_status = std::make_shared<SharedStatus>();
    unionSchema.m_status->m_schemas = std::move(schemas);
    return unionSchema;
  }

  AvroSchema AvroSchema::FixedSchema(std::string name, int64_t size)
  {
    (void)ToSizeT(size, "fixed schema size");
    AvroSchema fixedSchema(AvroDatumType::Fixed);
    fixedSchema.m_name = std::move(name);
    fixedSchema.m_status = std::make_shared<SharedStatus>();
    fixedSchema.m_status->m_size = size;
    return fixedSchema;
  }

  void AvroDatum::Fill(AvroStreamReader& reader, const Core::Context& context)
  {
    m_data = reader.m_pos;
    if (m_schema.Type() == AvroDatumType::String || m_schema.Type() == AvroDatumType::Bytes)
    {
      int64_t stringSize = reader.ParseInt(context);
      reader.Advance(ToSizeT(stringSize, "string/bytes length"), context);
    }
    else if (
        m_schema.Type() == AvroDatumType::Int || m_schema.Type() == AvroDatumType::Long
        || m_schema.Type() == AvroDatumType::Enum)
    {
      reader.ParseInt(context);
    }
    else if (m_schema.Type() == AvroDatumType::Float)
    {
      reader.Advance(4, context);
    }
    else if (m_schema.Type() == AvroDatumType::Double)
    {
      reader.Advance(8, context);
    }
    else if (m_schema.Type() == AvroDatumType::Bool)
    {
      reader.Advance(1, context);
    }
    else if (m_schema.Type() == AvroDatumType::Null)
    {
      reader.Advance(0, context);
    }
    else if (m_schema.Type() == AvroDatumType::Record)
    {
      for (const auto& s : m_schema.FieldSchemas())
      {
        AvroDatum(s).Fill(reader, context);
      }
    }
    else if (m_schema.Type() == AvroDatumType::Array)
    {
      while (true)
      {
        int64_t numElementsInBlock = reader.ParseInt(context);
        if (numElementsInBlock == 0)
        {
          break;
        }
        else if (numElementsInBlock < 0)
        {
          if (numElementsInBlock == (std::numeric_limits<int64_t>::min)())
          {
            throw std::runtime_error("Invalid Avro array block count.");
          }
          int64_t blockSize = reader.ParseInt(context);
          reader.Advance(ToSizeT(blockSize, "array block size"), context);
        }
        else
        {
          for (int64_t i = 0; i < numElementsInBlock; ++i)
          {
            AvroDatum(m_schema.ItemSchema()).Fill(reader, context);
          }
        }
      }
    }
    else if (m_schema.Type() == AvroDatumType::Map)
    {
      while (true)
      {
        int64_t numElementsInBlock = reader.ParseInt(context);
        if (numElementsInBlock == 0)
        {
          break;
        }
        else if (numElementsInBlock < 0)
        {
          if (numElementsInBlock == (std::numeric_limits<int64_t>::min)())
          {
            throw std::runtime_error("Invalid Avro map block count.");
          }
          int64_t blockSize = reader.ParseInt(context);
          reader.Advance(ToSizeT(blockSize, "map block size"), context);
        }
        else
        {
          for (int64_t i = 0; i < numElementsInBlock; ++i)
          {
            AvroDatum(AvroSchema::StringSchema).Fill(reader, context);
            AvroDatum(m_schema.ItemSchema()).Fill(reader, context);
          }
        }
      }
    }
    else if (m_schema.Type() == AvroDatumType::Union)
    {
      int64_t i = reader.ParseInt(context);
      const auto& schemas = m_schema.FieldSchemas();
      if (i < 0 || static_cast<uint64_t>(i) >= schemas.size())
      {
        throw std::runtime_error("Invalid Avro union index.");
      }
      AvroDatum(schemas[static_cast<size_t>(i)]).Fill(reader, context);
    }
    else if (m_schema.Type() == AvroDatumType::Fixed)
    {
      reader.Advance(m_schema.Size(), context);
    }
    else
    {
      AZURE_UNREACHABLE_CODE();
    }
    m_data.EndOffset = reader.m_pos.Offset;
  }

  void AvroDatum::Fill(AvroStreamReader::ReaderPos& data)
  {
    m_data = data;
    if (m_schema.Type() == AvroDatumType::String || m_schema.Type() == AvroDatumType::Bytes)
    {
      int64_t stringSize = parseInt(data);
      AdvancePos(data, ToSizeT(stringSize, "string/bytes length"));
    }
    else if (
        m_schema.Type() == AvroDatumType::Int || m_schema.Type() == AvroDatumType::Long
        || m_schema.Type() == AvroDatumType::Enum)
    {
      parseInt(data);
    }
    else if (m_schema.Type() == AvroDatumType::Float)
    {
      AdvancePos(data, 4);
    }
    else if (m_schema.Type() == AvroDatumType::Double)
    {
      AdvancePos(data, 8);
    }
    else if (m_schema.Type() == AvroDatumType::Bool)
    {
      AdvancePos(data, 1);
    }
    else if (m_schema.Type() == AvroDatumType::Null)
    {
      AdvancePos(data, 0);
    }
    else if (m_schema.Type() == AvroDatumType::Record)
    {
      for (const auto& s : m_schema.FieldSchemas())
      {
        AvroDatum(s).Fill(data);
      }
    }
    else if (m_schema.Type() == AvroDatumType::Array)
    {
      while (true)
      {
        int64_t numElementsInBlock = parseInt(data);
        if (numElementsInBlock == 0)
        {
          break;
        }
        else if (numElementsInBlock < 0)
        {
          if (numElementsInBlock == (std::numeric_limits<int64_t>::min)())
          {
            throw std::runtime_error("Invalid Avro array block count.");
          }
          int64_t blockSize = parseInt(data);
          AdvancePos(data, ToSizeT(blockSize, "array block size"));
        }
        else
        {
          for (int64_t i = 0; i < numElementsInBlock; ++i)
          {
            AvroDatum(m_schema.ItemSchema()).Fill(data);
          }
        }
      }
    }
    else if (m_schema.Type() == AvroDatumType::Map)
    {
      while (true)
      {
        int64_t numElementsInBlock = parseInt(data);
        if (numElementsInBlock == 0)
        {
          break;
        }
        else if (numElementsInBlock < 0)
        {
          if (numElementsInBlock == (std::numeric_limits<int64_t>::min)())
          {
            throw std::runtime_error("Invalid Avro map block count.");
          }
          int64_t blockSize = parseInt(data);
          AdvancePos(data, ToSizeT(blockSize, "map block size"));
        }
        else
        {
          for (int64_t i = 0; i < numElementsInBlock; ++i)
          {
            AvroDatum(AvroSchema::StringSchema).Fill(data);
            AvroDatum(m_schema.ItemSchema()).Fill(data);
          }
        }
      }
    }
    else if (m_schema.Type() == AvroDatumType::Union)
    {
      int64_t i = parseInt(data);
      const auto& schemas = m_schema.FieldSchemas();
      if (i < 0 || static_cast<uint64_t>(i) >= schemas.size())
      {
        throw std::runtime_error("Invalid Avro union index.");
      }
      AvroDatum(schemas[static_cast<size_t>(i)]).Fill(data);
    }
    else if (m_schema.Type() == AvroDatumType::Fixed)
    {
      AdvancePos(data, m_schema.Size());
    }
    else
    {
      AZURE_UNREACHABLE_CODE();
    }
    m_data.EndOffset = data.Offset;
  }

  template <> AvroDatum::StringView AvroDatum::Value() const
  {
    auto data = m_data;
    if (m_schema.Type() == AvroDatumType::String || m_schema.Type() == AvroDatumType::Bytes)
    {
      const int64_t length = parseInt(data);
      const size_t byteLength = ToSizeT(length, "string/bytes length");
      if (byteLength > RemainingBytes(data))
      {
        throw std::runtime_error("Unexpected EOF of Avro stream.");
      }
      const uint8_t* start = data.BufferPtr->data() + data.Offset;
      StringView ret{start, byteLength};
      data.Offset += byteLength;
      return ret;
    }
    if (m_schema.Type() == AvroDatumType::Fixed)
    {
      const size_t fixedSize = m_schema.Size();
      if (fixedSize > RemainingBytes(data))
      {
        throw std::runtime_error("Unexpected EOF of Avro stream.");
      }
      const uint8_t* start = data.BufferPtr->data() + data.Offset;
      StringView ret{start, fixedSize};
      data.Offset += fixedSize;
      return ret;
    }
    throw std::runtime_error("Unexpected Avro datum type.");
  }

  template <> std::string AvroDatum::Value() const
  {
    auto stringView = Value<StringView>();
    return std::string(stringView.Data, stringView.Data + stringView.Length);
  }

  template <> std::vector<uint8_t> AvroDatum::Value() const
  {
    auto stringView = Value<StringView>();
    return std::vector<uint8_t>(stringView.Data, stringView.Data + stringView.Length);
  }

  template <> int64_t AvroDatum::Value() const
  {
    if (m_schema.Type() != AvroDatumType::Int && m_schema.Type() != AvroDatumType::Long
        && m_schema.Type() != AvroDatumType::Enum)
    {
      throw std::runtime_error("Unexpected Avro datum type.");
    }
    auto data = m_data;
    return parseInt(data);
  }

  template <> int32_t AvroDatum::Value() const { return static_cast<int32_t>(Value<int64_t>()); }

  template <> bool AvroDatum::Value() const
  {
    if (m_schema.Type() != AvroDatumType::Bool)
    {
      throw std::runtime_error("Unexpected Avro datum type.");
    }
    auto data = m_data;
    if (RemainingBytes(data) < 1)
    {
      throw std::runtime_error("Unexpected EOF of Avro stream.");
    }
    return (*data.BufferPtr)[data.Offset] != 0;
  }

  template <> std::nullptr_t AvroDatum::Value() const { return nullptr; }

  template <> AvroRecord AvroDatum::Value() const
  {
    if (m_schema.Type() != AvroDatumType::Record)
    {
      throw std::runtime_error("Unexpected Avro datum type.");
    }
    auto data = m_data;

    AvroRecord r;
    r.m_keys = &m_schema.FieldNames();
    for (const auto& schema : m_schema.FieldSchemas())
    {
      auto datum = AvroDatum(schema);
      datum.Fill(data);
      r.m_values.push_back(std::move(datum));
    }

    return r;
  }

  template <> AvroMap AvroDatum::Value() const
  {
    if (m_schema.Type() != AvroDatumType::Map)
    {
      throw std::runtime_error("Unexpected Avro datum type.");
    }
    auto data = m_data;

    AvroMap m;
    while (true)
    {
      int64_t numElementsInBlock = parseInt(data);
      if (numElementsInBlock == 0)
      {
        break;
      }
      bool hasBlockSize = false;
      size_t blockEndOffset = 0;
      if (numElementsInBlock < 0)
      {
        if (numElementsInBlock == (std::numeric_limits<int64_t>::min)())
        {
          throw std::runtime_error("Invalid Avro map block count.");
        }
        numElementsInBlock = -numElementsInBlock;
        const size_t blockSize = ToSizeT(parseInt(data), "map block size");
        if (blockSize > RemainingBytes(data))
        {
          throw std::runtime_error("Unexpected EOF of Avro stream.");
        }
        hasBlockSize = true;
        blockEndOffset = data.Offset + blockSize;
      }
      for (int64_t i = 0; i < numElementsInBlock; ++i)
      {
        auto keyDatum = AvroDatum(AvroSchema::StringSchema);
        keyDatum.Fill(data);
        auto valueDatum = AvroDatum(m_schema.ItemSchema());
        valueDatum.Fill(data);
        if (hasBlockSize && data.Offset > blockEndOffset)
        {
          throw std::runtime_error("Avro map block exceeds declared size.");
        }
        m[keyDatum.Value<std::string>()] = valueDatum;
      }
      if (hasBlockSize && data.Offset != blockEndOffset)
      {
        throw std::runtime_error("Avro map block size mismatch.");
      }
    }
    return m;
  }

  template <> AvroDatum AvroDatum::Value() const
  {
    auto data = m_data;
    if (m_schema.Type() == AvroDatumType::Union)
    {
      int64_t i = parseInt(data);
      const auto& schemas = m_schema.FieldSchemas();
      if (i < 0 || static_cast<uint64_t>(i) >= schemas.size())
      {
        throw std::runtime_error("Invalid Avro union index.");
      }
      auto datum = AvroDatum(schemas[static_cast<size_t>(i)]);
      datum.Fill(data);
      return datum;
    }
    throw std::runtime_error("Unexpected Avro datum type.");
  }

  AvroObjectContainerReader::AvroObjectContainerReader(Core::IO::BodyStream& stream)
      : m_reader(std::make_unique<AvroStreamReader>(stream))
  {
  }

  AvroDatum AvroObjectContainerReader::NextImpl(
      const AvroSchema* schema,
      const Core::Context& context)
  {
    AZURE_ASSERT_FALSE(m_eof);
    static const auto SyncMarkerSchema = AvroSchema::FixedSchema("Sync", 16);
    if (!schema)
    {
      static AvroSchema FileHeaderSchema = []() {
        std::vector<std::pair<std::string, AvroSchema>> fieldsSchema;
        fieldsSchema.push_back(std::make_pair("magic", AvroSchema::FixedSchema("Magic", 4)));
        fieldsSchema.push_back(
            std::make_pair("meta", AvroSchema::MapSchema(AvroSchema::BytesSchema)));
        fieldsSchema.push_back(std::make_pair("sync", SyncMarkerSchema));
        return AvroSchema::RecordSchema("org.apache.avro.file.Header", std::move(fieldsSchema));
      }();
      auto fileHeaderDatum = AvroDatum(FileHeaderSchema);
      fileHeaderDatum.Fill(*m_reader, context);
      auto fileHeader = fileHeaderDatum.Value<AvroRecord>();
      if (fileHeader.Field("magic").Value<std::string>() != "Obj\01")
      {
        throw std::runtime_error("Invalid Avro object container magic.");
      }
      AvroMap meta = fileHeader.Field("meta").Value<AvroMap>();
      auto schemaIt = meta.find("avro.schema");
      if (schemaIt == meta.end())
      {
        throw std::runtime_error("Missing avro.schema in Avro object container header.");
      }
      std::string objectSchemaJson = schemaIt->second.Value<std::string>();
      std::string codec = "null";
      if (meta.count("avro.codec") != 0)
      {
        codec = meta["avro.codec"].Value<std::string>();
      }
      if (codec != "null")
      {
        throw std::runtime_error("Unsupported Avro codec: " + codec);
      }
      m_syncMarker = fileHeader.Field("sync").Value<std::string>();
      m_objectSchema = std::make_unique<AvroSchema>(ParseSchemaFromJsonString(objectSchemaJson));
      schema = m_objectSchema.get();
    }

    if (m_remainingObjectInCurrentBlock == 0)
    {
      m_reader->ClearReadLimit();
      m_reader->Discard();
      m_remainingObjectInCurrentBlock = m_reader->ParseInt(context);
      if (m_remainingObjectInCurrentBlock <= 0)
      {
        throw std::runtime_error("Invalid Avro block object count.");
      }
      const size_t objectsSize = ToSizeT(m_reader->ParseInt(context), "block size");
      m_reader->Preload(objectsSize, context);
      m_currentBlockEndOffset = m_reader->Offset() + objectsSize;
      m_reader->SetReadLimit(objectsSize);
    }

    auto objectDatum = AvroDatum(*m_objectSchema);
    objectDatum.Fill(*m_reader, context);
    if (--m_remainingObjectInCurrentBlock == 0)
    {
      m_reader->ClearReadLimit();
      if (m_reader->Offset() != m_currentBlockEndOffset)
      {
        throw std::runtime_error("Avro block size mismatch.");
      }
      auto markerDatum = AvroDatum(SyncMarkerSchema);
      markerDatum.Fill(*m_reader, context);
      auto marker = markerDatum.Value<std::string>();
      if (marker != m_syncMarker)
      {
        throw std::runtime_error("Sync marker doesn't match.");
      }
      m_eof = m_reader->TryPreload(1, context) == 0;
    }
    return objectDatum;
  }

  size_t AvroStreamParser::OnRead(
      uint8_t* buffer,
      size_t count,
      Azure::Core::Context const& context)
  {
    if (count == 0)
    {
      return 0;
    }
    if (m_parserBuffer.Length != 0)
    {
      size_t bytesToCopy = (std::min)(m_parserBuffer.Length, count);
      std::memcpy(buffer, m_parserBuffer.Data, bytesToCopy);
      m_parserBuffer.Data += bytesToCopy;
      m_parserBuffer.Length -= bytesToCopy;
      return bytesToCopy;
    }
    while (!m_parser.End())
    {
      auto datum = m_parser.Next(context);
      if (datum.Schema().Type() == AvroDatumType::Union)
      {
        datum = datum.Value<AvroDatum>();
      }
      if (datum.Schema().Type() != AvroDatumType::Record)
      {
        continue;
      }
      if (datum.Schema().Name() == "com.microsoft.azure.storage.queryBlobContents.resultData")
      {
        auto record = datum.Value<AvroRecord>();
        auto dataDatum = record.Field("data");
        m_parserBuffer = dataDatum.Value<AvroDatum::StringView>();
        if (m_parserBuffer.Length != 0)
        {
          size_t bytesToCopy = (std::min)(m_parserBuffer.Length, count);
          std::memcpy(buffer, m_parserBuffer.Data, bytesToCopy);
          m_parserBuffer.Data += bytesToCopy;
          m_parserBuffer.Length -= bytesToCopy;
          return bytesToCopy;
        }
        continue;
      }
      if (datum.Schema().Name() == "com.microsoft.azure.storage.queryBlobContents.progress"
          && m_progressCallback)
      {
        auto record = datum.Value<AvroRecord>();
        auto bytesScanned = record.Field("bytesScanned").Value<int64_t>();
        auto totalBytes = record.Field("totalBytes").Value<int64_t>();
        m_progressCallback(bytesScanned, totalBytes);
      }
      if (datum.Schema().Name() == "com.microsoft.azure.storage.queryBlobContents.error"
          && m_errorCallback)
      {
        auto record = datum.Value<AvroRecord>();
        BlobQueryError e;
        e.Name = record.Field("name").Value<std::string>();
        e.Description = record.Field("description").Value<std::string>();
        e.IsFatal = record.Field("fatal").Value<bool>();
        e.Position = record.Field("position").Value<int64_t>();
        m_errorCallback(std::move(e));
      }
    }
    return 0;
  }
}}}} // namespace Azure::Storage::Blobs::_detail
