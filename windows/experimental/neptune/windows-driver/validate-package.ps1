#Requires -Version 5.1
# Validate a real upstream-built package; this does not run a guest or GPU.
[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$Package,
    [Parameter(Mandatory=$true)][string]$Manifest,
    [Parameter(Mandatory=$true)][string]$Certificate,
    [Parameter(Mandatory=$true)][string]$Report
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

function Get-Arm64PeInfo([string]$Path) {
    $data = [IO.File]::ReadAllBytes($Path)
    if ($data.Length -lt 64 -or $data[0] -ne 0x4d -or $data[1] -ne 0x5a) {
        throw "Not a DOS/PE image: $Path"
    }
    $pe = [BitConverter]::ToUInt32($data, 0x3c)
    if ($pe -lt 64 -or [uint64]$pe + 26 -gt [uint64]$data.LongLength) {
        throw "Truncated PE header: $Path"
    }
    if ([BitConverter]::ToUInt32($data, [int]$pe) -ne 0x4550) { throw "Not PE: $Path" }
    $machine = [BitConverter]::ToUInt16($data, [int]$pe + 4)
    $magic = [BitConverter]::ToUInt16($data, [int]$pe + 24)
    $optionalSize = [BitConverter]::ToUInt16($data, [int]$pe + 20)
    if ($optionalSize -lt 112 -or [uint64]$pe + 24 + $optionalSize -gt [uint64]$data.LongLength) {
        throw "Invalid PE32+ optional header: $Path"
    }
    if ($machine -ne 0xaa64 -or $magic -ne 0x20b) { throw "Not native ARM64 PE32+: $Path" }
    return [ordered]@{
        file = [IO.Path]::GetFileName($Path)
        machine = 'ARM64 (0xAA64)'
        sha256 = (Get-FileHash -Algorithm SHA256 -LiteralPath $Path).Hash.ToLowerInvariant()
    }
}

$required = @('viogpu3d.inf','viogpu3d.sys','viogpu3d.cat','neptune_umd.dll',
              'vulkan_virtio.dll','virtio_icd.json','vgpusrv.exe','viogpuap.exe')
foreach ($name in $required) {
    if (-not (Test-Path -LiteralPath (Join-Path $Package $name) -PathType Leaf)) {
        throw "Incomplete driver package: $name"
    }
}
$record = Get-Content -LiteralPath $Manifest -Raw | ConvertFrom-Json
if ($record.package -ne 'arm64' -or $record.driver -ne 'viogpu3d' -or $record.os -ne 'Win11') {
    throw 'Unexpected package identity'
}
if ($record.revisions.kmd -ne 'd25bb08c4a' -or $record.revisions.umd -ne '68b837cda8' -or
    $record.revisions.build -ne '51c5c4e040') { throw 'Package revision stamps do not match pinned sources' }
if ($record.signing.mode -ne 'test') { throw 'Expected upstream development test signing' }

$inf = Get-Content -LiteralPath (Join-Path $Package 'viogpu3d.inf') -Raw
if ($inf -notmatch 'PCI\\VEN_1AF4&DEV_1050' -or $inf -notmatch 'NTarm64' -or
    $inf -notmatch 'neptune_umd\.dll') { throw 'Wrong hardware/architecture/UMD registration' }
$versionMatch = [regex]::Match($inf, '(?im)^\s*DriverVer\s*=\s*[^,\r\n]+,\s*([0-9]+\.[0-9]+\.[0-9]+\.[0-9]+)')
if (-not $versionMatch.Success) { throw 'Missing INF DriverVer' }
$version = [version]$versionMatch.Groups[1].Value
if ([version]$record.version -ne $version) { throw 'Manifest and INF versions differ' }
foreach ($name in @('viogpu3d.sys','neptune_umd.dll')) {
    $vi = (Get-Item -LiteralPath (Join-Path $Package $name)).VersionInfo
    $actual = [version]("{0}.{1}.{2}.{3}" -f $vi.FileMajorPart,$vi.FileMinorPart,$vi.FileBuildPart,$vi.FilePrivatePart)
    if ($actual -ne $version) { throw "Windows requires matching INF/KMD/Neptune file versions: $name" }
}
$icd = Get-Content -LiteralPath (Join-Path $Package 'virtio_icd.json') -Raw | ConvertFrom-Json
if ($icd.ICD.library_path -ne '.\vulkan_virtio.dll') { throw 'Unexpected Vulkan ICD path' }

$cert = New-Object System.Security.Cryptography.X509Certificates.X509Certificate2($Certificate)
foreach ($name in @('viogpu3d.sys','viogpu3d.cat')) {
    $signature = Get-AuthenticodeSignature -LiteralPath (Join-Path $Package $name)
    # The public development CA is deliberately NOT installed into this
    # machine's trust stores. Check identity, not production trust status.
    if (-not $signature.SignerCertificate -or $signature.SignerCertificate.Thumbprint -ne $cert.Thumbprint) {
        throw "Expected upstream test certificate on $name"
    }
}
$images = @(Get-ChildItem -LiteralPath $Package -File | Where-Object { $_.Extension -in '.exe','.sys','.dll' } |
    Sort-Object Name | ForEach-Object { Get-Arm64PeInfo $_.FullName })
$hashes = @(Get-ChildItem -LiteralPath $Package -File | Sort-Object Name | ForEach-Object {
    [ordered]@{ file=$_.Name; sha256=(Get-FileHash -Algorithm SHA256 -LiteralPath $_.FullName).Hash.ToLowerInvariant() }
})
[ordered]@{
    version=$version.ToString(); images=$images; files=$hashes; test_signer=$cert.Thumbprint
    native_arm64_only=$true; hardware_execution_verified=$false; lintel_guest_3d_verified=$false
} | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $Report -Encoding UTF8
Write-Host "Validated native ARM64 driver package $version. No guest/GPU execution was performed."
