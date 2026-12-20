#Requires -Version 7.0
<#
.SYNOPSIS
Downloads and verifies the NVIDIA Optical Flow (NVOF) SDK 5.0 interface headers
used by the optional EnableNvidiaOpticalFlow build.

.DESCRIPTION
Only the two MIT-licensed interface headers (nvOpticalFlowCommon.h and
nvOpticalFlowD3D12.h) are fetched; no NVIDIA binary is downloaded, committed or
packaged. The application loads the display driver's nvofapi64.dll at runtime.
The headers come from the pinned mirror mbucchia/Optical-Flow-SDK of the official
Optical Flow SDK 5.0 interface (the NVIDIA/NVIDIAOpticalFlowSDK GitHub repository
only publishes the older API 4 headers without the D3D12 interface).

Every download is pinned by URL and SHA256. Re-running against an already
populated OutputDirectory only re-downloads missing or mismatched files. No
downloaded file is executed.

.PARAMETER OutputDirectory
Directory that receives nvOpticalFlowCommon.h and nvOpticalFlowD3D12.h.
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
# NVIDIA Optical Flow SDK 5.0 headers (nvOpticalFlowCommon.h + nvOpticalFlowD3D12.h)
#####################################################################
$nvofRevision = '54e68293b4898a530bc07e4d7df71efbc5d30f9b'
$nvofBase = "https://raw.githubusercontent.com/mbucchia/Optical-Flow-SDK/$nvofRevision/NvOFInterface/"
$nvofFiles = [ordered]@{
    'nvOpticalFlowCommon.h' = 'cdbdbf0797fc02d2de1051520d4164bb1e36b7722009f46cb16216675319436a'
    'nvOpticalFlowD3D12.h' = 'f12bbc6c54278cb5d3ae81723ca0363644f672fc3e72b635a709470ffdd6886f'
}
foreach ($entry in $nvofFiles.GetEnumerator()) {
    $target = Join-Path $OutputDirectory $entry.Key
    if (Test-PinnedFile $target $entry.Value) { continue }
    Save-Url ($nvofBase + $entry.Key) $target $entry.Value
}
if (!(Select-String -LiteralPath (Join-Path $OutputDirectory 'nvOpticalFlowCommon.h') -SimpleMatch 'NV_OF_API_MAJOR_VERSION 5' -Quiet)) {
    throw 'Unexpected NVOF header version; expected API 5.x'
}
Write-Output "NVIDIA Optical Flow SDK 5.0 headers verified: $OutputDirectory"
