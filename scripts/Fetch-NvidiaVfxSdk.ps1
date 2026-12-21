#Requires -Version 7.0
param([Parameter(Mandatory = $true)][string]$OutputDirectory)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

# NVIDIA VFX SDK 1.3.0.0 runtime payload for the unified suite
# (VFG / Upscale / VSR / TrueHDR). The archive contains the matched Core and
# feature DLLs plus nvvfx headers/proxies; hashes are pinned by
# src/NvidiaVfxRuntime.props and verified again after extraction.
$taskArchiveName = 'nvidia-vfx-sdk-1.3.0.0.zip'
$taskArchiveSha256 = '24F0495E8D6AD377DA8B039F829B9FD0ADA7FC642257A4F0EAA131FBC60808E8'
$taskUrl = 'https://github.com/Huayu21/Magpie/releases/download/vfx-runtime-1.3.0.0/nvidia-vfx-sdk-1.3.0.0.zip'

$taskTarget = [IO.Path]::GetFullPath($OutputDirectory)
$taskProps = Join-Path $PSScriptRoot '..\src\NvidiaVfxRuntime.props'
[xml]$taskXml = Get-Content -LiteralPath $taskProps -Raw
$taskNs = New-Object Xml.XmlNamespaceManager($taskXml.NameTable)
$taskNs.AddNamespace('m', 'http://schemas.microsoft.com/developer/msbuild/2003')
$taskItems = @($taskXml.SelectNodes('//m:NvidiaVfxRuntimeFile', $taskNs))

function Test-VfxSdk([string]$Root) {
    foreach ($taskItem in $taskItems) {
        $taskRelative = $taskItem.SelectSingleNode('m:SdkRelativePath', $taskNs).InnerText
        $taskExpected = $taskItem.SelectSingleNode('m:SHA256', $taskNs).InnerText
        $taskPath = Join-Path $Root $taskRelative
        if (!(Test-Path -LiteralPath $taskPath -PathType Leaf)) { return $false }
        if ((Get-FileHash -LiteralPath $taskPath -Algorithm SHA256).Hash -ne $taskExpected) { return $false }
    }
    foreach ($taskRequired in @('nvvfx\include\nvVideoEffects.h', 'nvvfx\src\NVVideoEffectsProxy.cpp',
        'features\nvvfxvideoframegeneration\include\nvVFXVideoFrameGeneration.h', 'features\nvvfxupscale\include\nvVFXUpscale.h',
        'features\nvvfxvideosuperres\include\nvVFXVideoSuperRes.h', 'features\nvvfxtruehdr\include\nvVFXTrueHDR.h')) {
        if (!(Test-Path -LiteralPath (Join-Path $Root $taskRequired) -PathType Leaf)) { return $false }
    }
    return $true
}

if (Test-VfxSdk $taskTarget) {
    Write-Output "NVIDIA VFX SDK 1.3.0.0 already present: $taskTarget"
    exit 0
}

$taskArchive = Join-Path ([IO.Path]::GetTempPath()) $taskArchiveName
if (!(Test-Path -LiteralPath $taskArchive) -or
    (Get-FileHash -LiteralPath $taskArchive -Algorithm SHA256).Hash -ne $taskArchiveSha256) {
    Write-Output "Downloading NVIDIA VFX SDK 1.3.0.0 runtime payload..."
    Invoke-WebRequest -Uri $taskUrl -OutFile $taskArchive
}
if ((Get-FileHash -LiteralPath $taskArchive -Algorithm SHA256).Hash -ne $taskArchiveSha256) {
    throw 'NVIDIA VFX SDK archive checksum mismatch'
}

if (Test-Path -LiteralPath $taskTarget) { Remove-Item -LiteralPath $taskTarget -Recurse -Force }
New-Item -ItemType Directory -Path $taskTarget -Force | Out-Null
Expand-Archive -LiteralPath $taskArchive -DestinationPath $taskTarget -Force
if (!(Test-VfxSdk $taskTarget)) { throw 'NVIDIA VFX SDK payload incomplete or checksum mismatch after extraction' }
Write-Output "NVIDIA VFX SDK 1.3.0.0 ready: $taskTarget"
