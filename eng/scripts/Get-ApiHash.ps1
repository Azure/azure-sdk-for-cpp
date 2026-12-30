# Copyright (c) Microsoft Corporation. All rights reserved.
# SPDX-License-Identifier: MIT

<#
.SYNOPSIS
Calculates the API hash of a package's api.md file.

.DESCRIPTION
Returns the lowercase hexadecimal SHA-256 of the file after normalizing CRLF and CR line endings to LF.
API Review Hub records this value as apiHash in api.metadata.yml, and release pipelines must use the
same calculation when populating ApiHash in package-info files.

.PARAMETER Path
Path to the api.md file to hash.

.EXAMPLE
./eng/scripts/Get-ApiHash.ps1 -Path ./out/azure-core/api.md
#>

#Requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string] $Path
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3

$bytes = [System.IO.File]::ReadAllBytes((Resolve-Path -LiteralPath $Path).Path)

# Latin-1 maps every byte to one char and back, so line endings are normalized without re-encoding content.
$latin1 = [System.Text.Encoding]::GetEncoding(28591)
$normalized = $latin1.GetBytes(($latin1.GetString($bytes) -replace "`r`n?", "`n"))

$sha256 = [System.Security.Cryptography.SHA256]::Create()
try {
    $hash = $sha256.ComputeHash($normalized)
}
finally {
    $sha256.Dispose()
}
return [System.BitConverter]::ToString($hash).Replace('-', '').ToLowerInvariant()
