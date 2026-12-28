// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.

#include "azure/storage/files/shares/share_file_client.hpp"

#include "azure/storage/files/shares/share_constants.hpp"
#include "azure/storage/files/shares/share_responses.hpp"
#include "private/package_version.hpp"
#include "private/share_model_conversions.hpp"

#include <azure/core/credentials/credentials.hpp>
#include <azure/core/http/policies/policy.hpp>
#include <azure/core/internal/io/null_body_stream.hpp>
#include <azure/core/io/body_stream.hpp>
#include <azure/storage/common/crypt.hpp>
#include <azure/storage/common/internal/concurrent_transfer.hpp>
#include <azure/storage/common/internal/constants.hpp>
#include <azure/storage/common/internal/file_io.hpp>
#include <azure/storage/common/internal/reliable_stream.hpp>
#include <azure/storage/common/internal/shared_key_policy.hpp>
#include <azure/storage/common/internal/storage_pipeline.hpp>
#include <azure/storage/common/internal/structured_message_decoding_stream.hpp>
#include <azure/storage/common/internal/structured_message_encoding_stream.hpp>
#include <azure/storage/common/storage_common.hpp>
#include <azure/storage/common/storage_exception.hpp>

#include <future>

namespace Azure { namespace Storage { namespace Files { namespace Shares {

  constexpr static const int32_t DefaultListAllRangesPageSizeHint = 10000;

  std::string ShareFileClient::GetFileId() const { return m_fileId.ValueOr(std::string()); }

  ShareFileClient ShareFileClient::CreateFromConnectionString(
      const std::string& connectionString,
      const std::string& shareName,
      const std::string& fileName,
      const ShareClientOptions& options)
  {
    auto parsedConnectionString = _internal::ParseConnectionString(connectionString);
    auto fileUrl = std::move(parsedConnectionString.FileServiceUrl);
    fileUrl.AppendPath(_internal::UrlEncodePath(shareName));
    fileUrl.AppendPath(_internal::UrlEncodePath(fileName));

    if (parsedConnectionString.KeyCredential)
    {
      return ShareFileClient(
          fileUrl.GetAbsoluteUrl(), parsedConnectionString.KeyCredential, options);
    }
    else
    {
      return ShareFileClient(fileUrl.GetAbsoluteUrl(), options);
    }
  }

  ShareFileClient::ShareFileClient(
      Core::Url shareFileUrl,
      std::shared_ptr<Core::Http::_internal::HttpPipeline> pipeline,
      _detail::ShareClientConfiguration clientConfiguration)
      : m_shareFileUrl(std::move(shareFileUrl)),
        m_fileId(_detail::GetFileIdFromUrl(m_shareFileUrl)), m_pipeline(std::move(pipeline)),
        m_clientConfiguration(std::move(clientConfiguration))
  {
  }

  ShareFileClient::ShareFileClient(
      const std::string& shareFileUrl,
      std::shared_ptr<StorageSharedKeyCredential> credential,
      const ShareClientOptions& options)
      : m_shareFileUrl(shareFileUrl)
  {
    m_fileId = _detail::GetFileIdFromUrl(m_shareFileUrl);
    m_clientConfiguration.AllowTrailingDot = options.AllowTrailingDot;
    m_clientConfiguration.AllowSourceTrailingDot = options.AllowSourceTrailingDot;
    m_clientConfiguration.ShareTokenIntent = options.ShareTokenIntent;
    m_clientConfiguration.UploadValidationOptions = options.UploadValidationOptions;
    m_clientConfiguration.DownloadValidationOptions = options.DownloadValidationOptions;

    _internal::BuildStoragePipelineOptions pipelineOptions;
    pipelineOptions.PackageName = _internal::FileServicePackageName;
    pipelineOptions.PackageVersion = _detail::PackageVersion::ToString();
    pipelineOptions.PrimaryHost = m_shareFileUrl.GetHost();
    pipelineOptions.ApiVersion = options.ApiVersion;
    pipelineOptions.SharedKeyAuthPolicy = std::make_unique<_internal::SharedKeyPolicy>(credential);

    m_pipeline = std::make_shared<Azure::Core::Http::_internal::HttpPipeline>(
        _internal::BuildHttpPipelinePolicies(options, std::move(pipelineOptions)));
  }

  ShareFileClient::ShareFileClient(
      const std::string& shareFileUrl,
      std::shared_ptr<const Core::Credentials::TokenCredential> credential,
      const ShareClientOptions& options)
      : m_shareFileUrl(shareFileUrl)
  {
    m_fileId = _detail::GetFileIdFromUrl(m_shareFileUrl);
    m_clientConfiguration.AllowTrailingDot = options.AllowTrailingDot;
    m_clientConfiguration.AllowSourceTrailingDot = options.AllowSourceTrailingDot;
    m_clientConfiguration.ShareTokenIntent = options.ShareTokenIntent;
    m_clientConfiguration.UploadValidationOptions = options.UploadValidationOptions;
    m_clientConfiguration.DownloadValidationOptions = options.DownloadValidationOptions;

    _internal::BuildStoragePipelineOptions pipelineOptions;
    pipelineOptions.PackageName = _internal::FileServicePackageName;
    pipelineOptions.PackageVersion = _detail::PackageVersion::ToString();
    pipelineOptions.PrimaryHost = m_shareFileUrl.GetHost();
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

  ShareFileClient::ShareFileClient(
      const std::string& shareFileUrl,
      const ShareClientOptions& options)
      : m_shareFileUrl(shareFileUrl)
  {
    m_fileId = _detail::GetFileIdFromUrl(m_shareFileUrl);
    m_clientConfiguration.AllowTrailingDot = options.AllowTrailingDot;
    m_clientConfiguration.AllowSourceTrailingDot = options.AllowSourceTrailingDot;
    m_clientConfiguration.ShareTokenIntent = options.ShareTokenIntent;
    m_clientConfiguration.UploadValidationOptions = options.UploadValidationOptions;
    m_clientConfiguration.DownloadValidationOptions = options.DownloadValidationOptions;

    _internal::BuildStoragePipelineOptions pipelineOptions;
    pipelineOptions.PackageName = _internal::FileServicePackageName;
    pipelineOptions.PackageVersion = _detail::PackageVersion::ToString();
    pipelineOptions.PrimaryHost = m_shareFileUrl.GetHost();
    pipelineOptions.ApiVersion = options.ApiVersion;

    m_pipeline = std::make_shared<Azure::Core::Http::_internal::HttpPipeline>(
        _internal::BuildHttpPipelinePolicies(options, std::move(pipelineOptions)));
  }

  ShareFileClient ShareFileClient::WithShareSnapshot(const std::string& shareSnapshot) const
  {
    ShareFileClient newClient(*this);
    if (shareSnapshot.empty())
    {
      newClient.m_shareFileUrl.RemoveQueryParameter(_detail::ShareSnapshotQueryParameter);
    }
    else
    {
      newClient.m_shareFileUrl.AppendQueryParameter(
          _detail::ShareSnapshotQueryParameter, _internal::UrlEncodeQueryParameter(shareSnapshot));
    }
    return newClient;
  }

  Azure::Response<Models::CreateFileResult> ShareFileClient::Create(
      int64_t fileSize,
      const CreateFileOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "Create");
    _detail::FileClientCreateFileOptions protocolLayerOptions;
    protocolLayerOptions.Metadata = _detail::ToGeneratedMetadata(options.Metadata);
    protocolLayerOptions.XMsFileAttributes
        = _detail::ToNullableFileAttributes(options.SmbProperties.Attributes);

    if (options.SmbProperties.CreatedOn.HasValue())
    {
      protocolLayerOptions.XMsFileCreationTime = options.SmbProperties.CreatedOn.Value().ToString(
          Azure::DateTime::DateFormat::Rfc3339, DateTime::TimeFractionFormat::AllDigits);
    }
    if (options.SmbProperties.LastWrittenOn.HasValue())
    {
      protocolLayerOptions.XMsFileLastWriteTime
          = options.SmbProperties.LastWrittenOn.Value().ToString(
              Azure::DateTime::DateFormat::Rfc3339, DateTime::TimeFractionFormat::AllDigits);
    }
    if (options.SmbProperties.ChangedOn.HasValue())
    {
      protocolLayerOptions.XMsFileChangeTime = options.SmbProperties.ChangedOn.Value().ToString(
          Azure::DateTime::DateFormat::Rfc3339, DateTime::TimeFractionFormat::AllDigits);
    }
    if (options.Permission.HasValue())
    {
      protocolLayerOptions.XMsFilePermission = _detail::ToNonEmptyNullable(options.Permission);
    }
    else if (options.SmbProperties.PermissionKey.HasValue())
    {
      protocolLayerOptions.XMsFilePermissionKey
          = _detail::ToNonEmptyNullable(options.SmbProperties.PermissionKey);
    }
    if (!options.HttpHeaders.ContentType.empty())
    {
      protocolLayerOptions.XMsContentType = options.HttpHeaders.ContentType;
    }
    if (!options.HttpHeaders.ContentEncoding.empty())
    {
      protocolLayerOptions.XMsContentEncoding = options.HttpHeaders.ContentEncoding;
    }
    if (!options.HttpHeaders.ContentLanguage.empty())
    {
      protocolLayerOptions.XMsContentLanguage = options.HttpHeaders.ContentLanguage;
    }
    if (!options.HttpHeaders.CacheControl.empty())
    {
      protocolLayerOptions.XMsCacheControl = options.HttpHeaders.CacheControl;
    }
    if (!options.HttpHeaders.ContentDisposition.empty())
    {
      protocolLayerOptions.XMsContentDisposition = options.HttpHeaders.ContentDisposition;
    }
    if (!options.HttpHeaders.ContentHash.Value.empty())
    {
      AZURE_ASSERT_MSG(
          options.HttpHeaders.ContentHash.Algorithm == HashAlgorithm::Md5,
          "This operation only supports MD5 content hash.");
      protocolLayerOptions.XMsContentMd5 = options.HttpHeaders.ContentHash.Value;
    }
    protocolLayerOptions.XMsLeaseId = options.AccessConditions.LeaseId;
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    protocolLayerOptions.XMsFilePermissionFormat
        = _detail::ToNullableEnum<_detail::Models::FilePermissionFormat>(
            options.FilePermissionFormat);
    if (options.PosixProperties.FileMode.HasValue())
    {
      protocolLayerOptions.XMsMode = options.PosixProperties.FileMode.Value().ToOctalFileMode();
    }
    protocolLayerOptions.XMsOwner = options.PosixProperties.Owner;
    protocolLayerOptions.XMsGroup = options.PosixProperties.Group;
    protocolLayerOptions.XMsFileFileType = _detail::ToNullableEnum<_detail::Models::NfsFileType>(
        options.PosixProperties.NfsFileType);
    protocolLayerOptions.XMsFilePropertySemantics
        = _detail::ToNullableEnum<_detail::Models::FilePropertySemantics>(
            options.PropertySemantics);

    Nullable<Response<_detail::Models::CreateFileResult>> resultNullable;
    if (options.Content)
    {
      Azure::Nullable<TransferValidationOptions> validationOptions
          = options.ValidationOptions.HasValue() ? options.ValidationOptions
                                                 : m_clientConfiguration.UploadValidationOptions;
      if (validationOptions.HasValue()
          && validationOptions.Value().Algorithm != StorageChecksumAlgorithm::None)
      {
        protocolLayerOptions.XMsStructuredBody = _internal::CrcStructuredMessage;
        protocolLayerOptions.XMsStructuredContentLength = options.Content->Length();
        _internal::StructuredMessageEncodingStreamOptions encodingStreamOptions;
        encodingStreamOptions.Flags = _internal::StructuredMessageFlags::Crc64;
        auto structuredContent
            = _internal::StructuredMessageEncodingStream(options.Content, encodingStreamOptions);
        auto result = _internal::InvokeStorageProtocol([&] {
          return _detail::FileClient(m_shareFileUrl, m_pipeline)
              .CreateFile(fileSize, structuredContent, protocolLayerOptions, context);
        });
        if (!result.Value.StructuredBodyType.HasValue())
        {
          throw StorageException(
              "Structured message response without x-ms-structured-body header.");
        }
        resultNullable = std::move(result);
      }
    }
    if (!resultNullable.HasValue())
    {
      if (options.Content)
      {
        auto result = _internal::InvokeStorageProtocol([&] {
          return _detail::FileClient(m_shareFileUrl, m_pipeline)
              .CreateFile(fileSize, *options.Content, protocolLayerOptions, context);
        });
        resultNullable = std::move(result);
      }
      else
      {
        auto result = _internal::InvokeStorageProtocol([&] {
          return _detail::FileClient(m_shareFileUrl, m_pipeline)
              .CreateFile(fileSize, protocolLayerOptions, context);
        });
        resultNullable = std::move(result);
      }
    }
    auto result = std::move(resultNullable.Value());

    Models::CreateFileResult ret;
    ret.Created = true;
    ret.ETag = result.Value.Etag.ValueOr(Azure::ETag());
    ret.SmbProperties = _detail::ToPublicSmbProperties(
        std::move(result.Value.FilePermissionKey),
        std::move(result.Value.FileAttributes),
        std::move(result.Value.FileCreationTime),
        std::move(result.Value.FileLastWriteTime),
        std::move(result.Value.FileChangeTime),
        std::move(result.Value.FileId),
        std::move(result.Value.FileParentId));
    ret.IsServerEncrypted = result.Value.RequestServerEncrypted.ValueOr(false);
    ret.LastModified = result.Value.LastModified.ValueOr(DateTime());
    if (result.Value.FileMode.HasValue())
    {
      ret.PosixProperties.FileMode
          = Models::NfsFileMode::ParseOctalFileMode(result.Value.FileMode.Value());
    }
    ret.PosixProperties.Owner = std::move(result.Value.Owner);
    ret.PosixProperties.Group = std::move(result.Value.Group);
    ret.PosixProperties.NfsFileType
        = _detail::ToNullableEnum<Models::NfsFileType>(result.Value.NfsFileType);

    return Azure::Response<Models::CreateFileResult>(std::move(ret), std::move(result.RawResponse));
  }

  Azure::Response<Models::DeleteFileResult> ShareFileClient::Delete(
      const DeleteFileOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "Delete");
    _detail::FileClientDeleteFileOptions protocolLayerOptions;
    protocolLayerOptions.XMsLeaseId = options.AccessConditions.LeaseId;
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto result = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .DeleteFile(protocolLayerOptions, context);
    });
    Models::DeleteFileResult ret;
    ret.Deleted = true;
    ret.LinkCount = result.Value.LinkCount;
    return Azure::Response<Models::DeleteFileResult>(std::move(ret), std::move(result.RawResponse));
  }

  Azure::Response<Models::DeleteFileResult> ShareFileClient::DeleteIfExists(
      const DeleteFileOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "DeleteIfExists");
    try
    {
      return Delete(options, context);
    }
    catch (StorageException& e)
    {
      if (e.ErrorCode == _detail::ShareNotFound || e.ErrorCode == _detail::ParentNotFound
          || e.ErrorCode == _detail::ResourceNotFound)
      {
        Models::DeleteFileResult ret;
        ret.Deleted = false;
        return Azure::Response<Models::DeleteFileResult>(std::move(ret), std::move(e.RawResponse));
      }
      throw;
    }
  }

  Azure::Response<Models::DownloadFileResult> ShareFileClient::Download(
      const DownloadFileOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "Download");
    bool isStructuredMessage = false;
    _detail::FileClientDownloadFileOptions protocolLayerOptions;
    if (options.Range.HasValue())
    {
      if (options.Range.Value().Length.HasValue())
      {
        protocolLayerOptions.Range = std::string("bytes=")
            + std::to_string(options.Range.Value().Offset) + std::string("-")
            + std::to_string(options.Range.Value().Offset + options.Range.Value().Length.Value()
                             - 1);
      }
      else
      {
        protocolLayerOptions.Range = std::string("bytes=")
            + std::to_string(options.Range.Value().Offset) + std::string("-");
      }
    }
    if (options.RangeHashAlgorithm.HasValue())
    {
      AZURE_ASSERT_MSG(
          options.RangeHashAlgorithm.Value() == HashAlgorithm::Md5,
          "This operation only supports MD5 content hash.");
      if (options.RangeHashAlgorithm.Value() == HashAlgorithm::Md5)
      {
        protocolLayerOptions.XMsRangeGetContentMd5 = true;
      }
    }
    else
    {
      Azure::Nullable<TransferValidationOptions> validationOptions
          = options.ValidationOptions.HasValue() ? options.ValidationOptions
                                                 : m_clientConfiguration.DownloadValidationOptions;
      if (validationOptions.HasValue()
          && validationOptions.Value().Algorithm != StorageChecksumAlgorithm::None)
      {
        isStructuredMessage = true;
        protocolLayerOptions.XMsStructuredBody = _internal::CrcStructuredMessage;
      }
    }
    protocolLayerOptions.XMsLeaseId = options.AccessConditions.LeaseId;
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);

    auto downloadResponse = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .DownloadFile(protocolLayerOptions, context);
    });

    int64_t structuredContentLength = 0;
    if (isStructuredMessage)
    {
      if (downloadResponse.RawResponse->GetHeaders().count("x-ms-structured-content-length") != 0)
      {
        structuredContentLength = std::stoll(
            downloadResponse.RawResponse->GetHeaders().at("x-ms-structured-content-length"));
      }
      else
      {
        throw StorageException(
            "Structured message response without x-ms-structured-content-length header.");
      }
    }

    Models::DownloadFileResult result;
    result.Details.ETag = downloadResponse.Value.Etag.ValueOr(Azure::ETag());
    {
      // In case network failure during reading the body
      auto eTag = result.Details.ETag;
      const std::string client_request_id
          = downloadResponse.RawResponse->GetHeaders().find(_internal::HttpHeaderClientRequestId)
              == downloadResponse.RawResponse->GetHeaders().end()
          ? std::string()
          : downloadResponse.RawResponse->GetHeaders().at(_internal::HttpHeaderClientRequestId);
      auto retryFunction =
          [this, options, eTag, client_request_id](
              int64_t retryOffset,
              const Azure::Core::Context& context) -> std::unique_ptr<Azure::Core::IO::BodyStream> {
        DownloadFileOptions newOptions = options;
        newOptions.Range = Core::Http::HttpRange();
        newOptions.Range.Value().Offset
            = (options.Range.HasValue() ? options.Range.Value().Offset : 0) + retryOffset;
        if (options.Range.HasValue() && options.Range.Value().Length.HasValue())
        {
          newOptions.Range.Value().Length = options.Range.Value().Length.Value() - retryOffset;
        }

        auto newResponse = Download(
            newOptions,
            context.WithValue(_internal::ReliableStreamClientRequestIdKey, client_request_id));
        if (eTag != newResponse.Value.Details.ETag)
        {
          throw Azure::Core::RequestFailedException("File was modified in the middle of download.");
        }
        return std::move(newResponse.Value.BodyStream);
      };

      auto bodyStream = std::move(downloadResponse.Value.BodyStream);
      if (isStructuredMessage)
      {
        _internal::StructuredMessageDecodingStreamOptions decodingOptions;
        decodingOptions.ContentLength = structuredContentLength;
        bodyStream = std::make_unique<_internal::StructuredMessageDecodingStream>(
            std::move(bodyStream), decodingOptions);
      }
      _internal::ReliableStreamOptions reliableStreamOptions;
      reliableStreamOptions.MaxRetryRequests = _internal::ReliableStreamRetryCount;
      auto reliableStream = std::make_unique<_internal::ReliableStream>(
          std::move(bodyStream), reliableStreamOptions, retryFunction);
      result.BodyStream = std::move(reliableStream);
    }
    const auto statusCode = downloadResponse.RawResponse->GetStatusCode();
    if (statusCode == Azure::Core::Http::HttpStatusCode::Ok)
    {
      if (isStructuredMessage)
      {
        result.FileSize = structuredContentLength;
      }
      else
      {
        result.FileSize = std::stoll(
            downloadResponse.RawResponse->GetHeaders().at(_internal::HttpHeaderContentLength));
      }
      result.ContentRange.Offset = 0;
      result.ContentRange.Length = result.FileSize;
    }
    else if (statusCode == Azure::Core::Http::HttpStatusCode::PartialContent)
    {
      const std::string& contentRange
          = downloadResponse.RawResponse->GetHeaders().at(_internal::HttpHeaderContentRange);
      auto bytes_pos = contentRange.find("bytes ");
      auto dash_pos = contentRange.find("-", bytes_pos + 6);
      auto slash_pos = contentRange.find("/", dash_pos + 1);
      const int64_t rangeStartOffset = std::stoll(
          std::string(contentRange.begin() + bytes_pos + 6, contentRange.begin() + dash_pos));
      const int64_t rangeEndOffset = std::stoll(
          std::string(contentRange.begin() + dash_pos + 1, contentRange.begin() + slash_pos));
      result.ContentRange
          = Azure::Core::Http::HttpRange{rangeStartOffset, rangeEndOffset - rangeStartOffset + 1};
      result.FileSize = std::stoll(contentRange.substr(slash_pos + 1));
    }

    {
      const auto& headers = downloadResponse.RawResponse->GetHeaders();
      if (headers.find("content-type") != headers.end())
      {
        result.HttpHeaders.ContentType = headers.at("content-type");
      }
    }
    result.HttpHeaders.ContentEncoding
        = downloadResponse.Value.ContentEncoding.ValueOr(std::string());
    result.HttpHeaders.CacheControl = downloadResponse.Value.CacheControl.ValueOr(std::string());
    result.HttpHeaders.ContentDisposition
        = downloadResponse.Value.ContentDisposition.ValueOr(std::string());
    result.HttpHeaders.ContentLanguage
        = downloadResponse.Value.ContentLanguage.ValueOr(std::string());
    if (downloadResponse.Value.ContentMd5.HasValue()
        && !downloadResponse.Value.ContentMd5.Value().empty())
    {
      auto decodedMd5
          = _detail::DecodeContentHash(downloadResponse.Value.ContentMd5, HashAlgorithm::Md5);
      if (statusCode == Azure::Core::Http::HttpStatusCode::Ok)
      {
        result.HttpHeaders.ContentHash = decodedMd5;
      }
      result.TransactionalContentHash = std::move(decodedMd5);
    }
    if (downloadResponse.Value.FileContentMd5.HasValue()
        && !downloadResponse.Value.FileContentMd5.Value().empty())
    {
      result.HttpHeaders.ContentHash
          = _detail::DecodeContentHash(downloadResponse.Value.FileContentMd5, HashAlgorithm::Md5);
    }

    result.Details.CopyCompletedOn = std::move(downloadResponse.Value.CopyCompletionTime);
    result.Details.CopyId = std::move(downloadResponse.Value.CopyId);
    result.Details.CopyProgress = std::move(downloadResponse.Value.CopyProgress);
    result.Details.CopySource = std::move(downloadResponse.Value.CopySource);
    result.Details.CopyStatus
        = _detail::ToNullableEnum<Models::CopyStatus>(downloadResponse.Value.CopyStatus);
    result.Details.CopyStatusDescription = std::move(downloadResponse.Value.CopyStatusDescription);
    result.Details.IsServerEncrypted = downloadResponse.Value.ServerEncrypted.ValueOr(false);
    result.Details.LastModified = downloadResponse.Value.LastModified.ValueOr(DateTime());
    result.Details.LeaseDuration = _detail::ToNullableEnumFromString<Models::LeaseDurationType>(
        downloadResponse.Value.LeaseDuration);
    result.Details.LeaseState
        = _detail::ToNullableEnumFromString<Models::LeaseState>(downloadResponse.Value.LeaseState);
    result.Details.LeaseStatus = _detail::ToNullableEnumFromString<Models::LeaseStatus>(
        downloadResponse.Value.LeaseStatus);
    if (downloadResponse.Value.Metadata.HasValue())
    {
      result.Details.Metadata = std::move(downloadResponse.Value.Metadata.Value());
    }
    result.Details.SmbProperties = _detail::ToPublicSmbProperties(
        std::move(downloadResponse.Value.FilePermissionKey),
        std::move(downloadResponse.Value.FileAttributes),
        std::move(downloadResponse.Value.FileCreationTime),
        std::move(downloadResponse.Value.FileLastWriteTime),
        std::move(downloadResponse.Value.FileChangeTime),
        std::move(downloadResponse.Value.FileId),
        std::move(downloadResponse.Value.FileParentId));
    if (downloadResponse.Value.FileMode.HasValue())
    {
      result.Details.PosixProperties.FileMode
          = Models::NfsFileMode::ParseOctalFileMode(downloadResponse.Value.FileMode.Value());
    }
    result.Details.PosixProperties.Owner = std::move(downloadResponse.Value.Owner);
    result.Details.PosixProperties.Group = std::move(downloadResponse.Value.Group);
    result.Details.PosixProperties.LinkCount = downloadResponse.Value.LinkCount;
    return Azure::Response<Models::DownloadFileResult>(
        std::move(result), std::move(downloadResponse.RawResponse));
  }

  StartFileCopyOperation ShareFileClient::StartCopy(
      std::string copySource,
      const StartFileCopyOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "StartCopy");
    _detail::FileClientStartCopyFileOptions protocolLayerOptions;
    protocolLayerOptions.Metadata = _detail::ToGeneratedMetadata(options.Metadata);

    if (options.SmbPropertiesToCopy.HasValue())
    {
      if ((options.SmbPropertiesToCopy.Value() & CopyableFileSmbPropertyFlags::FileAttributes)
          == CopyableFileSmbPropertyFlags::FileAttributes)
      {
        protocolLayerOptions.XMsFileAttributes = FileCopySourceTime;
      }
      else if (!options.SmbProperties.Attributes.GetValues().empty())
      {
        protocolLayerOptions.XMsFileAttributes = options.SmbProperties.Attributes.ToString();
      }

      if ((options.SmbPropertiesToCopy.Value() & CopyableFileSmbPropertyFlags::CreatedOn)
          == CopyableFileSmbPropertyFlags::CreatedOn)
      {
        protocolLayerOptions.XMsFileCreationTime = std::string(FileCopySourceTime);
      }
      else if (options.SmbProperties.CreatedOn.HasValue())
      {
        protocolLayerOptions.XMsFileCreationTime = options.SmbProperties.CreatedOn.Value().ToString(
            Azure::DateTime::DateFormat::Rfc3339, DateTime::TimeFractionFormat::AllDigits);
      }

      if ((options.SmbPropertiesToCopy.Value() & CopyableFileSmbPropertyFlags::LastWrittenOn)
          == CopyableFileSmbPropertyFlags::LastWrittenOn)
      {
        protocolLayerOptions.XMsFileLastWriteTime = std::string(FileCopySourceTime);
      }
      else if (options.SmbProperties.LastWrittenOn.HasValue())
      {
        protocolLayerOptions.XMsFileLastWriteTime
            = options.SmbProperties.LastWrittenOn.Value().ToString(
                Azure::DateTime::DateFormat::Rfc3339, DateTime::TimeFractionFormat::AllDigits);
      }

      if ((options.SmbPropertiesToCopy.Value() & CopyableFileSmbPropertyFlags::ChangedOn)
          == CopyableFileSmbPropertyFlags::ChangedOn)
      {
        protocolLayerOptions.XMsFileChangeTime = std::string(FileCopySourceTime);
      }
      else if (options.SmbProperties.ChangedOn.HasValue())
      {
        protocolLayerOptions.XMsFileChangeTime = options.SmbProperties.ChangedOn.Value().ToString(
            Azure::DateTime::DateFormat::Rfc3339, DateTime::TimeFractionFormat::AllDigits);
      }

      if ((options.SmbPropertiesToCopy.Value() & CopyableFileSmbPropertyFlags::Permission)
          == CopyableFileSmbPropertyFlags::Permission)
      {
        protocolLayerOptions.XMsFilePermissionCopyMode
            = _detail::Models::PermissionCopyModeType::Source;
      }
      else if (options.PermissionCopyMode.HasValue())
      {
        protocolLayerOptions.XMsFilePermissionCopyMode = _detail::Models::PermissionCopyModeType(
            options.PermissionCopyMode.Value().ToString());
        if (options.PermissionCopyMode.Value() == Models::PermissionCopyMode::Override)
        {
          if (options.Permission.HasValue())
          {
            protocolLayerOptions.XMsFilePermission = options.Permission;
            protocolLayerOptions.XMsFilePermissionFormat
                = _detail::ToNullableEnum<_detail::Models::FilePermissionFormat>(
                    options.FilePermissionFormat);
          }
          else if (options.SmbProperties.PermissionKey.HasValue())
          {
            protocolLayerOptions.XMsFilePermissionKey = options.SmbProperties.PermissionKey;
          }
          else
          {
            AZURE_ASSERT_MSG(false, "Either FilePermission or FilePermissionKey must be set.");
          }
        }
      }
    }
    else
    {
      if (options.SmbProperties.Attributes.GetValues().empty())
      {
        protocolLayerOptions.XMsFileAttributes = FileCopySourceTime;
      }
      else
      {
        protocolLayerOptions.XMsFileAttributes = options.SmbProperties.Attributes.ToString();
      }
      if (options.SmbProperties.CreatedOn.HasValue())
      {
        protocolLayerOptions.XMsFileCreationTime = options.SmbProperties.CreatedOn.Value().ToString(
            Azure::DateTime::DateFormat::Rfc3339, DateTime::TimeFractionFormat::AllDigits);
      }
      else
      {
        protocolLayerOptions.XMsFileCreationTime = std::string(FileCopySourceTime);
      }
      if (options.SmbProperties.LastWrittenOn.HasValue())
      {
        protocolLayerOptions.XMsFileLastWriteTime
            = options.SmbProperties.LastWrittenOn.Value().ToString(
                Azure::DateTime::DateFormat::Rfc3339, DateTime::TimeFractionFormat::AllDigits);
      }
      else
      {
        protocolLayerOptions.XMsFileLastWriteTime = std::string(FileCopySourceTime);
      }
      if (options.SmbProperties.ChangedOn.HasValue())
      {
        protocolLayerOptions.XMsFileChangeTime = options.SmbProperties.ChangedOn.Value().ToString(
            Azure::DateTime::DateFormat::Rfc3339, DateTime::TimeFractionFormat::AllDigits);
      }
      if (options.PermissionCopyMode.HasValue())
      {
        protocolLayerOptions.XMsFilePermissionCopyMode = _detail::Models::PermissionCopyModeType(
            options.PermissionCopyMode.Value().ToString());
        if (options.PermissionCopyMode.Value() == Models::PermissionCopyMode::Override)
        {
          if (options.Permission.HasValue())
          {
            protocolLayerOptions.XMsFilePermission = options.Permission;
            protocolLayerOptions.XMsFilePermissionFormat
                = _detail::ToNullableEnum<_detail::Models::FilePermissionFormat>(
                    options.FilePermissionFormat);
          }
          else if (options.SmbProperties.PermissionKey.HasValue())
          {
            protocolLayerOptions.XMsFilePermissionKey = options.SmbProperties.PermissionKey;
          }
          else
          {
            AZURE_ASSERT_MSG(false, "Either FilePermission or FilePermissionKey must be set.");
          }
        }
      }
      else
      {
        protocolLayerOptions.XMsFilePermissionCopyMode
            = _detail::Models::PermissionCopyModeType::Source;
      }
    }

    protocolLayerOptions.XMsFileCopyIgnoreReadonly = options.IgnoreReadOnly;
    protocolLayerOptions.XMsFileCopySetArchive = options.SetArchiveAttribute;
    protocolLayerOptions.XMsLeaseId = options.AccessConditions.LeaseId;
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsSourceAllowTrailingDot = m_clientConfiguration.AllowSourceTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    if (options.PosixProperties.FileMode.HasValue())
    {
      protocolLayerOptions.XMsMode = options.PosixProperties.FileMode.Value().ToOctalFileMode();
    }
    protocolLayerOptions.XMsFileModeCopyMode
        = _detail::ToNullableEnum<_detail::Models::ModeCopyMode>(options.ModeCopyMode);
    protocolLayerOptions.XMsOwner = options.PosixProperties.Owner;
    protocolLayerOptions.XMsGroup = options.PosixProperties.Group;
    protocolLayerOptions.XMsFileOwnerCopyMode
        = _detail::ToNullableEnum<_detail::Models::OwnerCopyMode>(options.OwnerCopyMode);

    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .StartCopyFile(copySource, protocolLayerOptions, context);
    });

    StartFileCopyOperation res;
    res.m_rawResponse = std::move(response.RawResponse);
    res.m_fileClient = std::make_shared<ShareFileClient>(*this);
    return res;
  }

  Azure::Response<Models::AbortFileCopyResult> ShareFileClient::AbortCopy(
      std::string copyId,
      const AbortFileCopyOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "AbortCopy");
    _detail::FileClientAbortCopyFileOptions protocolLayerOptions;
    protocolLayerOptions.XMsLeaseId = options.AccessConditions.LeaseId;
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .AbortCopyFile(copyId, protocolLayerOptions, context);
    });
    return Azure::Response<Models::AbortFileCopyResult>(
        Models::AbortFileCopyResult{}, std::move(response.RawResponse));
  }

  Azure::Response<Models::FileProperties> ShareFileClient::GetProperties(
      const GetFilePropertiesOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::FileClientGetPropertiesFileOptions protocolLayerOptions;
    protocolLayerOptions.XMsLeaseId = options.AccessConditions.LeaseId;
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .GetPropertiesFile(protocolLayerOptions, context);
    });
    Models::FileProperties ret;
    ret.CopyCompletedOn = std::move(response.Value.CopyCompletionTime);
    ret.CopyId = std::move(response.Value.CopyId);
    ret.CopyProgress = std::move(response.Value.CopyProgress);
    ret.CopySource = std::move(response.Value.CopySource);
    ret.CopyStatus = _detail::ToNullableEnum<Models::CopyStatus>(response.Value.CopyStatus);
    ret.CopyStatusDescription = std::move(response.Value.CopyStatusDescription);
    ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
    ret.FileSize = response.Value.ContentLength.ValueOr(0);
    ret.HttpHeaders.ContentType = response.Value.ContentType.ValueOr(std::string());
    ret.HttpHeaders.ContentEncoding = response.Value.ContentEncoding.ValueOr(std::string());
    ret.HttpHeaders.CacheControl = response.Value.CacheControl.ValueOr(std::string());
    ret.HttpHeaders.ContentDisposition = response.Value.ContentDisposition.ValueOr(std::string());
    ret.HttpHeaders.ContentLanguage = response.Value.ContentLanguage.ValueOr(std::string());
    ret.HttpHeaders.ContentHash
        = _detail::DecodeContentHash(response.Value.ContentMd5, HashAlgorithm::Md5);
    ret.IsServerEncrypted = response.Value.ServerEncrypted.ValueOr(false);
    ret.LastModified = response.Value.LastModified.ValueOr(DateTime());
    ret.LeaseDuration = _detail::ToNullableEnumFromString<Models::LeaseDurationType>(
        response.Value.LeaseDuration);
    ret.LeaseState
        = _detail::ToNullableEnumFromString<Models::LeaseState>(response.Value.LeaseState);
    ret.LeaseStatus
        = _detail::ToNullableEnumFromString<Models::LeaseStatus>(response.Value.LeaseStatus);
    if (response.Value.Metadata.HasValue())
    {
      ret.Metadata = std::move(response.Value.Metadata.Value());
    }
    ret.SmbProperties = _detail::ToPublicSmbProperties(
        std::move(response.Value.FilePermissionKey),
        std::move(response.Value.FileAttributes),
        std::move(response.Value.FileCreationTime),
        std::move(response.Value.FileLastWriteTime),
        std::move(response.Value.FileChangeTime),
        std::move(response.Value.FileId),
        std::move(response.Value.FileParentId));
    if (response.Value.FileMode.HasValue())
    {
      ret.PosixProperties.FileMode
          = Models::NfsFileMode::ParseOctalFileMode(response.Value.FileMode.Value());
    }
    ret.PosixProperties.Owner = std::move(response.Value.Owner);
    ret.PosixProperties.Group = std::move(response.Value.Group);
    ret.PosixProperties.NfsFileType
        = _detail::ToNullableEnum<Models::NfsFileType>(response.Value.NfsFileType);
    ret.PosixProperties.LinkCount = response.Value.LinkCount;
    ret.FileName = std::move(response.Value.FileName);
    return Azure::Response<Models::FileProperties>(std::move(ret), std::move(response.RawResponse));
  }

  Azure::Response<Models::SetFilePropertiesResult> ShareFileClient::SetProperties(
      const Models::FileHttpHeaders& httpHeaders,
      const Models::FileSmbProperties& smbProperties,
      const SetFilePropertiesOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "SetProperties");
    _detail::FileClientSetHttpHeadersFileOptions protocolLayerOptions;
    protocolLayerOptions.XMsFileAttributes
        = _detail::ToNullableFileAttributes(smbProperties.Attributes);
    if (smbProperties.CreatedOn.HasValue())
    {
      protocolLayerOptions.XMsFileCreationTime = smbProperties.CreatedOn.Value().ToString(
          Azure::DateTime::DateFormat::Rfc3339, DateTime::TimeFractionFormat::AllDigits);
    }
    if (smbProperties.LastWrittenOn.HasValue())
    {
      protocolLayerOptions.XMsFileLastWriteTime = smbProperties.LastWrittenOn.Value().ToString(
          Azure::DateTime::DateFormat::Rfc3339, DateTime::TimeFractionFormat::AllDigits);
    }
    if (smbProperties.ChangedOn.HasValue())
    {
      protocolLayerOptions.XMsFileChangeTime = smbProperties.ChangedOn.Value().ToString(
          Azure::DateTime::DateFormat::Rfc3339, DateTime::TimeFractionFormat::AllDigits);
    }
    protocolLayerOptions.XMsContentLength = options.Size;
    protocolLayerOptions.XMsLeaseId = options.AccessConditions.LeaseId;
    if (options.Permission.HasValue())
    {
      protocolLayerOptions.XMsFilePermission = _detail::ToNonEmptyNullable(options.Permission);
    }
    else if (smbProperties.PermissionKey.HasValue())
    {
      protocolLayerOptions.XMsFilePermissionKey
          = _detail::ToNonEmptyNullable(smbProperties.PermissionKey);
    }

    if (!httpHeaders.ContentType.empty())
    {
      protocolLayerOptions.XMsContentType = httpHeaders.ContentType;
    }
    if (!httpHeaders.ContentEncoding.empty())
    {
      protocolLayerOptions.XMsContentEncoding = httpHeaders.ContentEncoding;
    }
    if (!httpHeaders.ContentLanguage.empty())
    {
      protocolLayerOptions.XMsContentLanguage = httpHeaders.ContentLanguage;
    }
    if (!httpHeaders.CacheControl.empty())
    {
      protocolLayerOptions.XMsCacheControl = httpHeaders.CacheControl;
    }
    if (!httpHeaders.ContentDisposition.empty())
    {
      protocolLayerOptions.XMsContentDisposition = httpHeaders.ContentDisposition;
    }
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    protocolLayerOptions.XMsFilePermissionFormat
        = _detail::ToNullableEnum<_detail::Models::FilePermissionFormat>(
            options.FilePermissionFormat);
    if (options.PosixProperties.FileMode.HasValue())
    {
      protocolLayerOptions.XMsMode = options.PosixProperties.FileMode.Value().ToOctalFileMode();
    }
    protocolLayerOptions.XMsOwner = options.PosixProperties.Owner;
    protocolLayerOptions.XMsGroup = options.PosixProperties.Group;

    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .SetHttpHeadersFile(protocolLayerOptions, context);
    });

    Models::SetFilePropertiesResult ret;
    ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
    ret.IsServerEncrypted = response.Value.RequestServerEncrypted.ValueOr(false);
    ret.LastModified = response.Value.LastModified.ValueOr(DateTime());
    ret.SmbProperties = _detail::ToPublicSmbProperties(
        std::move(response.Value.FilePermissionKey),
        std::move(response.Value.FileAttributes),
        std::move(response.Value.FileCreationTime),
        std::move(response.Value.FileLastWriteTime),
        std::move(response.Value.FileChangeTime),
        std::move(response.Value.FileId),
        std::move(response.Value.FileParentId));
    if (response.Value.FileMode.HasValue())
    {
      ret.PosixProperties.FileMode
          = Models::NfsFileMode::ParseOctalFileMode(response.Value.FileMode.Value());
    }
    ret.PosixProperties.Owner = std::move(response.Value.Owner);
    ret.PosixProperties.Group = std::move(response.Value.Group);
    ret.PosixProperties.LinkCount = response.Value.LinkCount;
    return Azure::Response<Models::SetFilePropertiesResult>(
        std::move(ret), std::move(response.RawResponse));
  }

  Azure::Response<Models::SetFileMetadataResult> ShareFileClient::SetMetadata(
      Storage::Metadata metadata,
      const SetFileMetadataOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "SetMetadata");
    _detail::FileClientSetMetadataFileOptions protocolLayerOptions;
    protocolLayerOptions.Metadata = _detail::ToGeneratedMetadata(metadata);
    protocolLayerOptions.XMsLeaseId = options.AccessConditions.LeaseId;
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .SetMetadataFile(protocolLayerOptions, context);
    });
    Models::SetFileMetadataResult ret;
    ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
    ret.IsServerEncrypted = response.Value.RequestServerEncrypted.ValueOr(false);
    return Azure::Response<Models::SetFileMetadataResult>(
        std::move(ret), std::move(response.RawResponse));
  }

  Azure::Response<Models::UploadFileRangeResult> ShareFileClient::UploadRange(
      int64_t offset,
      Azure::Core::IO::BodyStream& content,
      const UploadFileRangeOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "UploadRange");
    const std::string range = std::string("bytes=") + std::to_string(offset) + std::string("-")
        + std::to_string(offset + content.Length() - 1);
    _detail::FileClientUploadRangeFileOptions protocolLayerOptions;
    protocolLayerOptions.XMsLeaseId = options.AccessConditions.LeaseId;
    protocolLayerOptions.XMsFileLastWriteTime
        = _detail::ToNullableEnum<_detail::Models::FileLastWrittenMode>(
            options.FileLastWrittenMode);
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);

    auto toPublicResult = [](Azure::Response<_detail::Models::UploadRangeFileResult>&& resp) {
      Models::UploadFileRangeResult ret;
      ret.ETag = resp.Value.Etag.ValueOr(Azure::ETag());
      ret.LastModified = resp.Value.LastModified.ValueOr(DateTime());
      ret.TransactionalContentHash
          = _detail::DecodeContentHash(resp.Value.ContentMd5, HashAlgorithm::Md5);
      ret.IsServerEncrypted = resp.Value.RequestServerEncrypted.ValueOr(false);
      return Azure::Response<Models::UploadFileRangeResult>(
          std::move(ret), std::move(resp.RawResponse));
    };

    if (options.TransactionalContentHash.HasValue())
    {
      AZURE_ASSERT_MSG(
          options.TransactionalContentHash.Value().Algorithm == HashAlgorithm::Md5,
          "This operation only supports MD5 content hash.");
      protocolLayerOptions.ContentMd5 = options.TransactionalContentHash.Value().Value;
    }
    else
    {
      Azure::Nullable<TransferValidationOptions> validationOptions
          = options.ValidationOptions.HasValue() ? options.ValidationOptions
                                                 : m_clientConfiguration.UploadValidationOptions;
      if (validationOptions.HasValue()
          && validationOptions.Value().Algorithm != StorageChecksumAlgorithm::None)
      {
        protocolLayerOptions.XMsStructuredBody = _internal::CrcStructuredMessage;
        protocolLayerOptions.XMsStructuredContentLength = content.Length();
        _internal::StructuredMessageEncodingStreamOptions encodingStreamOptions;
        encodingStreamOptions.Flags = _internal::StructuredMessageFlags::Crc64;
        auto structuredContent
            = _internal::StructuredMessageEncodingStream(&content, encodingStreamOptions);
        auto response = _internal::InvokeStorageProtocol([&] {
          return _detail::FileClient(m_shareFileUrl, m_pipeline)
              .UploadRangeFile(
                  range,
                  _detail::Models::FileRangeWriteType::Update,
                  structuredContent.Length(),
                  structuredContent,
                  protocolLayerOptions,
                  context);
        });
        if (response.RawResponse->GetHeaders().count("x-ms-structured-body") == 0)
        {
          throw Azure::Storage::StorageException(
              "Structured message response without x-ms-structured-body header.");
        }
        return toPublicResult(std::move(response));
      }
    }
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .UploadRangeFile(
              range,
              _detail::Models::FileRangeWriteType::Update,
              content.Length(),
              content,
              protocolLayerOptions,
              context);
    });
    return toPublicResult(std::move(response));
  }

  Azure::Response<Models::ClearFileRangeResult> ShareFileClient::ClearRange(
      int64_t offset,
      int64_t length,
      const ClearFileRangeOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "ClearRange");
    const std::string range = std::string("bytes=") + std::to_string(offset) + std::string("-")
        + std::to_string(offset + length - 1);
    _detail::FileClientUploadRangeFileOptions protocolLayerOptions;
    protocolLayerOptions.XMsLeaseId = options.AccessConditions.LeaseId;
    protocolLayerOptions.XMsFileLastWriteTime
        = _detail::ToNullableEnum<_detail::Models::FileLastWrittenMode>(
            options.FileLastWrittenMode);
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .UploadRangeFile(
              range, _detail::Models::FileRangeWriteType::Clear, 0, protocolLayerOptions, context);
    });
    Models::ClearFileRangeResult ret;
    ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
    ret.IsServerEncrypted = response.Value.RequestServerEncrypted.ValueOr(false);
    ret.LastModified = response.Value.LastModified.ValueOr(DateTime());
    return Azure::Response<Models::ClearFileRangeResult>(
        std::move(ret), std::move(response.RawResponse));
  }

  Azure::Response<Models::GetFileRangeListResult> ShareFileClient::GetRangeList(
      const GetFileRangeListOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "GetRangeList");
    _detail::FileClientListAllRangesFileOptions protocolLayerOptions;
    if (options.Range.HasValue())
    {
      if (options.Range.Value().Length.HasValue())
      {
        protocolLayerOptions.Range = std::string("bytes=")
            + std::to_string(options.Range.Value().Offset) + std::string("-")
            + std::to_string(options.Range.Value().Offset + options.Range.Value().Length.Value()
                             - 1);
      }
      else
      {
        protocolLayerOptions.Range = std::string("bytes=")
            + std::to_string(options.Range.Value().Offset) + std::string("-");
      }
    }

    protocolLayerOptions.XMsLeaseId = options.AccessConditions.LeaseId;
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    protocolLayerOptions.Marker = options.ContinuationToken;
    protocolLayerOptions.Maxresults = options.PageSizeHint;
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .ListAllRangesFile(protocolLayerOptions, context);
    });
    Models::GetFileRangeListResult ret;
    ret.Ranges = _detail::ToPublicHttpRanges(response.Value.Ranges);
    ret.ClearRanges = _detail::ToPublicHttpRanges(response.Value.ClearRanges);
    ret.LastModified = response.Value.LastModified.ValueOr(DateTime());
    ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
    ret.FileSize = response.Value.FileContentLength;
    if (response.Value.NextMarker.HasValue() && !response.Value.NextMarker.Value().empty())
    {
      throw StorageException(
          "Service returned a continuation token (NextMarker). Please use "
          "GetAllRangeList() to iterate the paged response.");
    }
    return Azure::Response<Models::GetFileRangeListResult>(
        std::move(ret), std::move(response.RawResponse));
  }

  Azure::Response<Models::GetFileRangeListResult> ShareFileClient::GetRangeListDiff(
      std::string previousShareSnapshot,
      const GetFileRangeListOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "GetRangeListDiff");
    _detail::FileClientListAllRangesFileOptions protocolLayerOptions;
    if (options.Range.HasValue())
    {
      if (options.Range.Value().Length.HasValue())
      {
        protocolLayerOptions.Range = std::string("bytes=")
            + std::to_string(options.Range.Value().Offset) + std::string("-")
            + std::to_string(options.Range.Value().Offset + options.Range.Value().Length.Value()
                             - 1);
      }
      else
      {
        protocolLayerOptions.Range = std::string("bytes=")
            + std::to_string(options.Range.Value().Offset) + std::string("-");
      }
    }

    protocolLayerOptions.Prevsharesnapshot = std::move(previousShareSnapshot);
    protocolLayerOptions.XMsLeaseId = options.AccessConditions.LeaseId;
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    protocolLayerOptions.XMsFileSupportRename = options.IncludeRenames;
    protocolLayerOptions.Marker = options.ContinuationToken;
    protocolLayerOptions.Maxresults = options.PageSizeHint;
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .ListAllRangesFile(protocolLayerOptions, context);
    });
    Models::GetFileRangeListResult ret;
    ret.Ranges = _detail::ToPublicHttpRanges(response.Value.Ranges);
    ret.ClearRanges = _detail::ToPublicHttpRanges(response.Value.ClearRanges);
    ret.LastModified = response.Value.LastModified.ValueOr(DateTime());
    ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
    ret.FileSize = response.Value.FileContentLength;
    if (response.Value.NextMarker.HasValue() && !response.Value.NextMarker.Value().empty())
    {
      throw StorageException(
          "Service returned a continuation token (NextMarker). Please use "
          "GetAllRangeListDiff() to iterate the paged response.");
    }
    return Azure::Response<Models::GetFileRangeListResult>(
        std::move(ret), std::move(response.RawResponse));
  }

  GetFileRangeListPagedResponse ShareFileClient::GetAllRangeList(
      const GetFileRangeListOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "GetAllRangeList");
    _detail::FileClientListAllRangesFileOptions protocolLayerOptions;
    if (options.Range.HasValue())
    {
      if (options.Range.Value().Length.HasValue())
      {
        protocolLayerOptions.Range = std::string("bytes=")
            + std::to_string(options.Range.Value().Offset) + std::string("-")
            + std::to_string(options.Range.Value().Offset + options.Range.Value().Length.Value()
                             - 1);
      }
      else
      {
        protocolLayerOptions.Range = std::string("bytes=")
            + std::to_string(options.Range.Value().Offset) + std::string("-");
      }
    }

    protocolLayerOptions.XMsLeaseId = options.AccessConditions.LeaseId;
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    protocolLayerOptions.Marker = options.ContinuationToken;
    protocolLayerOptions.Maxresults
        = options.PageSizeHint.ValueOr(DefaultListAllRangesPageSizeHint);

    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .ListAllRangesFile(protocolLayerOptions, context);
    });

    GetFileRangeListPagedResponse pagedResponse;
    pagedResponse.Ranges = _detail::ToPublicHttpRanges(response.Value.Ranges);
    pagedResponse.ClearRanges = _detail::ToPublicHttpRanges(response.Value.ClearRanges);
    pagedResponse.LastModified = response.Value.LastModified.ValueOr(DateTime());
    pagedResponse.ETag = response.Value.Etag.ValueOr(Azure::ETag());
    pagedResponse.FileSize = response.Value.FileContentLength;
    pagedResponse.m_shareFileClient = std::make_shared<ShareFileClient>(*this);
    pagedResponse.m_operationOptions = options;
    pagedResponse.CurrentPageToken = options.ContinuationToken.ValueOr(std::string());
    if (response.Value.NextMarker.HasValue() && !response.Value.NextMarker.Value().empty())
    {
      pagedResponse.NextPageToken = std::move(response.Value.NextMarker);
    }
    pagedResponse.RawResponse = std::move(response.RawResponse);
    return pagedResponse;
  }

  GetFileRangeListPagedResponse ShareFileClient::GetAllRangeListDiff(
      std::string previousShareSnapshot,
      const GetFileRangeListOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "GetAllRangeListDiff");
    _detail::FileClientListAllRangesFileOptions protocolLayerOptions;
    if (options.Range.HasValue())
    {
      if (options.Range.Value().Length.HasValue())
      {
        protocolLayerOptions.Range = std::string("bytes=")
            + std::to_string(options.Range.Value().Offset) + std::string("-")
            + std::to_string(options.Range.Value().Offset + options.Range.Value().Length.Value()
                             - 1);
      }
      else
      {
        protocolLayerOptions.Range = std::string("bytes=")
            + std::to_string(options.Range.Value().Offset) + std::string("-");
      }
    }

    protocolLayerOptions.Prevsharesnapshot = previousShareSnapshot;
    protocolLayerOptions.XMsLeaseId = options.AccessConditions.LeaseId;
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    protocolLayerOptions.XMsFileSupportRename = options.IncludeRenames;
    protocolLayerOptions.Marker = options.ContinuationToken;
    protocolLayerOptions.Maxresults
        = options.PageSizeHint.ValueOr(DefaultListAllRangesPageSizeHint);

    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .ListAllRangesFile(protocolLayerOptions, context);
    });

    GetFileRangeListPagedResponse pagedResponse;
    pagedResponse.Ranges = _detail::ToPublicHttpRanges(response.Value.Ranges);
    pagedResponse.ClearRanges = _detail::ToPublicHttpRanges(response.Value.ClearRanges);
    pagedResponse.LastModified = response.Value.LastModified.ValueOr(DateTime());
    pagedResponse.ETag = response.Value.Etag.ValueOr(Azure::ETag());
    pagedResponse.FileSize = response.Value.FileContentLength;
    pagedResponse.m_shareFileClient = std::make_shared<ShareFileClient>(*this);
    pagedResponse.m_operationOptions = options;
    pagedResponse.m_previousShareSnapshot = std::move(previousShareSnapshot);
    pagedResponse.CurrentPageToken = options.ContinuationToken.ValueOr(std::string());
    if (response.Value.NextMarker.HasValue() && !response.Value.NextMarker.Value().empty())
    {
      pagedResponse.NextPageToken = std::move(response.Value.NextMarker);
    }
    pagedResponse.RawResponse = std::move(response.RawResponse);
    return pagedResponse;
  }

  ListFileHandlesPagedResponse ShareFileClient::ListHandles(
      const ListFileHandlesOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "ListHandles");
    _detail::FileClientListHandlesFileOptions protocolLayerOptions;
    protocolLayerOptions.Marker = options.ContinuationToken;
    protocolLayerOptions.Maxresults = options.PageSizeHint;
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .ListHandlesFile(protocolLayerOptions, context);
    });

    ListFileHandlesPagedResponse pagedResponse;

    if (response.Value.HandleList.HasValue())
    {
      pagedResponse.FileHandles.reserve(response.Value.HandleList.Value().size());
      for (auto& handle : response.Value.HandleList.Value())
      {
        pagedResponse.FileHandles.emplace_back(_detail::ToPublicHandleItem(std::move(handle)));
      }
    }
    pagedResponse.m_shareFileClient = std::make_shared<ShareFileClient>(*this);
    pagedResponse.m_operationOptions = options;
    pagedResponse.CurrentPageToken = options.ContinuationToken.ValueOr(std::string());
    if (!response.Value.NextMarker.empty())
    {
      pagedResponse.NextPageToken = std::move(response.Value.NextMarker);
    }
    pagedResponse.RawResponse = std::move(response.RawResponse);

    return pagedResponse;
  }

  Azure::Response<Models::ForceCloseFileHandleResult> ShareFileClient::ForceCloseHandle(
      const std::string& handleId,
      const ForceCloseFileHandleOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "ForceCloseHandle");
    (void)options;
    _detail::FileClientForceCloseHandlesFileOptions protocolLayerOptions;
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto result = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .ForceCloseHandlesFile(handleId, protocolLayerOptions, context);
    });
    return Azure::Response<Models::ForceCloseFileHandleResult>(
        Models::ForceCloseFileHandleResult(), std::move(result.RawResponse));
  }

  ForceCloseAllFileHandlesPagedResponse ShareFileClient::ForceCloseAllHandles(
      const ForceCloseAllFileHandlesOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "ForceCloseAllHandles");
    _detail::FileClientForceCloseHandlesFileOptions protocolLayerOptions;
    protocolLayerOptions.Marker = options.ContinuationToken;
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .ForceCloseHandlesFile(FileAllHandles, protocolLayerOptions, context);
    });

    ForceCloseAllFileHandlesPagedResponse pagedResponse;

    pagedResponse.NumberOfHandlesClosed = response.Value.NumberOfHandlesClosed;
    pagedResponse.NumberOfHandlesFailedToClose = response.Value.NumberOfHandlesFailedToClose;
    pagedResponse.m_shareFileClient = std::make_shared<ShareFileClient>(*this);
    pagedResponse.m_operationOptions = options;
    pagedResponse.CurrentPageToken = options.ContinuationToken.ValueOr(std::string());
    if (response.Value.Marker.HasValue() && !response.Value.Marker.Value().empty())
    {
      pagedResponse.NextPageToken = response.Value.Marker;
    }
    pagedResponse.RawResponse = std::move(response.RawResponse);

    return pagedResponse;
  }

  Azure::Response<Models::DownloadFileToResult> ShareFileClient::DownloadTo(
      uint8_t* buffer,
      size_t bufferSize,
      const DownloadFileToOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "DownloadTo");
    // Just start downloading using an initial chunk. If it's a small file, we'll get the whole
    // thing in one shot. If it's a large file, we'll get its full size in Content-Range and can
    // keep downloading it in chunks.
    int64_t firstChunkOffset = options.Range.HasValue() ? options.Range.Value().Offset : 0;
    int64_t firstChunkLength = options.TransferOptions.InitialChunkSize;

    if (options.Range.HasValue() && options.Range.Value().Length.HasValue())
    {
      firstChunkLength = (std::min)(firstChunkLength, options.Range.Value().Length.Value());
    }

    DownloadFileOptions firstChunkOptions;
    firstChunkOptions.Range = options.Range;
    firstChunkOptions.ValidationOptions = options.ValidationOptions;
    if (firstChunkOptions.Range.HasValue())
    {
      firstChunkOptions.Range.Value().Length = firstChunkLength;
    }

    auto firstChunk = Download(firstChunkOptions, context);
    const Azure::ETag etag = firstChunk.Value.Details.ETag;

    int64_t fileSize;
    int64_t fileRangeSize;
    if (firstChunkOptions.Range.HasValue())
    {
      fileSize = firstChunk.Value.FileSize;
      fileRangeSize = fileSize - firstChunkOffset;
      if (options.Range.Value().Length.HasValue())
      {
        fileRangeSize = (std::min)(fileRangeSize, options.Range.Value().Length.Value());
      }
    }
    else
    {
      fileSize = firstChunk.Value.BodyStream->Length();
      fileRangeSize = fileSize;
    }
    firstChunkLength = (std::min)(firstChunkLength, fileRangeSize);

    if (static_cast<uint64_t>(fileRangeSize) > (std::numeric_limits<size_t>::max)()
        || static_cast<size_t>(fileRangeSize) > bufferSize)
    {
      throw Azure::Core::RequestFailedException(
          "Buffer is not big enough, file range size is " + std::to_string(fileRangeSize) + ".");
    }

    auto returnTypeConverter = [](Azure::Response<Models::DownloadFileResult>& response) {
      Models::DownloadFileToResult ret;
      ret.FileSize = response.Value.FileSize;
      ret.HttpHeaders = std::move(response.Value.HttpHeaders);
      ret.Details = std::move(response.Value.Details);
      return Azure::Response<Models::DownloadFileToResult>(
          std::move(ret), std::move(response.RawResponse));
    };

    Azure::Nullable<Azure::Response<Models::DownloadFileResult>> lastChunkResponse;
    auto downloadChunkFunc
        = [&](int64_t offset, int64_t length, int64_t chunkId, int64_t numChunks) {
            DownloadFileOptions chunkOptions;
            chunkOptions.Range = Core::Http::HttpRange();
            chunkOptions.Range.Value().Offset = offset;
            chunkOptions.Range.Value().Length = length;
            chunkOptions.ValidationOptions = options.ValidationOptions;
            auto chunk = Download(chunkOptions, context);
            int64_t bytesRead = chunk.Value.BodyStream->ReadToCount(
                buffer + (offset - firstChunkOffset),
                static_cast<size_t>(chunkOptions.Range.Value().Length.Value()),
                context);
            if (bytesRead != chunkOptions.Range.Value().Length.Value())
            {
              throw Azure::Core::RequestFailedException("Error when reading body stream.");
            }
            if (chunk.Value.Details.ETag != etag)
            {
              throw Azure::Core::RequestFailedException(
                  "File was modified in the middle of download.");
            }

            if (chunkId == numChunks - 1)
            {
              lastChunkResponse = std::move(chunk);
            }
          };

    int64_t remainingOffset = firstChunkOffset + firstChunkLength;
    int64_t remainingSize = fileRangeSize - firstChunkLength;

    std::future<void> remainingDownload;
    if (remainingSize > 0 && options.TransferOptions.Concurrency > 1)
    {
      const int remainingConcurrency = options.TransferOptions.Concurrency - 1;
      remainingDownload = std::async(std::launch::async, [&, remainingConcurrency]() {
        _internal::ConcurrentTransfer(
            remainingOffset,
            remainingSize,
            options.TransferOptions.ChunkSize,
            remainingConcurrency,
            downloadChunkFunc);
      });
    }

    int64_t bytesRead = firstChunk.Value.BodyStream->ReadToCount(
        buffer, static_cast<size_t>(firstChunkLength), context);
    if (bytesRead != firstChunkLength)
    {
      throw Azure::Core::RequestFailedException("Error when reading body stream.");
    }
    firstChunk.Value.BodyStream.reset();

    if (remainingDownload.valid())
    {
      remainingDownload.get();
    }
    else if (remainingSize > 0)
    {
      _internal::ConcurrentTransfer(
          remainingOffset,
          remainingSize,
          options.TransferOptions.ChunkSize,
          options.TransferOptions.Concurrency,
          downloadChunkFunc);
    }

    auto ret = lastChunkResponse.HasValue() ? returnTypeConverter(lastChunkResponse.Value())
                                            : returnTypeConverter(firstChunk);
    ret.Value.ContentRange.Offset = firstChunkOffset;
    ret.Value.ContentRange.Length = fileRangeSize;
    return ret;
  }

  Azure::Response<Models::DownloadFileToResult> ShareFileClient::DownloadTo(
      const std::string& fileName,
      const DownloadFileToOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "DownloadTo");
    // Just start downloading using an initial chunk. If it's a small file, we'll get the whole
    // thing in one shot. If it's a large file, we'll get its full size in Content-Range and can
    // keep downloading it in chunks.
    int64_t firstChunkOffset = options.Range.HasValue() ? options.Range.Value().Offset : 0;
    int64_t firstChunkLength = options.TransferOptions.InitialChunkSize;
    if (options.Range.HasValue() && options.Range.Value().Length.HasValue())
    {
      firstChunkLength = (std::min)(firstChunkLength, options.Range.Value().Length.Value());
    }

    DownloadFileOptions firstChunkOptions;
    firstChunkOptions.Range = options.Range;
    firstChunkOptions.ValidationOptions = options.ValidationOptions;
    if (firstChunkOptions.Range.HasValue())
    {
      firstChunkOptions.Range.Value().Length = firstChunkLength;
    }

    auto firstChunk = Download(firstChunkOptions, context);
    const Azure::ETag etag = firstChunk.Value.Details.ETag;

    int64_t fileSize;
    int64_t fileRangeSize;
    if (firstChunkOptions.Range.HasValue())
    {
      fileSize = firstChunk.Value.FileSize;
      fileRangeSize = fileSize - firstChunkOffset;
      if (options.Range.Value().Length.HasValue())
      {
        fileRangeSize = (std::min)(fileRangeSize, options.Range.Value().Length.Value());
      }
    }
    else
    {
      fileSize = firstChunk.Value.BodyStream->Length();
      fileRangeSize = fileSize;
    }
    firstChunkLength = (std::min)(firstChunkLength, fileRangeSize);

    auto bodyStreamToFile = [](Azure::Core::IO::BodyStream& stream,
                               _internal::FileWriter& fileWriter,
                               int64_t offset,
                               int64_t length,
                               const Azure::Core::Context& context) {
      constexpr size_t bufferSize = 4 * 1024 * 1024;
      std::vector<uint8_t> buffer(bufferSize);
      while (length > 0)
      {
        size_t readSize = static_cast<size_t>(std::min<int64_t>(bufferSize, length));
        size_t bytesRead = stream.ReadToCount(buffer.data(), readSize, context);
        if (bytesRead != readSize)
        {
          throw Azure::Core::RequestFailedException("Error when reading body stream.");
        }
        fileWriter.Write(buffer.data(), bytesRead, offset);
        length -= bytesRead;
        offset += bytesRead;
      }
    };

    _internal::FileWriter fileWriter(fileName);

    auto returnTypeConverter = [](Azure::Response<Models::DownloadFileResult>& response) {
      Models::DownloadFileToResult ret;
      ret.FileSize = response.Value.FileSize;
      ret.HttpHeaders = std::move(response.Value.HttpHeaders);
      ret.Details = std::move(response.Value.Details);
      return Azure::Response<Models::DownloadFileToResult>(
          std::move(ret), std::move(response.RawResponse));
    };

    Azure::Nullable<Azure::Response<Models::DownloadFileResult>> lastChunkResponse;
    auto downloadChunkFunc
        = [&](int64_t offset, int64_t length, int64_t chunkId, int64_t numChunks) {
            DownloadFileOptions chunkOptions;
            chunkOptions.Range = Core::Http::HttpRange();
            chunkOptions.Range.Value().Offset = offset;
            chunkOptions.Range.Value().Length = length;
            chunkOptions.ValidationOptions = options.ValidationOptions;
            auto chunk = Download(chunkOptions, context);
            if (chunk.Value.Details.ETag != etag)
            {
              throw Azure::Core::RequestFailedException(
                  "File was modified in the middle of download.");
            }
            bodyStreamToFile(
                *(chunk.Value.BodyStream),
                fileWriter,
                offset - firstChunkOffset,
                chunkOptions.Range.Value().Length.Value(),
                context);

            if (chunkId == numChunks - 1)
            {
              lastChunkResponse = std::move(chunk);
            }
          };

    int64_t remainingOffset = firstChunkOffset + firstChunkLength;
    int64_t remainingSize = fileRangeSize - firstChunkLength;

    std::future<void> remainingDownload;
    if (remainingSize > 0 && options.TransferOptions.Concurrency > 1)
    {
      const int remainingConcurrency = options.TransferOptions.Concurrency - 1;
      remainingDownload = std::async(std::launch::async, [&, remainingConcurrency]() {
        _internal::ConcurrentTransfer(
            remainingOffset,
            remainingSize,
            options.TransferOptions.ChunkSize,
            remainingConcurrency,
            downloadChunkFunc);
      });
    }

    bodyStreamToFile(*(firstChunk.Value.BodyStream), fileWriter, 0, firstChunkLength, context);
    firstChunk.Value.BodyStream.reset();

    if (remainingDownload.valid())
    {
      remainingDownload.get();
    }
    else if (remainingSize > 0)
    {
      _internal::ConcurrentTransfer(
          remainingOffset,
          remainingSize,
          options.TransferOptions.ChunkSize,
          options.TransferOptions.Concurrency,
          downloadChunkFunc);
    }

    auto ret = lastChunkResponse.HasValue() ? returnTypeConverter(lastChunkResponse.Value())
                                            : returnTypeConverter(firstChunk);
    ret.Value.ContentRange.Offset = firstChunkOffset;
    ret.Value.ContentRange.Length = fileRangeSize;
    return ret;
  }

  Azure::Response<Models::UploadFileFromResult> ShareFileClient::UploadFrom(
      const uint8_t* buffer,
      size_t bufferSize,
      const UploadFileFromOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "UploadFrom");
    _detail::FileClientCreateFileOptions protocolLayerOptions;
    protocolLayerOptions.XMsFileAttributes
        = _detail::ToNullableFileAttributes(options.SmbProperties.Attributes);

    if (options.SmbProperties.CreatedOn.HasValue())
    {
      protocolLayerOptions.XMsFileCreationTime = options.SmbProperties.CreatedOn.Value().ToString(
          Azure::DateTime::DateFormat::Rfc3339, DateTime::TimeFractionFormat::AllDigits);
    }

    if (options.SmbProperties.LastWrittenOn.HasValue())
    {
      protocolLayerOptions.XMsFileLastWriteTime
          = options.SmbProperties.LastWrittenOn.Value().ToString(
              Azure::DateTime::DateFormat::Rfc3339, DateTime::TimeFractionFormat::AllDigits);
    }

    if (options.SmbProperties.ChangedOn.HasValue())
    {
      protocolLayerOptions.XMsFileChangeTime = options.SmbProperties.ChangedOn.Value().ToString(
          Azure::DateTime::DateFormat::Rfc3339, DateTime::TimeFractionFormat::AllDigits);
    }
    if (options.FilePermission.HasValue())
    {
      protocolLayerOptions.XMsFilePermission = _detail::ToNonEmptyNullable(options.FilePermission);
    }
    else if (options.SmbProperties.PermissionKey.HasValue())
    {
      protocolLayerOptions.XMsFilePermissionKey
          = _detail::ToNonEmptyNullable(options.SmbProperties.PermissionKey);
    }

    if (!options.HttpHeaders.ContentType.empty())
    {
      protocolLayerOptions.XMsContentType = options.HttpHeaders.ContentType;
    }
    if (!options.HttpHeaders.ContentEncoding.empty())
    {
      protocolLayerOptions.XMsContentEncoding = options.HttpHeaders.ContentEncoding;
    }
    if (!options.HttpHeaders.ContentLanguage.empty())
    {
      protocolLayerOptions.XMsContentLanguage = options.HttpHeaders.ContentLanguage;
    }
    if (!options.HttpHeaders.CacheControl.empty())
    {
      protocolLayerOptions.XMsCacheControl = options.HttpHeaders.CacheControl;
    }
    if (!options.HttpHeaders.ContentDisposition.empty())
    {
      protocolLayerOptions.XMsContentDisposition = options.HttpHeaders.ContentDisposition;
    }
    if (!options.HttpHeaders.ContentHash.Value.empty())
    {
      AZURE_ASSERT_MSG(
          options.HttpHeaders.ContentHash.Algorithm == HashAlgorithm::Md5,
          "This operation only supports MD5 content hash.");
      protocolLayerOptions.XMsContentMd5 = options.HttpHeaders.ContentHash.Value;
    }
    protocolLayerOptions.Metadata = _detail::ToGeneratedMetadata(options.Metadata);
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    protocolLayerOptions.XMsFilePermissionFormat
        = _detail::ToNullableEnum<_detail::Models::FilePermissionFormat>(
            options.FilePermissionFormat);
    if (options.PosixProperties.FileMode.HasValue())
    {
      protocolLayerOptions.XMsMode = options.PosixProperties.FileMode.Value().ToOctalFileMode();
    }
    protocolLayerOptions.XMsOwner = options.PosixProperties.Owner;
    protocolLayerOptions.XMsGroup = options.PosixProperties.Group;
    protocolLayerOptions.XMsFileFileType = _detail::ToNullableEnum<_detail::Models::NfsFileType>(
        options.PosixProperties.NfsFileType);

    auto createResult = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .CreateFile(static_cast<std::int64_t>(bufferSize), protocolLayerOptions, context);
    });

    auto uploadPageFunc = [&](int64_t offset, int64_t length, int64_t chunkId, int64_t numChunks) {
      (void)chunkId;
      (void)numChunks;
      // TODO: Investigate changing lambda parameters to be size_t, unless they need to be int64_t
      // for some reason.
      Azure::Core::IO::MemoryBodyStream contentStream(buffer + offset, static_cast<size_t>(length));
      UploadFileRangeOptions uploadRangeOptions;
      if (options.SmbProperties.LastWrittenOn.HasValue())
      {
        uploadRangeOptions.FileLastWrittenMode
            = Azure::Storage::Files::Shares::Models::FileLastWrittenMode::Preserve;
      }
      uploadRangeOptions.ValidationOptions = options.ValidationOptions;
      UploadRange(offset, contentStream, uploadRangeOptions, context);
    };

    int64_t chunkSize = options.TransferOptions.ChunkSize;
    if (bufferSize < static_cast<size_t>(options.TransferOptions.SingleUploadThreshold))
    {
      chunkSize = bufferSize;
    }

    if (bufferSize > 0)
    {
      _internal::ConcurrentTransfer(
          0, bufferSize, chunkSize, options.TransferOptions.Concurrency, uploadPageFunc);
    }

    Models::UploadFileFromResult result;
    result.IsServerEncrypted = createResult.Value.RequestServerEncrypted.ValueOr(false);
    return Azure::Response<Models::UploadFileFromResult>(
        std::move(result), std::move(createResult.RawResponse));
  }

  Azure::Response<Models::UploadFileFromResult> ShareFileClient::UploadFrom(
      const std::string& fileName,
      const UploadFileFromOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "UploadFrom");
    _internal::FileReader fileReader(fileName);

    _detail::FileClientCreateFileOptions protocolLayerOptions;
    protocolLayerOptions.XMsFileAttributes
        = _detail::ToNullableFileAttributes(options.SmbProperties.Attributes);

    if (options.SmbProperties.CreatedOn.HasValue())
    {
      protocolLayerOptions.XMsFileCreationTime = options.SmbProperties.CreatedOn.Value().ToString(
          Azure::DateTime::DateFormat::Rfc3339, DateTime::TimeFractionFormat::AllDigits);
    }

    if (options.SmbProperties.LastWrittenOn.HasValue())
    {
      protocolLayerOptions.XMsFileLastWriteTime
          = options.SmbProperties.LastWrittenOn.Value().ToString(
              Azure::DateTime::DateFormat::Rfc3339, DateTime::TimeFractionFormat::AllDigits);
    }

    if (options.SmbProperties.ChangedOn.HasValue())
    {
      protocolLayerOptions.XMsFileChangeTime = options.SmbProperties.ChangedOn.Value().ToString(
          Azure::DateTime::DateFormat::Rfc3339, DateTime::TimeFractionFormat::AllDigits);
    }
    if (options.FilePermission.HasValue())
    {
      protocolLayerOptions.XMsFilePermission = _detail::ToNonEmptyNullable(options.FilePermission);
    }
    else if (options.SmbProperties.PermissionKey.HasValue())
    {
      protocolLayerOptions.XMsFilePermissionKey
          = _detail::ToNonEmptyNullable(options.SmbProperties.PermissionKey);
    }

    if (!options.HttpHeaders.ContentType.empty())
    {
      protocolLayerOptions.XMsContentType = options.HttpHeaders.ContentType;
    }
    if (!options.HttpHeaders.ContentEncoding.empty())
    {
      protocolLayerOptions.XMsContentEncoding = options.HttpHeaders.ContentEncoding;
    }
    if (!options.HttpHeaders.ContentLanguage.empty())
    {
      protocolLayerOptions.XMsContentLanguage = options.HttpHeaders.ContentLanguage;
    }
    if (!options.HttpHeaders.CacheControl.empty())
    {
      protocolLayerOptions.XMsCacheControl = options.HttpHeaders.CacheControl;
    }
    if (!options.HttpHeaders.ContentDisposition.empty())
    {
      protocolLayerOptions.XMsContentDisposition = options.HttpHeaders.ContentDisposition;
    }
    if (!options.HttpHeaders.ContentHash.Value.empty())
    {
      AZURE_ASSERT_MSG(
          options.HttpHeaders.ContentHash.Algorithm == HashAlgorithm::Md5,
          "This operation only supports MD5 content hash.");
      protocolLayerOptions.XMsContentMd5 = options.HttpHeaders.ContentHash.Value;
    }
    protocolLayerOptions.Metadata = _detail::ToGeneratedMetadata(options.Metadata);
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    protocolLayerOptions.XMsFilePermissionFormat
        = _detail::ToNullableEnum<_detail::Models::FilePermissionFormat>(
            options.FilePermissionFormat);
    if (options.PosixProperties.FileMode.HasValue())
    {
      protocolLayerOptions.XMsMode = options.PosixProperties.FileMode.Value().ToOctalFileMode();
    }
    protocolLayerOptions.XMsOwner = options.PosixProperties.Owner;
    protocolLayerOptions.XMsGroup = options.PosixProperties.Group;
    protocolLayerOptions.XMsFileFileType = _detail::ToNullableEnum<_detail::Models::NfsFileType>(
        options.PosixProperties.NfsFileType);

    auto createResult = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .CreateFile(fileReader.GetFileSize(), protocolLayerOptions, context);
    });

    auto uploadPageFunc = [&](int64_t offset, int64_t length, int64_t chunkId, int64_t numChunks) {
      (void)chunkId;
      (void)numChunks;
      Azure::Core::IO::_internal::RandomAccessFileBodyStream contentStream(
          fileReader.GetHandle(), offset, length);
      UploadFileRangeOptions uploadRangeOptions;
      if (options.SmbProperties.LastWrittenOn.HasValue())
      {
        uploadRangeOptions.FileLastWrittenMode
            = Azure::Storage::Files::Shares::Models::FileLastWrittenMode::Preserve;
      }
      uploadRangeOptions.ValidationOptions = options.ValidationOptions;
      UploadRange(offset, contentStream, uploadRangeOptions, context);
    };

    const int64_t fileSize = fileReader.GetFileSize();
    int64_t chunkSize = options.TransferOptions.ChunkSize;
    if (fileSize < options.TransferOptions.SingleUploadThreshold)
    {
      chunkSize = fileSize;
    }

    if (fileSize > 0)
    {
      _internal::ConcurrentTransfer(
          0, fileSize, chunkSize, options.TransferOptions.Concurrency, uploadPageFunc);
    }

    Models::UploadFileFromResult result;
    result.IsServerEncrypted = createResult.Value.RequestServerEncrypted.ValueOr(false);
    return Azure::Response<Models::UploadFileFromResult>(
        std::move(result), std::move(createResult.RawResponse));
  }

  Azure::Response<Models::UploadFileRangeFromUriResult> ShareFileClient::UploadRangeFromUri(
      int64_t destinationOffset,
      const std::string& sourceUri,
      const Azure::Core::Http::HttpRange& sourceRange,
      const UploadFileRangeFromUriOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "UploadRangeFromUri");
    AZURE_ASSERT_MSG(sourceRange.Length.HasValue(), "Source length cannot be null.");
    int64_t rangeLength = sourceRange.Length.Value();

    const std::string range = std::string("bytes=") + std::to_string(destinationOffset)
        + std::string("-") + std::to_string(destinationOffset + rangeLength - 1);
    _detail::FileClientUploadRangeFromUrlFileOptions protocolLayerOptions;
    protocolLayerOptions.XMsLeaseId = options.AccessConditions.LeaseId;
    protocolLayerOptions.XMsFileLastWriteTime
        = _detail::ToNullableEnum<_detail::Models::FileLastWrittenMode>(
            options.FileLastWrittenMode);
    if (options.TransactionalContentHash.HasValue())
    {
      AZURE_ASSERT_MSG(
          options.TransactionalContentHash.Value().Algorithm == HashAlgorithm::Crc64,
          "This operation only supports CRC64 content hash.");
      protocolLayerOptions.XMsSourceContentCrc64 = options.TransactionalContentHash.Value().Value;
    }
    if (options.SourceAccessCondition.IfMatchContentHash.HasValue())
    {
      AZURE_ASSERT_MSG(
          options.SourceAccessCondition.IfMatchContentHash.Value().Algorithm
              == HashAlgorithm::Crc64,
          "This operation only supports CRC64 Source-If-Match condition.");
      protocolLayerOptions.XMsSourceIfMatchCrc64
          = options.SourceAccessCondition.IfMatchContentHash.Value().Value;
    }
    if (options.SourceAccessCondition.IfNoneMatchContentHash.HasValue())
    {
      AZURE_ASSERT_MSG(
          options.SourceAccessCondition.IfNoneMatchContentHash.Value().Algorithm
              == HashAlgorithm::Crc64,
          "This operation only supports CRC64 Source-If-None-Match condition.");
      protocolLayerOptions.XMsSourceIfNoneMatchCrc64
          = options.SourceAccessCondition.IfNoneMatchContentHash.Value().Value;
    }
    protocolLayerOptions.XMsSourceRange = std::string("bytes=") + std::to_string(sourceRange.Offset)
        + std::string("-") + std::to_string(sourceRange.Offset + sourceRange.Length.Value() - 1);
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsSourceAllowTrailingDot = m_clientConfiguration.AllowSourceTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    if (!options.SourceAuthorization.empty())
    {
      protocolLayerOptions.XMsCopySourceAuthorization = options.SourceAuthorization;
    }

    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .UploadRangeFromUrlFile(
              range,
              sourceUri,
              _detail::Models::FileRangeWriteFromUrlType::Update,
              0,
              protocolLayerOptions,
              context);
    });
    Models::UploadFileRangeFromUriResult ret;
    ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
    ret.LastModified = response.Value.LastModified.ValueOr(DateTime());
    ret.TransactionalContentHash
        = _detail::DecodeContentHash(response.Value.ContentCrc64, HashAlgorithm::Crc64);
    ret.IsServerEncrypted = response.Value.RequestServerEncrypted.ValueOr(false);
    return Azure::Response<Models::UploadFileRangeFromUriResult>(
        std::move(ret), std::move(response.RawResponse));
  }

  Azure::Response<Models::CreateFileSymbolicLinkResult> ShareFileClient::CreateSymbolicLink(
      const std::string& linkText,
      const CreateSymbolicLinkOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "CreateSymbolicLink");
    _detail::FileClientCreateSymbolicLinkFileOptions protocolLayerOptions;
    if (options.CreatedOn.HasValue())
    {
      protocolLayerOptions.XMsFileCreationTime = options.CreatedOn.Value().ToString(
          Azure::DateTime::DateFormat::Rfc3339, DateTime::TimeFractionFormat::AllDigits);
    }

    if (options.LastWrittenOn.HasValue())
    {
      protocolLayerOptions.XMsFileLastWriteTime = options.LastWrittenOn.Value().ToString(
          Azure::DateTime::DateFormat::Rfc3339, DateTime::TimeFractionFormat::AllDigits);
    }

    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    protocolLayerOptions.XMsOwner = options.Owner;
    protocolLayerOptions.XMsGroup = options.Group;
    protocolLayerOptions.Metadata = _detail::ToGeneratedMetadata(options.Metadata);
    protocolLayerOptions.XMsLeaseId = options.AccessConditions.LeaseId;

    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .CreateSymbolicLinkFile(linkText, protocolLayerOptions, context);
    });

    Models::CreateFileSymbolicLinkResult ret;
    ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
    ret.SmbProperties = _detail::ToPublicSmbProperties(
        {},
        {},
        std::move(response.Value.FileCreationTime),
        std::move(response.Value.FileLastWriteTime),
        std::move(response.Value.FileChangeTime),
        std::move(response.Value.FileId),
        std::move(response.Value.FileParentId));
    ret.LastModified = response.Value.LastModified.ValueOr(DateTime());
    if (response.Value.FileMode.HasValue())
    {
      ret.PosixProperties.FileMode
          = Models::NfsFileMode::ParseOctalFileMode(response.Value.FileMode.Value());
    }
    ret.PosixProperties.Owner = std::move(response.Value.Owner);
    ret.PosixProperties.Group = std::move(response.Value.Group);
    ret.PosixProperties.NfsFileType
        = _detail::ToNullableEnum<Models::NfsFileType>(response.Value.NfsFileType);
    return Azure::Response<Models::CreateFileSymbolicLinkResult>(
        std::move(ret), std::move(response.RawResponse));
  }

  Azure::Response<Models::GetFileSymbolicLinkResult> ShareFileClient::GetSymbolicLink(
      const GetSymbolicLinkOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "GetSymbolicLink");
    (void)options;
    _detail::FileClientGetSymbolicLinkFileOptions protocolLayerOptions;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .GetSymbolicLinkFile(protocolLayerOptions, context);
    });

    Models::GetFileSymbolicLinkResult ret;
    ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
    ret.LastModified = response.Value.LastModified.ValueOr(DateTime());
    ret.LinkText = std::move(response.Value.LinkText);
    return Azure::Response<Models::GetFileSymbolicLinkResult>(
        std::move(ret), std::move(response.RawResponse));
  }

  Azure::Response<Models::CreateFileHardLinkResult> ShareFileClient::CreateHardLink(
      const std::string& targetFile,
      const CreateHardLinkOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "CreateHardLink");
    _detail::FileClientCreateHardLinkFileOptions protocolLayerOptions;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    protocolLayerOptions.XMsLeaseId = options.AccessConditions.LeaseId;

    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .CreateHardLinkFile(targetFile, protocolLayerOptions, context);
    });

    Models::CreateFileHardLinkResult ret;
    ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
    ret.SmbProperties = _detail::ToPublicSmbProperties(
        {},
        {},
        std::move(response.Value.FileCreationTime),
        std::move(response.Value.FileLastWriteTime),
        std::move(response.Value.FileChangeTime),
        std::move(response.Value.FileId),
        std::move(response.Value.FileParentId));
    ret.LastModified = response.Value.LastModified.ValueOr(DateTime());
    if (response.Value.FileMode.HasValue())
    {
      ret.PosixProperties.FileMode
          = Models::NfsFileMode::ParseOctalFileMode(response.Value.FileMode.Value());
    }
    ret.PosixProperties.Owner = std::move(response.Value.Owner);
    ret.PosixProperties.Group = std::move(response.Value.Group);
    ret.PosixProperties.NfsFileType
        = _detail::ToNullableEnum<Models::NfsFileType>(response.Value.NfsFileType);
    ret.PosixProperties.LinkCount = response.Value.LinkCount;
    return Azure::Response<Models::CreateFileHardLinkResult>(
        std::move(ret), std::move(response.RawResponse));
  }

  Azure::Response<Models::GetFileLinksResult> ShareFileClient::GetFileLinks(
      const GetFileLinksOptions& options,
      const Azure::Core::Context& context) const
  {
    if (!m_fileId.HasValue())
    {
      throw std::logic_error("GetFileLinks requires a file ID-addressed client.");
    }

    _detail::FileClientGetHardLinksFileOptions protocolLayerOptions;
    protocolLayerOptions.XMsLeaseId = options.AccessConditions.LeaseId;
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareFileUrl, m_pipeline)
          .GetHardLinksFile(protocolLayerOptions, context);
    });

    Models::GetFileLinksResult result;
    auto& properties = result.Properties;
    properties.CopyCompletedOn = std::move(response.Value.CopyCompletionTime);
    properties.CopyId = std::move(response.Value.CopyId);
    properties.CopyProgress = std::move(response.Value.CopyProgress);
    properties.CopySource = std::move(response.Value.CopySource);
    properties.CopyStatus = _detail::ToNullableEnum<Models::CopyStatus>(response.Value.CopyStatus);
    properties.CopyStatusDescription = std::move(response.Value.CopyStatusDescription);
    properties.ETag = response.Value.Etag.ValueOr(Azure::ETag());
    properties.FileSize = response.Value.FileContentLength;
    properties.LastModified = response.Value.LastModified.ValueOr(DateTime());
    properties.SmbProperties = _detail::ToPublicSmbProperties(
        std::move(response.Value.FilePermissionKey),
        std::move(response.Value.FileAttributes),
        std::move(response.Value.FileCreationTime),
        std::move(response.Value.FileLastWriteTime),
        std::move(response.Value.FileChangeTime),
        std::move(response.Value.FileId),
        std::move(response.Value.FileParentId));
    properties.HttpHeaders.ContentType = response.Value.FileContentType.ValueOr(std::string());
    properties.HttpHeaders.ContentEncoding
        = response.Value.FileContentEncoding.ValueOr(std::string());
    properties.HttpHeaders.CacheControl = response.Value.FileCacheControl.ValueOr(std::string());
    properties.HttpHeaders.ContentDisposition
        = response.Value.FileContentDisposition.ValueOr(std::string());
    properties.HttpHeaders.ContentLanguage
        = response.Value.FileContentLanguage.ValueOr(std::string());
    properties.HttpHeaders.ContentHash
        = _detail::DecodeContentHash(response.Value.FileContentMd5, HashAlgorithm::Md5);
    if (response.Value.Metadata.HasValue())
    {
      properties.Metadata = std::move(response.Value.Metadata.Value());
    }
    properties.IsServerEncrypted = response.Value.ServerEncrypted.ValueOr(false);
    properties.LeaseDuration = _detail::ToNullableEnumFromString<Models::LeaseDurationType>(
        response.Value.LeaseDuration);
    properties.LeaseState
        = _detail::ToNullableEnumFromString<Models::LeaseState>(response.Value.LeaseState);
    properties.LeaseStatus
        = _detail::ToNullableEnumFromString<Models::LeaseStatus>(response.Value.LeaseStatus);
    properties.FileName = std::move(response.Value.FileName);
    properties.PosixProperties.Owner = std::move(response.Value.Owner);
    properties.PosixProperties.Group = std::move(response.Value.Group);
    properties.PosixProperties.LinkCount = response.Value.LinkCount;
    properties.PosixProperties.NfsFileType
        = _detail::ToNullableEnum<Models::NfsFileType>(response.Value.NfsFileType);
    if (response.Value.FileMode.HasValue())
    {
      properties.PosixProperties.FileMode
          = Models::NfsFileMode::ParseOctalFileMode(response.Value.FileMode.Value());
    }

    result.Links.reserve(response.Value.HardLinks.size());
    for (auto& hardLink : response.Value.HardLinks)
    {
      Models::FileLink link;
      link.Name = _detail::DecodeStringEncoded(std::move(hardLink.FileName));
      link.ParentId = std::move(hardLink.ParentId);
      result.Links.emplace_back(std::move(link));
    }
    return Azure::Response<Models::GetFileLinksResult>(
        std::move(result), std::move(response.RawResponse));
  }
}}}} // namespace Azure::Storage::Files::Shares
