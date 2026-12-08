// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.

#include <azure/core/platform.hpp>
#include <azure/storage/common/internal/xml_wrapper.hpp>

#include <gtest/gtest.h>

namespace Azure { namespace Storage { namespace Test {

  TEST(XmlReaderTest, ReadsLongRunsOfIgnoredNodes)
  {
    std::string xml = "<root>";
#if defined(AZ_PLATFORM_WINDOWS)
    for (size_t i = 0; i < 100000; ++i)
    {
      xml += "<!--ignored-->";
    }
#else
    xml += " \n";
#endif
    xml += "<empty/><value attr=\"attribute\">text</value></root>";

    _internal::XmlReader reader(xml.data(), xml.size());
    EXPECT_EQ(reader.Read().Name, "root");
    EXPECT_EQ(reader.Read().Name, "empty");
    EXPECT_EQ(reader.Read().Type, _internal::XmlNodeType::EndTag);
    EXPECT_EQ(reader.Read().Name, "value");
    const auto attribute = reader.Read();
    EXPECT_EQ(attribute.Type, _internal::XmlNodeType::Attribute);
    EXPECT_EQ(attribute.Name, "attr");
    EXPECT_EQ(attribute.Value, "attribute");
    EXPECT_EQ(reader.Read().Value, "text");
    EXPECT_EQ(reader.Read().Type, _internal::XmlNodeType::EndTag);
    EXPECT_EQ(reader.Read().Type, _internal::XmlNodeType::EndTag);
    EXPECT_EQ(reader.Read().Type, _internal::XmlNodeType::End);
  }

}}} // namespace Azure::Storage::Test
