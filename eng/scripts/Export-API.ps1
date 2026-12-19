# Copyright (c) Microsoft Corporation. All rights reserved.
# SPDX-License-Identifier: MIT

<#
.SYNOPSIS
Generates API Review Hub files for a C++ package.

.DESCRIPTION
Runs the APIView C++ parser (ParseAzureSdkCpp) on a package's public headers and writes:

- api.md: the package API surface rendered from the parser's tokens. Documentation comments are
  omitted so that documentation-only changes do not change the API hash.
- api.metadata.yml: apiHash (see Get-ApiHash.ps1), packageVersion, packageRelativePath, and,
  when provided, parserVersion.

This script does not depend on other repository scripts so that it can be staged with the parser
and run against any checkout of the repository, including older release tags.

.PARAMETER PackageName
Name of the package, such as azure-core. The package is located at sdk/<service>/<PackageName>.

.PARAMETER OutputDir
Directory where api.md and api.metadata.yml are written.

.PARAMETER ParserPath
Path to the ParseAzureSdkCpp executable.

.PARAMETER RepoRoot
Root of the repository checkout containing the package. Defaults to this script's repository.

.PARAMETER ParserVersion
Optional version of the parser, recorded as parserVersion in api.metadata.yml.

.PARAMETER FallbackSettingsDirectory
Directory containing <PackageName>.json copies of ApiViewSettings.json. Used when the package's
inc/ApiViewSettings.json does not exist, such as in release tags created before those files were added.
Defaults to the ApiViewSettings directory next to this script.

.EXAMPLE
./eng/scripts/Export-API.ps1 -PackageName azure-core -OutputDir ./out/azure-core -ParserPath ./parser/ParseAzureSdkCpp.exe
#>

#Requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string] $PackageName,

    [Parameter(Mandatory = $true)]
    [string] $OutputDir,

    [Parameter(Mandatory = $true)]
    [string] $ParserPath,

    [string] $RepoRoot = (Join-Path $PSScriptRoot '..' '..'),

    [string] $ParserVersion,

    [string] $FallbackSettingsDirectory = (Join-Path $PSScriptRoot 'ApiViewSettings')
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3

# Token kinds from the APIView flat-token format emitted by ParseAzureSdkCpp.
$TokenKindNewline = 1
$TokenKindDocumentRangeStart = 11
$TokenKindDocumentRangeEnd = 12
$RenderedTokenKinds = @(
    0,  # Text
    2,  # Whitespace
    3,  # Punctuation
    4,  # Keyword
    6,  # TypeName
    7,  # MemberName
    8,  # StringLiteral
    9,  # Literal
    10  # Comment
)

function Get-PackageDirectory([string] $Root, [string] $Name) {
    $candidates = @(Get-ChildItem -Path (Join-Path $Root 'sdk') -Directory |
        ForEach-Object { Join-Path $_.FullName $Name } |
        Where-Object { Test-Path -LiteralPath (Join-Path $_ 'inc') -PathType Container })

    if ($candidates.Count -eq 0) {
        throw "Package '$Name' with an inc directory was not found under $(Join-Path $Root 'sdk')."
    }
    if ($candidates.Count -gt 1) {
        throw "Package '$Name' was found in multiple locations: $($candidates -join ', ')."
    }
    return $candidates[0]
}

function Get-PackageVersion([string] $PackageDirectory) {
    $versionRegex = '(#define AZURE_\w+_VERSION_MAJOR )(?<major>[0-9]+)(\s+#define AZURE_\w+_VERSION_MINOR )(?<minor>[0-9]+)(\s+#define AZURE_\w+_VERSION_PATCH )(?<patch>[0-9]+)(\s+#define AZURE_\w+_VERSION_PRERELEASE )"(?<prerelease>[a-zA-Z0-9.]*)"'
    $versionFiles = @(Get-ChildItem -Path $PackageDirectory -Filter 'package_version.hpp' -File -Recurse)
    if ($versionFiles.Count -ne 1) {
        throw "Expected one package_version.hpp under $PackageDirectory but found $($versionFiles.Count)."
    }

    $contents = Get-Content -LiteralPath $versionFiles[0].FullName -Raw
    if ($contents -notmatch $versionRegex) {
        throw "$($versionFiles[0].FullName) does not match the expected version schema."
    }

    $version = "$($Matches.major).$($Matches.minor).$($Matches.patch)"
    if ($Matches.prerelease) {
        $version += "-$($Matches.prerelease)"
    }
    return $version
}

function ConvertTo-ApiLines([object[]] $Tokens) {
    $lines = [System.Collections.Generic.List[string]]::new()
    $line = [System.Text.StringBuilder]::new()
    $inDocumentation = $false

    foreach ($token in $Tokens) {
        $kind = [int]$token.Kind
        if ($kind -eq $TokenKindDocumentRangeStart) {
            $inDocumentation = $true
        }
        elseif ($kind -eq $TokenKindDocumentRangeEnd) {
            $inDocumentation = $false
        }
        elseif ($inDocumentation) {
            continue
        }
        elseif ($kind -eq $TokenKindNewline) {
            $lines.Add($line.ToString().TrimEnd())
            [void]$line.Clear()
        }
        elseif ($kind -in $RenderedTokenKinds -and $null -ne $token.Value) {
            [void]$line.Append([string]$token.Value)
        }
    }
    if ($line.Length -gt 0) {
        $lines.Add($line.ToString().TrimEnd())
    }

    # Removing documentation leaves uneven blank lines, so collapse runs and trim the ends.
    $result = [System.Collections.Generic.List[string]]::new()
    foreach ($current in $lines) {
        if ($current -eq '' -and ($result.Count -eq 0 -or $result[$result.Count - 1] -eq '')) {
            continue
        }
        $result.Add($current)
    }
    while ($result.Count -gt 0 -and $result[$result.Count - 1] -eq '') {
        $result.RemoveAt($result.Count - 1)
    }
    return $result
}

function ConvertTo-YamlScalar([string] $Value) {
    return "'$($Value.Replace("'", "''"))'"
}

function Write-Utf8File([string] $Path, [string] $Contents) {
    [System.IO.File]::WriteAllText($Path, $Contents, [System.Text.UTF8Encoding]::new($false))
}

$RepoRoot = (Resolve-Path -LiteralPath $RepoRoot).Path
$ParserPath = (Resolve-Path -LiteralPath $ParserPath).Path
$packageDirectory = Get-PackageDirectory $RepoRoot $PackageName
$packageRelativePath = [System.IO.Path]::GetRelativePath($RepoRoot, $packageDirectory).Replace('\', '/')
$packageVersion = Get-PackageVersion $packageDirectory

New-Item -ItemType Directory -Path $OutputDir -Force | Out-Null
$OutputDir = (Resolve-Path -LiteralPath $OutputDir).Path

$tokenDirectory = Join-Path ([System.IO.Path]::GetTempPath()) ([System.IO.Path]::GetRandomFileName())
New-Item -ItemType Directory -Path $tokenDirectory -Force | Out-Null
$includeDirectory = Join-Path $packageDirectory 'inc'
$settingsPath = Join-Path $includeDirectory 'ApiViewSettings.json'
$fallbackSettingsPath = $null
if (!(Test-Path -LiteralPath $settingsPath -PathType Leaf)) {
    $fallbackSettingsPath = Join-Path $FallbackSettingsDirectory "$PackageName.json"
    if (!(Test-Path -LiteralPath $fallbackSettingsPath -PathType Leaf)) {
        throw "$packageRelativePath/inc/ApiViewSettings.json does not exist and no fallback settings were found at $fallbackSettingsPath."
    }
    Write-Host "Using fallback settings $fallbackSettingsPath for $packageRelativePath"
}
try {
    # The parser reads its settings from the input directory, so place the fallback there for the duration of the parse.
    if ($fallbackSettingsPath) {
        Copy-Item -LiteralPath $fallbackSettingsPath -Destination $settingsPath
    }

    $tokenFile = Join-Path $tokenDirectory "${PackageName}_cpp.json"
    Write-Host "Parsing $packageRelativePath/inc"
    & $ParserPath -o $tokenFile $includeDirectory
    if ($LASTEXITCODE -ne 0) {
        throw "ParseAzureSdkCpp failed for $PackageName with exit code $LASTEXITCODE."
    }

    $tokenJson = Get-Content -LiteralPath $tokenFile -Raw | ConvertFrom-Json
    if (!$tokenJson.PSObject.Properties['Tokens']) {
        throw "The parser output for $PackageName does not contain a 'Tokens' property."
    }
    $apiLines = ConvertTo-ApiLines @($tokenJson.Tokens)
}
finally {
    if ($fallbackSettingsPath) {
        Remove-Item -LiteralPath $settingsPath -Force -ErrorAction SilentlyContinue
    }
    Remove-Item -LiteralPath $tokenDirectory -Recurse -Force -ErrorAction SilentlyContinue
}

$apiMarkdown = [System.Collections.Generic.List[string]]::new()
$apiMarkdown.Add("# $PackageName")
$apiMarkdown.Add('')
$apiMarkdown.Add('```cpp')
foreach ($apiLine in $apiLines) {
    $apiMarkdown.Add($apiLine)
}
$apiMarkdown.Add('```')
$apiMarkdownPath = Join-Path $OutputDir 'api.md'
Write-Utf8File $apiMarkdownPath (($apiMarkdown -join "`n") + "`n")

$apiHash = & (Join-Path $PSScriptRoot 'Get-ApiHash.ps1') -Path $apiMarkdownPath

$metadata = [System.Collections.Generic.List[string]]::new()
$metadata.Add("apiHash: $(ConvertTo-YamlScalar $apiHash)")
$metadata.Add("packageVersion: $(ConvertTo-YamlScalar $packageVersion)")
$metadata.Add("packageRelativePath: $(ConvertTo-YamlScalar $packageRelativePath)")
if ($ParserVersion) {
    $metadata.Add("parserVersion: $(ConvertTo-YamlScalar $ParserVersion)")
}
Write-Utf8File (Join-Path $OutputDir 'api.metadata.yml') (($metadata -join "`n") + "`n")

Write-Host "Generated API review files for $PackageName $packageVersion in $OutputDir (apiHash: $apiHash)"
