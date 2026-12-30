// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.

#include "test_base.hpp"

#include <azure/storage/common/account_sas_builder.hpp>
#include <azure/storage/common/storage_credential.hpp>

namespace Azure { namespace Storage { namespace Test {

  TEST(StorageCredentialTest, DefaultHostCorrect)
  {
    EXPECT_EQ(
        Azure::Storage::_internal::ParseConnectionString(
            "DefaultEndpointsProtocol=https;AccountName=testaccount;AccountKey=testkey")
            .BlobServiceUrl.GetHost(),
        "testaccount.blob.core.windows.net");

    EXPECT_EQ(
        Azure::Storage::_internal::ParseConnectionString(
            "DefaultEndpointsProtocol=https;AccountName=testaccount;AccountKey=testkey;"
            "EndpointSuffix=core.windows.net")
            .BlobServiceUrl.GetHost(),
        "testaccount.blob.core.windows.net");
  }

  TEST(AccountSasBuilderTest, NewlineInFieldsThrows)
  {
    const std::string accountKey = "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=";
    const StorageSharedKeyCredential validCredential("account", accountKey);

    Sas::AccountSasBuilder builder;
    builder.Protocol = Sas::SasProtocol::HttpsOnly;
    builder.ExpiresOn = Azure::DateTime(2026, 1, 1, 11, 0, 0);
    builder.Services = Sas::AccountSasServices::Blobs;
    builder.ResourceTypes = Sas::AccountSasResource::All;
    builder.SetPermissions(Sas::AccountSasPermissions::Read);
    EXPECT_NO_THROW(builder.GenerateSasToken(validCredential));

    const StorageSharedKeyCredential badCredential("account\n", accountKey);
    EXPECT_THROW(builder.GenerateSasToken(badCredential), std::invalid_argument);
    EXPECT_THROW(builder.GenerateSasStringToSign(badCredential), std::invalid_argument);

    builder.EncryptionScope = "scope\n";
    EXPECT_THROW(builder.GenerateSasToken(validCredential), std::invalid_argument);
    EXPECT_THROW(builder.GenerateSasStringToSign(validCredential), std::invalid_argument);
  }

}}} // namespace Azure::Storage::Test
