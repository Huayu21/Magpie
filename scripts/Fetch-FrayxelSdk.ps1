#Requires -Version 7.0
<#
.SYNOPSIS
Downloads and verifies the Frayxel Frame Generation SDK 0.7.5 (D3D11 backend)
used by the optional EnableFrayxelFrameGeneration build.

.DESCRIPTION
The SDK zip is extracted from the pinned fork tarball
Huayu21/Frayxel-Frame-Generation (MIT licensed, upstream shiquc v0.7.5). The
archive carries include/, lib/, the signed frayxel_gpu.dll runtime and a
manifest.json checksum listing. Every artifact is pinned by URL, size and
SHA256. No downloaded file is executed at build time; the DLL is only loaded
by Magpie at runtime.

.PARAMETER OutputDirectory
Directory that receives include/, lib/, bin/frayxel_gpu.dll, LICENSE and
manifest.json.
#>
param(
    [Parameter(Mandatory = $true)]
    [string]$OutputDirectory
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$OutputDirectory = [IO.Path]::GetFullPath($OutputDirectory)
New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null

$script:curl = (Get-Command curl.exe -ErrorAction Stop).Source
$script:tar = (Get-Command tar.exe -ErrorAction Stop).Source

function Get-Sha256([string]$Path) {
    (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}

function Test-PinnedFile([string]$Path, [string]$Sha256) {
    (Test-Path -LiteralPath $Path -PathType Leaf) -and
        ((Get-Sha256 $Path) -eq $Sha256)
}

function Save-Url([string]$Url, [string]$Path, [string]$Sha256, [long]$Size = 0) {
    $parent = Split-Path -Parent $Path
    if ($parent) { New-Item -ItemType Directory -Path $parent -Force | Out-Null }
    $temporary = $Path + '.download'
    try {
        & $script:curl -fsSL --retry 6 --retry-all-errors --retry-delay 3 --connect-timeout 30 -o $temporary $Url
        if ($LASTEXITCODE -ne 0) { throw "Download failed ($LASTEXITCODE): $Url" }
        if ($Size -gt 0 -and (Get-Item -LiteralPath $temporary).Length -ne $Size) {
            throw "Size mismatch for $Url (expected $Size bytes)"
        }
        if ((Get-Sha256 $temporary) -ne $Sha256) { throw "SHA256 mismatch for $Url" }
        Move-Item -LiteralPath $temporary -Destination $Path -Force
    } finally {
        if (Test-Path -LiteralPath $temporary) { Remove-Item -LiteralPath $temporary -Force }
    }
}

#####################################################################
# Frayxel Frame Generation SDK 0.7.5 (D3D11 backend, fork tarball)
#####################################################################
# The tarball of the fork's main branch contains the SDK zip under packages/.
$frayxelTarballSha = 'c14d510d09c253283111af0030a78949813938ec49c00327c21f41bd2b768448'
$frayxelTarballSize = 7304002
$frayxelZipName = 'Frayxel-SDK-0.7.5-D3D11-win64.zip'
$frayxelZipSha = 'd368c447babaf583af6abd74d5bd814b514294f10f27b7b6242a62b32c9c2f4e'
$frayxelZipSize = 306934

# Pinned payload checksums, mirrored from the SDK manifest.json.
# $frayxelExpected uses the final layout paths; $frayxelZipExpected uses the
# zip's internal layout (bin/x64/...).
$frayxelExpected = [ordered]@{
    'LICENSE' = '0bcc5b82f1aff5c8b380f990a13a3390d46c4ebdf8dc8756ab421e2f4a76148b'
    'manifest.json' = '0544a9909b8de39b6e38f0e4927ca4e60b8529a1694f65d52013ccb3ed8ef2e4'
    'include/frayxel.h' = '2eda762ee7e7b61024376db60736501885aa86194607820e9386da014b27b099'
    'include/frayxel_rt.h' = 'f11279d4087474600e961f60dc8b0e2232be8f4cb02c70412cb647406140de00'
    'include/frayxel_rt_d3d11.h' = '370c695962f3d9107b6a6c79fc9e66a72338213464e74571609340161f296481'
    'lib/x64/frayxel_gpu.lib' = '51151ed12cf89b95b6edaeb784845a04ed356e8dbe45118825f2b0bcd73ac36f'
    'bin/frayxel_gpu.dll' = 'e995eb4a1ef7659e3c6411a54053d130f7248e071a9c0f08f38095954995284a'
}
$frayxelZipExpected = [ordered]@{
    'LICENSE' = $frayxelExpected['LICENSE']
    'manifest.json' = $frayxelExpected['manifest.json']
    'include/frayxel.h' = $frayxelExpected['include/frayxel.h']
    'include/frayxel_rt.h' = $frayxelExpected['include/frayxel_rt.h']
    'include/frayxel_rt_d3d11.h' = $frayxelExpected['include/frayxel_rt_d3d11.h']
    'lib/x64/frayxel_gpu.lib' = $frayxelExpected['lib/x64/frayxel_gpu.lib']
    'bin/x64/frayxel_gpu.dll' = $frayxelExpected['bin/frayxel_gpu.dll']
}
$frayxelComplete = $true
foreach ($entry in $frayxelExpected.GetEnumerator()) {
    if (!(Test-PinnedFile (Join-Path $OutputDirectory $entry.Key) $entry.Value)) { $frayxelComplete = $false }
}
if ($frayxelComplete) {
    Write-Output 'Verified Frayxel SDK 0.7.5 already present.'
    return
}

$workDir = Join-Path ([IO.Path]::GetTempPath()) ("frayxel-sdk-extract-" + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $workDir -Force | Out-Null
try {
    $tarball = Join-Path $workDir 'frayxel-src.tar.gz'
    Save-Url 'https://codeload.github.com/Huayu21/Frayxel-Frame-Generation/tar.gz/refs/heads/main' `
        $tarball $frayxelTarballSha $frayxelTarballSize
    & $script:tar -xzf $tarball -C $workDir
    if ($LASTEXITCODE -ne 0) { throw 'Failed to extract the Frayxel source tarball.' }

    $sdkZip = Join-Path $workDir 'Frayxel-Frame-Generation-main/packages' $frayxelZipName
    if (!(Test-PinnedFile $sdkZip $frayxelZipSha)) {
        throw 'Frayxel SDK zip checksum mismatch inside the pinned tarball.'
    }

    $zipExtract = Join-Path $workDir 'sdk'
    New-Item -ItemType Directory -Path $zipExtract -Force | Out-Null
    & $script:tar -xf $sdkZip -C $zipExtract
    if ($LASTEXITCODE -ne 0) { throw 'Failed to extract the Frayxel SDK zip.' }

    $manifest = Join-Path $zipExtract 'manifest.json'
    if (!(Test-Path -LiteralPath $manifest -PathType Leaf)) { throw 'Frayxel SDK zip layout unexpected: manifest.json missing.' }
    if (!(Select-String -LiteralPath $manifest -SimpleMatch '"version": "0.7.5"' -Quiet)) {
        throw 'Unexpected Frayxel SDK version; expected 0.7.5'
    }

    foreach ($entry in $frayxelZipExpected.GetEnumerator()) {
        $source = Join-Path $zipExtract $entry.Key
        if (!(Test-PinnedFile $source $entry.Value)) {
            throw "Frayxel SDK file checksum mismatch: $($entry.Key)"
        }
    }

    if (Test-Path -LiteralPath $OutputDirectory) { Remove-Item -LiteralPath $OutputDirectory -Recurse -Force }
    New-Item -ItemType Directory -Path $OutputDirectory -Force | Out-Null
    foreach ($relative in @('include', 'lib', 'LICENSE', 'manifest.json')) {
        $source = Join-Path $zipExtract $relative
        $destination = Join-Path $OutputDirectory $relative
        if (Test-Path -LiteralPath $source -PathType Container) {
            Copy-Item -LiteralPath $source -Destination $destination -Recurse -Force
        } else {
            Copy-Item -LiteralPath $source -Destination $destination -Force
        }
    }
    # Flatten the runtime binary for the packaging targets: bin/x64 -> bin.
    New-Item -ItemType Directory -Path (Join-Path $OutputDirectory 'bin') -Force | Out-Null
    Copy-Item -LiteralPath (Join-Path $zipExtract 'bin/x64/frayxel_gpu.dll') `
        -Destination (Join-Path $OutputDirectory 'bin/frayxel_gpu.dll') -Force
    foreach ($entry in $frayxelExpected.GetEnumerator()) {
        $layoutPath = Join-Path $OutputDirectory $entry.Key
        if (!(Test-PinnedFile $layoutPath $entry.Value)) {
            throw "Frayxel SDK layout checksum mismatch: $($entry.Key)"
        }
    }
} finally {
    if (Test-Path -LiteralPath $workDir) { Remove-Item -LiteralPath $workDir -Recurse -Force }
}
Write-Output "Frayxel SDK 0.7.5 verified: $OutputDirectory"
