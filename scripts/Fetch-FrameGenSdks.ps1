#Requires -Version 7.0
<#
.SYNOPSIS
Downloads and verifies the third-party SDK inputs of the slim frame-generation
build (NVIDIA DLSS headers/lib, Intel XeSS SDK, AMD FidelityFX SDK, NVAPI
headers, NVIDIA Optical Flow interface headers, the DLSSG SM86 community
runtime and the Frayxel Frame Generation SDK) and lays them out for DLSSSdkDir /
XeSSSdkDir / FSR3SdkDir / NvapiSdkDir / NvidiaOpticalFlowSdkDir /
DlssgSm86RuntimeDir / FrayxelSdkDir.

.DESCRIPTION
Every download is pinned by URL, size and SHA256. Re-running against an
already populated OutputDirectory only re-downloads missing or mismatched
files. No downloaded binary is executed.

.PARAMETER OutputDirectory
Directory that receives dlss-sdk/, xess-sdk/, fx-sdk/, nvapi-sdk/,
nvof-sdk/, dlssg-sm86/ and frayxel-sdk/.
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
        & $script:curl -fsSL --retry 4 --retry-all-errors --retry-delay 3 --connect-timeout 30 -o $temporary $Url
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

function New-ExtractDirectory([string]$Path) {
    if (Test-Path -LiteralPath $Path) { Remove-Item -LiteralPath $Path -Recurse -Force }
    New-Item -ItemType Directory -Path $Path -Force | Out-Null
}

#####################################################################
# NVIDIA DLSS SDK 310.9.16: headers + static loader lib + license only
#####################################################################
$dlssDir = Join-Path $OutputDirectory 'dlss-sdk'
$dlssRevision = 'v310.9.16'
$dlssBase = "https://raw.githubusercontent.com/NVIDIA/DLSS/$dlssRevision/"
$dlssFiles = [ordered]@{
    'LICENSE.txt' = 'd4216e39ebef5f9b50a6712ebb37beeb5379862a67733a9999c651f21592aaf0'
    'include/nvsdk_ngx.h' = 'dc38e7467cf415379c9d12ae1b6e4a494c453ed92720fb53e92aecb523e7b848'
    'include/nvsdk_ngx_defs.h' = 'ea23f33497cd274860d1c25a97644fce807dcb0037c594547203343103fad03e'
    'include/nvsdk_ngx_defs_dlssd.h' = '2e97fe1595b1334f71b51724f2cb67496e8c296a7a2eec5606da53055882e716'
    'include/nvsdk_ngx_defs_dlssg.h' = 'c29765ab9e0125f9d724ae9811cc2abe03738d17486ec8eee80d78a1504549e1'
    'include/nvsdk_ngx_defs_vk.h' = '0a24d0861ace7d6b9362a67b7f08bea1b33ea123c5ce730b19133de8a891d031'
    'include/nvsdk_ngx_helpers.h' = '5bcbadfe7478b802cf6d3aca4dc5ddd7d0889b99726e69c63f9e9bd555f44471'
    'include/nvsdk_ngx_helpers_cuda.h' = 'f2851a76107bdf4fbcb7b261f3c35573c312d8ecb4bc18fb02d9e2cec7705042'
    'include/nvsdk_ngx_helpers_d3d.h' = 'ec75224f36ed6580baaf250fa83620405ad81a1d98c2c436654a0c9cf6a6b8ba'
    'include/nvsdk_ngx_helpers_dlssd.h' = 'a25fdda925b479dfe869593aeba311ef08793da54e0391f2fe2fe756cbef5532'
    'include/nvsdk_ngx_helpers_dlssd_cuda.h' = '7e35cde214d905346a487b9a28c05d35e1c55b480e237fe3de69580a7e332730'
    'include/nvsdk_ngx_helpers_dlssd_d3d.h' = '6df9d02c6f47feee3afc8d12340a9f554a7ddce4ddacb1b6a13a42b26c2c6293'
    'include/nvsdk_ngx_helpers_dlssd_vk.h' = '11df8fbda532a97fe867c8ef2b40058b49b7898183710f3468e55b1eedb8f40b'
    'include/nvsdk_ngx_helpers_dlssg.h' = '6881d21419c40c78ec948b326902ece09fc112b0223144d51c4905f3fced7a1f'
    'include/nvsdk_ngx_helpers_dlssg_d3d.h' = '6335ebcb95de39a361e87fe0257d6ce0723e5d8deaa15db3b35afacf2b3f4220'
    'include/nvsdk_ngx_helpers_dlssg_vk.h' = 'b371d90b9f4372b9a415e68a0afbdc2f31b7b552e219a9637d848749bc965316'
    'include/nvsdk_ngx_helpers_vk.h' = 'c192bff72138f12f770db48e12c1d8f712dfc81ea0e8e055ebb27d8dd1b31623'
    'include/nvsdk_ngx_loader.h' = 'abdf5f66a692620538357d29fdf78e3e2a677ee8140b7a638962ecb766585e75'
    'include/nvsdk_ngx_params.h' = '943bc8cc5cdae03b6303016fbad3183636f2335ae27a2d18776798c3b4efabbc'
    'include/nvsdk_ngx_params_dlssd.h' = 'd41e3ba8f1d72583b55273092c99bf426dc4a0d46de827229e25d5b1325a370e'
    'include/nvsdk_ngx_params_dlssg.h' = 'c24fa5aa68ffa2808c828b75cfa32843f1606f80a145f84055ac450d7e6c74ad'
    'include/nvsdk_ngx_standalone_common.h' = '38413c3338b0aea0202c07da95d426bfee7080a42913823fa2d9dd585b087b53'
    'include/nvsdk_ngx_standalone_cuda.h' = 'b23436ed5040051ac8e81554c9af080f2463c941435bbc3b82222e5431a09499'
    'include/nvsdk_ngx_vk.h' = '2d364ce7132881eb669e9498fd570d74cba563b1fbebc82c235f8e1ad2dd8b6d'
    'lib/Windows_x86_64/x64/nvsdk_ngx_s.lib' = '7b9a5239c1145af5f645ab472aa066f9ea79db36ac819562312aae69d65f3765'
}
foreach ($entry in $dlssFiles.GetEnumerator()) {
    $target = Join-Path $dlssDir $entry.Key
    if (Test-PinnedFile $target $entry.Value) { continue }
    Save-Url ($dlssBase + $entry.Key) $target $entry.Value
}
Write-Output "NVIDIA DLSS $dlssRevision headers/lib verified: $dlssDir"

#####################################################################
# Intel XeSS SDK 3.0.1 (repository tag, binaries included)
#####################################################################
$xessDir = Join-Path $OutputDirectory 'xess-sdk'
$xessArchiveSha = 'a3e4bf6f35508587ae983fe6b47209f0a826f2378eb43d56b6706fccbd9aeb72'
$xessExpected = @{
    'bin/libxess_fg.dll' = 'ec5e0c65e075570c6ede72618bb666d0be0c2e10b2ea9762c0fe8cb8e375ab27'
    'bin/libxess.dll' = '251659dd84a3e84de67c886a4186e01f3eca49b00641906fe38bb6b807e5d5b7'
    'bin/libxell.dll' = '61aeeab7fdcfb6d1742f86c14c68c663d759607d01a6132645c857291eaebb86'
}
$xessComplete = $true
foreach ($entry in $xessExpected.GetEnumerator()) {
    if (!(Test-PinnedFile (Join-Path $xessDir $entry.Key) $entry.Value)) { $xessComplete = $false }
}
foreach ($required in @('lib/libxess_fg.lib', 'lib/libxell.lib', 'LICENSE.txt', 'third-party-programs.txt',
        'inc/xell/xell_d3d12.h', 'inc/xess_fg/xefg_swapchain_d3d12.h')) {
    if (!(Test-Path -LiteralPath (Join-Path $xessDir $required) -PathType Leaf)) { $xessComplete = $false }
}
if (!$xessComplete) {
    $archive = Join-Path $OutputDirectory 'xess-3.0.1.tar.gz'
    $extracted = Join-Path $OutputDirectory '.xess-extract'
    try {
        Save-Url 'https://codeload.github.com/intel/xess/tar.gz/refs/tags/v3.0.1' $archive $xessArchiveSha 76595531
        New-ExtractDirectory $extracted
        & $script:tar -xzf $archive -C $extracted
        if ($LASTEXITCODE -ne 0) { throw 'Failed to extract the XeSS SDK archive.' }
        $root = Join-Path $extracted 'xess-3.0.1'
        if (!(Test-Path -LiteralPath $root -PathType Container)) { throw 'Unexpected XeSS SDK archive layout.' }
        if (Test-Path -LiteralPath $xessDir) { Remove-Item -LiteralPath $xessDir -Recurse -Force }
        New-Item -ItemType Directory -Path $xessDir -Force | Out-Null
        foreach ($item in @('inc', 'lib', 'LICENSE.txt', 'third-party-programs.txt')) {
            Copy-Item -LiteralPath (Join-Path $root $item) -Destination (Join-Path $xessDir $item) -Recurse -Force
        }
        New-Item -ItemType Directory -Path (Join-Path $xessDir 'bin') -Force | Out-Null
        foreach ($dll in @('libxess.dll', 'libxess_fg.dll', 'libxell.dll')) {
            Copy-Item -LiteralPath (Join-Path $root "bin/$dll") -Destination (Join-Path $xessDir "bin/$dll") -Force
        }
        foreach ($entry in $xessExpected.GetEnumerator()) {
            if (!(Test-PinnedFile (Join-Path $xessDir $entry.Key) $entry.Value)) {
                throw "XeSS SDK file checksum mismatch: $($entry.Key)"
            }
        }
    } finally {
        if (Test-Path -LiteralPath $archive) { Remove-Item -LiteralPath $archive -Force }
        if (Test-Path -LiteralPath $extracted) { Remove-Item -LiteralPath $extracted -Recurse -Force }
    }
}
Write-Output "Intel XeSS SDK 3.0.1 verified (libxess_fg 1.3.1.78): $xessDir"

#####################################################################
# AMD FidelityFX SDK 2.3.0 (Kits/FidelityFX only)
#####################################################################
$fxDir = Join-Path $OutputDirectory 'fx-sdk'
$fxArchiveSha = '9c6c79ea4646d8d5f668d82284dc45d04c33360c0f19b6ff6b1e9201883c4fa9'
$fxPins = @{
    'Kits/FidelityFX/signedbin/amd_fidelityfx_loader_dx12.dll' = 'e2d85aa05a9bd9ed8b38935fdf5199372cca6f74c12015143bb6f945ee1608aa'
    'Kits/FidelityFX/signedbin/amd_fidelityfx_framegeneration_dx12.dll' = '02297beedd285e822d3a64f314cf00faf378dcec0edc47ff0c4dd71b3a8c2f18'
}
$fxRequired = @(
    '3rdpartynotice.md',
    'Kits/FidelityFX/docs/license.md',
    'Kits/FidelityFX/api/include/ffx_api.h',
    'Kits/FidelityFX/api/internal/ffx_assert.cpp',
    'Kits/FidelityFX/backend/dx12/ffx_dx12.cpp',
    'Kits/FidelityFX/framegeneration/include/ffx_framegeneration.h',
    'Kits/FidelityFX/framegeneration/fsr3/internal/ffx_opticalflow.cpp',
    'Kits/FidelityFX/framegeneration/fsr3/internal/shaders/ffx_opticalflow_prepare_luma_pass.hlsl'
)
$fxComplete = $true
foreach ($entry in $fxPins.GetEnumerator()) {
    if (!(Test-PinnedFile (Join-Path $fxDir $entry.Key) $entry.Value)) { $fxComplete = $false }
}
foreach ($required in $fxRequired) {
    if (!(Test-Path -LiteralPath (Join-Path $fxDir $required) -PathType Leaf)) { $fxComplete = $false }
}
if (!$fxComplete) {
    $archive = Join-Path $OutputDirectory 'fidelityfx-2.3.0.tar.gz'
    $extracted = Join-Path $OutputDirectory '.fx-extract'
    try {
        Save-Url 'https://codeload.github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/tar.gz/refs/tags/v2.3.0' $archive $fxArchiveSha 200729386
        New-ExtractDirectory $extracted
        & $script:tar -xzf $archive -C $extracted
        if ($LASTEXITCODE -ne 0) { throw 'Failed to extract the FidelityFX SDK archive.' }
        $root = Join-Path $extracted 'FidelityFX-SDK-2.3.0'
        if (!(Test-Path -LiteralPath (Join-Path $root 'Kits/FidelityFX') -PathType Container)) {
            throw 'Unexpected FidelityFX SDK archive layout.'
        }
        if (Test-Path -LiteralPath $fxDir) { Remove-Item -LiteralPath $fxDir -Recurse -Force }
        New-Item -ItemType Directory -Path (Join-Path $fxDir 'Kits') -Force | Out-Null
        Copy-Item -LiteralPath (Join-Path $root 'Kits/FidelityFX') -Destination (Join-Path $fxDir 'Kits/FidelityFX') -Recurse -Force
        Copy-Item -LiteralPath (Join-Path $root '3rdpartynotice.md') -Destination (Join-Path $fxDir '3rdpartynotice.md') -Force
        foreach ($entry in $fxPins.GetEnumerator()) {
            if (!(Test-PinnedFile (Join-Path $fxDir $entry.Key) $entry.Value)) {
                throw "FSR3FG signed provider differs from SDK 2.3.0: $($entry.Key)"
            }
        }
    } finally {
        if (Test-Path -LiteralPath $archive) { Remove-Item -LiteralPath $archive -Force }
        if (Test-Path -LiteralPath $extracted) { Remove-Item -LiteralPath $extracted -Recurse -Force }
    }
}
Write-Output "AMD FidelityFX SDK 2.3.0 verified (FG 3.1.6 / swapchain 3.1.7 signed provider): $fxDir"

#####################################################################
# Official NVAPI headers (DLSS FG Reflex)
#####################################################################
$nvapiDir = Join-Path $OutputDirectory 'nvapi-sdk'
& (Join-Path $PSScriptRoot 'Fetch-NvapiHeaders.ps1') -OutputDirectory $nvapiDir

#####################################################################
# NVIDIA Optical Flow SDK 5.0 interface headers (optional NVOF provider)
#####################################################################
$nvofDir = Join-Path $OutputDirectory 'nvof-sdk'
& (Join-Path $PSScriptRoot 'Fetch-NvofSdk.ps1') -OutputDirectory $nvofDir

#####################################################################
# DLSSG SM86 community runtime (pinned by DlssgSm86Package.h)
#####################################################################
$dlssgDir = Join-Path $OutputDirectory 'dlssg-sm86'
. (Join-Path $PSScriptRoot 'DlssgSm86Package.ps1')
$dlssgComplete = $true
try { $null = Assert-DlssgSm86Files $dlssgDir } catch { $dlssgComplete = $false }
if (!$dlssgComplete) {
    & (Join-Path $PSScriptRoot 'Fetch-DlssgSm86.ps1') -OutputDirectory $dlssgDir
} else {
    Write-Output 'Verified DLSSG SM86 0.4.0 runtime already present.'
}

#####################################################################
# Frayxel Frame Generation SDK 0.7.5 (D3D11 backend)
#####################################################################
$frayxelDir = Join-Path $OutputDirectory 'frayxel-sdk'
& (Join-Path $PSScriptRoot 'Fetch-FrayxelSdk.ps1') -OutputDirectory $frayxelDir

Write-Output "Frame-generation SDK inputs ready under $OutputDirectory"
