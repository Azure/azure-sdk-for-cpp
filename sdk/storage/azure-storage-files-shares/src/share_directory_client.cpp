// Copyright (c) Microsoft Corporation.
// Licensed under the MIT License.

#include "azure/storage/files/shares/share_directory_client.hpp"

#include "azure/storage/files/shares/share_constants.hpp"
#include "azure/storage/files/shares/share_file_client.hpp"
#include "private/package_version.hpp"
#include "private/share_model_conversions.hpp"

#include <azure/core/credentials/credentials.hpp>
#include <azure/core/http/policies/policy.hpp>
#include <azure/storage/common/crypt.hpp>
#include <azure/storage/common/internal/constants.hpp>
#include <azure/storage/common/internal/shared_key_policy.hpp>
#include <azure/storage/common/internal/storage_pipeline.hpp>
#include <azure/storage/common/storage_common.hpp>
#include <azure/storage/common/storage_exception.hpp>

namespace Azure { namespace Storage { namespace Files { namespace Shares {

  std::string ShareDirectoryClient::GetFileId() const { return m_fileId.ValueOr(std::string()); }

  ShareDirectoryClient ShareDirectoryClient::CreateFromConnectionString(
      const std::string& connectionString,
      const std::string& shareName,
      const std::string& directoryName,
      const ShareClientOptions& options)
  {
    auto parsedConnectionString = _internal::ParseConnectionString(connectionString);
    auto directoryUrl = std::move(parsedConnectionString.FileServiceUrl);
    directoryUrl.AppendPath(_internal::UrlEncodePath(shareName));
    directoryUrl.AppendPath(_internal::UrlEncodePath(directoryName));

    if (parsedConnectionString.KeyCredential)
    {
      return ShareDirectoryClient(
          directoryUrl.GetAbsoluteUrl(), parsedConnectionString.KeyCredential, options);
    }
    else
    {
      return ShareDirectoryClient(directoryUrl.GetAbsoluteUrl(), options);
    }
  }

  ShareDirectoryClient::ShareDirectoryClient(
      Core::Url shareDirectoryUrl,
      std::shared_ptr<Core::Http::_internal::HttpPipeline> pipeline,
      _detail::ShareClientConfiguration clientConfiguration)
      : m_shareDirectoryUrl(std::move(shareDirectoryUrl)),
        m_fileId(_detail::GetFileIdFromUrl(m_shareDirectoryUrl)), m_pipeline(std::move(pipeline)),
        m_clientConfiguration(std::move(clientConfiguration))
  {
  }

  ShareDirectoryClient::ShareDirectoryClient(
      const std::string& shareDirectoryUrl,
      std::shared_ptr<StorageSharedKeyCredential> credential,
      const ShareClientOptions& options)
      : m_shareDirectoryUrl(shareDirectoryUrl)
  {
    m_fileId = _detail::GetFileIdFromUrl(m_shareDirectoryUrl);
    m_clientConfiguration.AllowTrailingDot = options.AllowTrailingDot;
    m_clientConfiguration.AllowSourceTrailingDot = options.AllowSourceTrailingDot;
    m_clientConfiguration.ShareTokenIntent = options.ShareTokenIntent;
    m_clientConfiguration.UploadValidationOptions = options.UploadValidationOptions;
    m_clientConfiguration.DownloadValidationOptions = options.DownloadValidationOptions;

    _internal::BuildStoragePipelineOptions pipelineOptions;
    pipelineOptions.PackageName = _internal::FileServicePackageName;
    pipelineOptions.PackageVersion = _detail::PackageVersion::ToString();
    pipelineOptions.PrimaryHost = m_shareDirectoryUrl.GetHost();
    pipelineOptions.ApiVersion = options.ApiVersion;
    pipelineOptions.SharedKeyAuthPolicy = std::make_unique<_internal::SharedKeyPolicy>(credential);

    m_pipeline = std::make_shared<Azure::Core::Http::_internal::HttpPipeline>(
        _internal::BuildHttpPipelinePolicies(options, std::move(pipelineOptions)));
  }

  ShareDirectoryClient::ShareDirectoryClient(
      const std::string& shareDirectoryUrl,
      std::shared_ptr<const Core::Credentials::TokenCredential> credential,
      const ShareClientOptions& options)
      : m_shareDirectoryUrl(shareDirectoryUrl)
  {
    m_fileId = _detail::GetFileIdFromUrl(m_shareDirectoryUrl);
    m_clientConfiguration.AllowTrailingDot = options.AllowTrailingDot;
    m_clientConfiguration.AllowSourceTrailingDot = options.AllowSourceTrailingDot;
    m_clientConfiguration.ShareTokenIntent = options.ShareTokenIntent;
    m_clientConfiguration.UploadValidationOptions = options.UploadValidationOptions;
    m_clientConfiguration.DownloadValidationOptions = options.DownloadValidationOptions;

    _internal::BuildStoragePipelineOptions pipelineOptions;
    pipelineOptions.PackageName = _internal::FileServicePackageName;
    pipelineOptions.PackageVersion = _detail::PackageVersion::ToString();
    pipelineOptions.PrimaryHost = m_shareDirectoryUrl.GetHost();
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

  ShareDirectoryClient::ShareDirectoryClient(
      const std::string& shareDirectoryUrl,
      const ShareClientOptions& options)
      : m_shareDirectoryUrl(shareDirectoryUrl)
  {
    m_fileId = _detail::GetFileIdFromUrl(m_shareDirectoryUrl);
    m_clientConfiguration.AllowTrailingDot = options.AllowTrailingDot;
    m_clientConfiguration.AllowSourceTrailingDot = options.AllowSourceTrailingDot;
    m_clientConfiguration.ShareTokenIntent = options.ShareTokenIntent;
    m_clientConfiguration.UploadValidationOptions = options.UploadValidationOptions;
    m_clientConfiguration.DownloadValidationOptions = options.DownloadValidationOptions;

    _internal::BuildStoragePipelineOptions pipelineOptions;
    pipelineOptions.PackageName = _internal::FileServicePackageName;
    pipelineOptions.PackageVersion = _detail::PackageVersion::ToString();
    pipelineOptions.PrimaryHost = m_shareDirectoryUrl.GetHost();
    pipelineOptions.ApiVersion = options.ApiVersion;

    m_pipeline = std::make_shared<Azure::Core::Http::_internal::HttpPipeline>(
        _internal::BuildHttpPipelinePolicies(options, std::move(pipelineOptions)));
  }

  ShareDirectoryClient ShareDirectoryClient::GetSubdirectoryClient(
      const std::string& subdirectoryName) const
  {
    _detail::AssertPathAddressed(m_fileId, "GetSubdirectoryClient");
    auto builder = m_shareDirectoryUrl;
    builder.AppendPath(_internal::UrlEncodePath(subdirectoryName));
    return ShareDirectoryClient(builder, m_pipeline, m_clientConfiguration);
  }

  ShareFileClient ShareDirectoryClient::GetFileClient(const std::string& fileName) const
  {
    _detail::AssertPathAddressed(m_fileId, "GetFileClient");
    auto builder = m_shareDirectoryUrl;
    builder.AppendPath(_internal::UrlEncodePath(fileName));
    return ShareFileClient(builder, m_pipeline, m_clientConfiguration);
  }

  ShareDirectoryClient ShareDirectoryClient::WithShareSnapshot(
      const std::string& shareSnapshot) const
  {
    ShareDirectoryClient newClient(*this);
    if (shareSnapshot.empty())
    {
      newClient.m_shareDirectoryUrl.RemoveQueryParameter(_detail::ShareSnapshotQueryParameter);
    }
    else
    {
      newClient.m_shareDirectoryUrl.AppendQueryParameter(
          _detail::ShareSnapshotQueryParameter, _internal::UrlEncodeQueryParameter(shareSnapshot));
    }
    return newClient;
  }

  Azure::Response<Models::CreateDirectoryResult> ShareDirectoryClient::Create(
      const CreateDirectoryOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "Create");
    _detail::FileClientCreateDirectoryOptions protocolLayerOptions;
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
    if (options.DirectoryPermission.HasValue())
    {
      protocolLayerOptions.XMsFilePermission
          = _detail::ToNonEmptyNullable(options.DirectoryPermission);
    }
    else if (options.SmbProperties.PermissionKey.HasValue())
    {
      protocolLayerOptions.XMsFilePermissionKey
          = _detail::ToNonEmptyNullable(options.SmbProperties.PermissionKey);
    }

    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    protocolLayerOptions.XMsFilePermissionFormat
        = _detail::ToNullableEnum<_detail::Models::FilePermissionFormat>(
            options.DirectoryPermissionFormat);
    if (options.PosixProperties.FileMode.HasValue())
    {
      protocolLayerOptions.XMsMode = options.PosixProperties.FileMode.Value().ToOctalFileMode();
    }
    protocolLayerOptions.XMsOwner = options.PosixProperties.Owner;
    protocolLayerOptions.XMsGroup = options.PosixProperties.Group;
    protocolLayerOptions.XMsFilePropertySemantics
        = _detail::ToNullableEnum<_detail::Models::FilePropertySemantics>(
            options.PropertySemantics);

    auto result = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareDirectoryUrl, m_pipeline)
          .CreateDirectory(protocolLayerOptions, context);
    });
    Models::CreateDirectoryResult ret;
    ret.Created = true;
    ret.ETag = result.Value.Etag.ValueOr(Azure::ETag());
    ret.IsServerEncrypted = result.Value.RequestServerEncrypted.ValueOr(false);
    ret.LastModified = result.Value.LastModified.ValueOr(DateTime());
    ret.SmbProperties = _detail::ToPublicSmbProperties(
        std::move(result.Value.FilePermissionKey),
        std::move(result.Value.FileAttributes),
        std::move(result.Value.FileCreationTime),
        std::move(result.Value.FileLastWriteTime),
        std::move(result.Value.FileChangeTime),
        std::move(result.Value.FileId),
        std::move(result.Value.FileParentId));
    if (result.Value.FileMode.HasValue())
    {
      ret.PosixProperties.FileMode
          = Models::NfsFileMode::ParseOctalFileMode(result.Value.FileMode.Value());
    }
    ret.PosixProperties.Owner = std::move(result.Value.Owner);
    ret.PosixProperties.Group = std::move(result.Value.Group);
    ret.PosixProperties.NfsFileType
        = _detail::ToNullableEnum<Models::NfsFileType>(result.Value.NfsFileType);
    return Azure::Response<Models::CreateDirectoryResult>(
        std::move(ret), std::move(result.RawResponse));
  }

  Azure::Response<Models::CreateDirectoryResult> ShareDirectoryClient::CreateIfNotExists(
      const CreateDirectoryOptions& options,
      const Azure::Core::Context& context) const

  {
    _detail::AssertPathAddressed(m_fileId, "CreateIfNotExists");
    try
    {
      return Create(options, context);
    }
    catch (StorageException& e)
    {
      if (e.ErrorCode == _detail::ResourceAlreadyExists)
      {
        Models::CreateDirectoryResult ret;
        ret.Created = false;
        return Azure::Response<Models::CreateDirectoryResult>(
            std::move(ret), std::move(e.RawResponse));
      }
      throw;
    }
  }
  Azure::Response<ShareFileClient> ShareDirectoryClient::RenameFile(
      const std::string& fileName,
      const std::string& destinationFilePath,
      const RenameFileOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "RenameFile");
    auto sourceFileUrl = m_shareDirectoryUrl;
    sourceFileUrl.AppendPath(_internal::UrlEncodePath(fileName));

    const std::string& currentPath = m_shareDirectoryUrl.GetPath();
    std::string destinationFileShare = currentPath.substr(0, currentPath.find('/'));
    auto destinationFileUrl = m_shareDirectoryUrl;
    destinationFileUrl.SetPath(_internal::UrlEncodePath(destinationFileShare));
    destinationFileUrl.AppendPath(_internal::UrlEncodePath(destinationFilePath));

    _detail::FileClientRenameFileOptions protocolLayerOptions;
    protocolLayerOptions.XMsFileRenameReplaceIfExists = options.ReplaceIfExists;
    protocolLayerOptions.XMsFileRenameIgnoreReadonly = options.IgnoreReadOnly;
    protocolLayerOptions.XMsDestinationLeaseId = options.AccessConditions.LeaseId;
    protocolLayerOptions.XMsSourceLeaseId = options.SourceAccessConditions.LeaseId;
    protocolLayerOptions.XMsFileAttributes
        = _detail::ToNullableFileAttributes(options.SmbProperties.Attributes);
    protocolLayerOptions.Metadata = _detail::ToGeneratedMetadata(options.Metadata);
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
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsSourceAllowTrailingDot = m_clientConfiguration.AllowSourceTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    protocolLayerOptions.XMsContentType = options.ContentType;
    protocolLayerOptions.XMsFilePermissionFormat
        = _detail::ToNullableEnum<_detail::Models::FilePermissionFormat>(
            options.FilePermissionFormat);

    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(destinationFileUrl, m_pipeline)
          .RenameFile(sourceFileUrl.GetAbsoluteUrl(), protocolLayerOptions, context);
    });

    auto renamedFileClient = ShareFileClient(destinationFileUrl, m_pipeline, m_clientConfiguration);
    return Azure::Response<ShareFileClient>(
        std::move(renamedFileClient), std::move(response.RawResponse));
  }

  Azure::Response<ShareDirectoryClient> ShareDirectoryClient::RenameSubdirectory(
      const std::string& subdirectoryName,
      const std::string& destinationDirectoryPath,
      const RenameDirectoryOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "RenameSubdirectory");
    auto sourceDirectoryUrl = m_shareDirectoryUrl;
    sourceDirectoryUrl.AppendPath(_internal::UrlEncodePath(subdirectoryName));

    const std::string& currentPath = m_shareDirectoryUrl.GetPath();
    std::string destinationFileShare = currentPath.substr(0, currentPath.find('/'));
    auto destinationDirectoryUrl = m_shareDirectoryUrl;
    destinationDirectoryUrl.SetPath(_internal::UrlEncodePath(destinationFileShare));
    destinationDirectoryUrl.AppendPath(_internal::UrlEncodePath(destinationDirectoryPath));

    _detail::FileClientRenameDirectoryOptions protocolLayerOptions;
    protocolLayerOptions.XMsFileRenameReplaceIfExists = options.ReplaceIfExists;
    protocolLayerOptions.XMsFileRenameIgnoreReadonly = options.IgnoreReadOnly;
    protocolLayerOptions.XMsDestinationLeaseId = options.AccessConditions.LeaseId;
    protocolLayerOptions.XMsSourceLeaseId = options.SourceAccessConditions.LeaseId;
    protocolLayerOptions.XMsFileAttributes
        = _detail::ToNullableFileAttributes(options.SmbProperties.Attributes);
    protocolLayerOptions.Metadata = _detail::ToGeneratedMetadata(options.Metadata);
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
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsSourceAllowTrailingDot = m_clientConfiguration.AllowSourceTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    protocolLayerOptions.XMsFilePermissionFormat
        = _detail::ToNullableEnum<_detail::Models::FilePermissionFormat>(
            options.FilePermissionFormat);

    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(destinationDirectoryUrl, m_pipeline)
          .RenameDirectory(sourceDirectoryUrl.GetAbsoluteUrl(), protocolLayerOptions, context);
    });

    auto renamedSubdirectoryClient
        = ShareDirectoryClient(destinationDirectoryUrl, m_pipeline, m_clientConfiguration);
    return Azure::Response<ShareDirectoryClient>(
        std::move(renamedSubdirectoryClient), std::move(response.RawResponse));
  }

  Azure::Response<Models::DeleteDirectoryResult> ShareDirectoryClient::Delete(
      const DeleteDirectoryOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "Delete");
    (void)options;
    _detail::FileClientDeleteDirectoryOptions protocolLayerOptions;
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto result = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareDirectoryUrl, m_pipeline)
          .DeleteDirectory(protocolLayerOptions, context);
    });
    Models::DeleteDirectoryResult ret;
    ret.Deleted = true;
    return Azure::Response<Models::DeleteDirectoryResult>(
        std::move(ret), std::move(result.RawResponse));
  }

  Azure::Response<Models::DeleteDirectoryResult> ShareDirectoryClient::DeleteIfExists(
      const DeleteDirectoryOptions& options,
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
        Models::DeleteDirectoryResult ret;
        ret.Deleted = false;
        return Azure::Response<Models::DeleteDirectoryResult>(
            std::move(ret), std::move(e.RawResponse));
      }
      throw;
    }
  }

  Azure::Response<Models::DirectoryProperties> ShareDirectoryClient::GetProperties(
      const GetDirectoryPropertiesOptions& options,
      const Azure::Core::Context& context) const
  {
    (void)options;
    _detail::FileClientGetPropertiesDirectoryOptions protocolLayerOptions;
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareDirectoryUrl, m_pipeline)
          .GetPropertiesDirectory(protocolLayerOptions, context);
    });
    Models::DirectoryProperties ret;
    ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
    ret.IsServerEncrypted = response.Value.ServerEncrypted.ValueOr(false);
    ret.LastModified = response.Value.LastModified.ValueOr(DateTime());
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
    ret.FileName = std::move(response.Value.FileName);
    return Azure::Response<Models::DirectoryProperties>(
        std::move(ret), std::move(response.RawResponse));
  }

  Azure::Response<Models::SetDirectoryPropertiesResult> ShareDirectoryClient::SetProperties(
      Models::FileSmbProperties smbProperties,
      const SetDirectoryPropertiesOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "SetProperties");
    _detail::FileClientSetPropertiesDirectoryOptions protocolLayerOptions;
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
    if (options.FilePermission.HasValue())
    {
      protocolLayerOptions.XMsFilePermission = options.FilePermission.Value();
    }
    else if (smbProperties.PermissionKey.HasValue())
    {
      protocolLayerOptions.XMsFilePermissionKey
          = _detail::ToNonEmptyNullable(smbProperties.PermissionKey);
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
      return _detail::FileClient(m_shareDirectoryUrl, m_pipeline)
          .SetPropertiesDirectory(protocolLayerOptions, context);
    });
    Models::SetDirectoryPropertiesResult ret;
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
    return Azure::Response<Models::SetDirectoryPropertiesResult>(
        std::move(ret), std::move(response.RawResponse));
  }

  Azure::Response<Models::SetDirectoryMetadataResult> ShareDirectoryClient::SetMetadata(
      Storage::Metadata metadata,
      const SetDirectoryMetadataOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "SetMetadata");
    (void)options;
    _detail::FileClientSetMetadataDirectoryOptions protocolLayerOptions;
    protocolLayerOptions.Metadata = _detail::ToGeneratedMetadata(metadata);
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareDirectoryUrl, m_pipeline)
          .SetMetadataDirectory(protocolLayerOptions, context);
    });
    Models::SetDirectoryMetadataResult ret;
    ret.ETag = response.Value.Etag.ValueOr(Azure::ETag());
    ret.IsServerEncrypted = response.Value.RequestServerEncrypted.ValueOr(false);
    return Azure::Response<Models::SetDirectoryMetadataResult>(
        std::move(ret), std::move(response.RawResponse));
  }

  ListFilesAndDirectoriesPagedResponse ShareDirectoryClient::ListFilesAndDirectories(
      const ListFilesAndDirectoriesOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "ListFilesAndDirectories");
    _detail::FileClientListFilesAndDirectoriesSegmentDirectoryOptions protocolLayerOptions;
    protocolLayerOptions.Prefix = options.Prefix;
    protocolLayerOptions.Marker = options.ContinuationToken;
    protocolLayerOptions.Maxresults = options.PageSizeHint;
    protocolLayerOptions.Include = _detail::ToGeneratedListFilesInclude(options.Include);
    protocolLayerOptions.XMsFileExtendedInfo = options.IncludeExtendedInfo;
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareDirectoryUrl, m_pipeline)
          .ListFilesAndDirectoriesSegmentDirectory(protocolLayerOptions, context);
    });

    ListFilesAndDirectoriesPagedResponse pagedResponse;

    pagedResponse.ServiceEndpoint = std::move(response.Value.ServiceEndpoint);
    pagedResponse.ShareName = std::move(response.Value.ShareName);
    pagedResponse.ShareSnapshot = response.Value.ShareSnapshot.ValueOr(std::string());
    if (response.Value.Encoded.ValueOr(false))
    {
      pagedResponse.DirectoryPath = Core::Url::Decode(response.Value.DirectoryPath);
    }
    else
    {
      pagedResponse.DirectoryPath = std::move(response.Value.DirectoryPath);
    }
    pagedResponse.Prefix = _detail::DecodeStringEncoded(std::move(response.Value.Prefix));
    pagedResponse.Directories.reserve(response.Value.Segment.DirectoryItems.size());
    for (auto& item : response.Value.Segment.DirectoryItems)
    {
      pagedResponse.Directories.emplace_back(_detail::ToPublicDirectoryItem(std::move(item)));
    }
    pagedResponse.Files.reserve(response.Value.Segment.FileItems.size());
    for (auto& item : response.Value.Segment.FileItems)
    {
      pagedResponse.Files.emplace_back(_detail::ToPublicFileItem(std::move(item)));
    }
    pagedResponse.DirectoryId = response.Value.DirectoryId.ValueOr(std::string());
    pagedResponse.m_shareDirectoryClient = std::make_shared<ShareDirectoryClient>(*this);
    pagedResponse.m_operationOptions = options;
    pagedResponse.CurrentPageToken = options.ContinuationToken.ValueOr(std::string());
    if (!response.Value.NextMarker.empty())
    {
      pagedResponse.NextPageToken = std::move(response.Value.NextMarker);
    }
    pagedResponse.RawResponse = std::move(response.RawResponse);

    return pagedResponse;
  }

  ListDirectoryHandlesPagedResponse ShareDirectoryClient::ListHandles(
      const ListDirectoryHandlesOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "ListHandles");
    _detail::FileClientListHandlesDirectoryOptions protocolLayerOptions;
    protocolLayerOptions.Marker = options.ContinuationToken;
    protocolLayerOptions.Maxresults = options.PageSizeHint;
    protocolLayerOptions.XMsRecursive = options.Recursive;
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareDirectoryUrl, m_pipeline)
          .ListHandlesDirectory(protocolLayerOptions, context);
    });

    ListDirectoryHandlesPagedResponse pagedResponse;

    if (response.Value.HandleList.HasValue())
    {
      pagedResponse.DirectoryHandles.reserve(response.Value.HandleList.Value().size());
      for (auto& handle : response.Value.HandleList.Value())
      {
        pagedResponse.DirectoryHandles.emplace_back(_detail::ToPublicHandleItem(std::move(handle)));
      }
    }
    pagedResponse.m_shareDirectoryClient = std::make_shared<ShareDirectoryClient>(*this);
    pagedResponse.m_operationOptions = options;
    pagedResponse.CurrentPageToken = options.ContinuationToken.ValueOr(std::string());
    if (!response.Value.NextMarker.empty())
    {
      pagedResponse.NextPageToken = std::move(response.Value.NextMarker);
    }
    pagedResponse.RawResponse = std::move(response.RawResponse);

    return pagedResponse;
  }

  Azure::Response<Models::ForceCloseDirectoryHandleResult> ShareDirectoryClient::ForceCloseHandle(
      const std::string& handleId,
      const ForceCloseDirectoryHandleOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "ForceCloseHandle");
    (void)options;
    _detail::FileClientForceCloseHandlesDirectoryOptions protocolLayerOptions;
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto result = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareDirectoryUrl, m_pipeline)
          .ForceCloseHandlesDirectory(handleId, protocolLayerOptions, context);
    });
    Models::ForceCloseDirectoryHandleResult ret;
    return Azure::Response<Models::ForceCloseDirectoryHandleResult>(
        std::move(ret), std::move(result.RawResponse));
  }

  ForceCloseAllDirectoryHandlesPagedResponse ShareDirectoryClient::ForceCloseAllHandles(
      const ForceCloseAllDirectoryHandlesOptions& options,
      const Azure::Core::Context& context) const
  {
    _detail::AssertPathAddressed(m_fileId, "ForceCloseAllHandles");
    _detail::FileClientForceCloseHandlesDirectoryOptions protocolLayerOptions;
    protocolLayerOptions.Marker = options.ContinuationToken;
    protocolLayerOptions.XMsRecursive = options.Recursive;
    protocolLayerOptions.XMsAllowTrailingDot = m_clientConfiguration.AllowTrailingDot;
    protocolLayerOptions.XMsFileRequestIntent
        = _detail::ToNullableEnum<_detail::Models::ShareTokenIntent>(
            m_clientConfiguration.ShareTokenIntent);
    auto response = _internal::InvokeStorageProtocol([&] {
      return _detail::FileClient(m_shareDirectoryUrl, m_pipeline)
          .ForceCloseHandlesDirectory(FileAllHandles, protocolLayerOptions, context);
    });

    ForceCloseAllDirectoryHandlesPagedResponse pagedResponse;

    pagedResponse.NumberOfHandlesClosed = response.Value.NumberOfHandlesClosed;
    pagedResponse.NumberOfHandlesFailedToClose = response.Value.NumberOfHandlesFailedToClose;
    pagedResponse.m_shareDirectoryClient = std::make_shared<ShareDirectoryClient>(*this);
    pagedResponse.m_operationOptions = options;
    pagedResponse.CurrentPageToken = options.ContinuationToken.ValueOr(std::string());
    if (response.Value.Marker.HasValue() && !response.Value.Marker.Value().empty())
    {
      pagedResponse.NextPageToken = response.Value.Marker;
    }
    pagedResponse.RawResponse = std::move(response.RawResponse);

    return pagedResponse;
  }

}}}} // namespace Azure::Storage::Files::Shares
