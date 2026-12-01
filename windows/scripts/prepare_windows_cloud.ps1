# SPDX-License-Identifier: GPL-2.0-or-later
# Modified 2026-12-01: safer disk targeting and cleanup.
# Offline ARM64 provisioning. Does not boot Windows or activate it.
param([Parameter(ParameterSetName='Download',Mandatory=$true)][string]$IsoUrl,
      [Parameter(ParameterSetName='Local',Mandatory=$true)][string]$IsoPath,
      [Parameter(Mandatory=$true)][string]$IsoSHA256)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
if ($PSCmdlet.ParameterSetName -ne 'Local') {
    $uri = [Uri]$IsoUrl
    if ($uri.Scheme -ne 'https' -or $uri.UserInfo -or -not ($uri.Host.EndsWith('.microsoft.com') -or $uri.Host.EndsWith('.windowsupdate.com'))) { throw 'Only HTTPS Microsoft ISO URLs without credentials are accepted.' }
}
if ($IsoSHA256 -notmatch '^[0-9a-fA-F]{64}$') { throw 'Expected an ISO SHA-256.' }
$root = Join-Path $env:RUNNER_TEMP ('lintel-disk-' + [Guid]::NewGuid().ToString())
New-Item -ItemType Directory -Path $root | Out-Null
$volume = Get-Volume -DriveLetter ([IO.Path]::GetPathRoot($root).Substring(0,1))
if ($volume.SizeRemaining -lt 40GB) { throw 'At least 40 GB of free runner storage is required. Use a larger private Windows runner; a standard hosted runner may be too small.' }
$ownsISO = $PSCmdlet.ParameterSetName -ne 'Local'
$iso = if ($ownsISO) { Join-Path $root 'windows.iso' } else { (Resolve-Path -LiteralPath $IsoPath).Path }
if (-not $ownsISO) {
    $item = Get-Item -LiteralPath $iso
    if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -or $item.Length -lt 64MB -or $item.Length -gt 16GB) { throw 'Invalid local ISO file.' }
}
$vhd = Join-Path $root 'windows.vhdx'
$output = Join-Path $env:GITHUB_WORKSPACE 'windows/build/cloud-disk'
New-Item -ItemType Directory -Path $output -Force | Out-Null
$isoMounted = $false
$diskCreated = $false
try {
    if ($ownsISO) {
    Write-Host 'Downloading Microsoft ISO (URL is not logged)…'
    Add-Type -AssemblyName System.Net.Http
    $handler = [Net.Http.HttpClientHandler]::new()
    $handler.AllowAutoRedirect = $false
    $client = [Net.Http.HttpClient]::new($handler)
    $client.Timeout = [TimeSpan]::FromHours(2)
    $response = $null
    $stream = $null
    $file = $null
    try {
        $response = $client.GetAsync($uri, [Net.Http.HttpCompletionOption]::ResponseHeadersRead).GetAwaiter().GetResult()
        if (-not $response.IsSuccessStatusCode) { throw ('ISO download returned HTTP ' + [int]$response.StatusCode + '. Use a direct, non-expired Microsoft file URL; redirects are not followed.') }
        if ($response.Content.Headers.ContentLength -gt 16GB) { throw 'ISO exceeds 16 GB limit.' }
        $stream = $response.Content.ReadAsStreamAsync().GetAwaiter().GetResult()
        $file = [IO.File]::Open($iso, [IO.FileMode]::CreateNew)
        $buffer = New-Object byte[] (1024*1024)
        [long]$total = 0
        while (($read = $stream.Read($buffer, 0, $buffer.Length)) -gt 0) {
            $total += $read
            if ($total -gt 16GB) { throw 'ISO exceeds 16 GB limit.' }
            $file.Write($buffer, 0, $read)
        }
    } finally {
        if ($file) { $file.Dispose() }; if ($stream) { $stream.Dispose() }
        if ($response) { $response.Dispose() }; $client.Dispose(); $handler.Dispose()
    }
    }
    if ((Get-FileHash $iso -Algorithm SHA256).Hash -ne $IsoSHA256.ToUpperInvariant()) { throw 'ISO checksum mismatch.' }
    if ((Get-DiskImage -ImagePath $iso -ErrorAction Stop).Attached) { throw 'ISO is already mounted. Unmount it before conversion; existing mounts will not be changed.' }
    Mount-DiskImage -ImagePath $iso -StorageType ISO -Access ReadOnly | Out-Null
    $isoMounted = $true
    $media = (Get-DiskImage -ImagePath $iso | Get-Volume).DriveLetter
    if (-not $media) { throw 'Could not mount ISO media.' }
    $image = @("${media}:\sources\install.wim", "${media}:\sources\install.esd") | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $image) { throw 'ISO has no install.wim/install.esd. Split WIM media is not supported by this workflow.' }
    $choices = Get-WindowsImage -ImagePath $image
    $selected = $null
    foreach ($choice in ($choices | Sort-Object @{Expression={ if ($_.ImageName -match 'Windows 11 Pro$') {0} else {1} }})) {
        $detail = Get-WindowsImage -ImagePath $image -Index $choice.ImageIndex
        if ([int]$detail.Architecture -eq 12) { $selected = $detail; break }
    }
    if (-not $selected) { throw 'No ARM64 Windows image found. x64 ISOs cannot be used.' }
    Write-Host ('Applying ARM64 edition: ' + $selected.ImageName)
    # diskpart scripts use ASCII; refuse paths that would be silently corrupted.
    if ($vhd -match '[^\x20-\x7E]') { throw 'Working path contains non-ASCII characters. Choose an ASCII-only working folder for diskpart.' }
    # Create and attach first. Do not issue any format command until Storage
    # confirms that this exact backing file maps to one non-system 64 GiB disk.
    $attachCommands = @"
create vdisk file="$vhd" maximum=65536 type=expandable
select vdisk file="$vhd"
attach vdisk
exit
"@
    $commandPath = Join-Path $root 'attach-virtual-disk.txt'
    $attachCommands | Set-Content -LiteralPath $commandPath -Encoding ascii
    $diskCreated = $true
    & diskpart.exe /s $commandPath
    if ($LASTEXITCODE -ne 0) { throw 'Could not create and attach the isolated virtual disk.' }
    $disks = @(Get-DiskImage -ImagePath $vhd -ErrorAction Stop | Get-Disk -ErrorAction Stop)
    if ($disks.Count -ne 1 -or $disks[0].IsBoot -or $disks[0].IsSystem -or $disks[0].Size -ne 64GB -or $disks[0].PartitionStyle -ne 'RAW') { throw 'Refusing to partition an unexpected disk.' }
    $diskNumber = [int]$disks[0].Number
    $efiCommands = @"
select disk $diskNumber
convert gpt
create partition efi size=260
format quick fs=fat32 label="LINTEL_EFI"
assign
exit
"@
    $commandPath = Join-Path $root 'format-efi.txt'
    $efiCommands | Set-Content -LiteralPath $commandPath -Encoding ascii
    & diskpart.exe /s $commandPath
    if ($LASTEXITCODE -ne 0) { throw 'Could not create the EFI partition on the isolated virtual disk.' }
    # Windows may create an MSR automatically when converting to GPT. Do not
    # assume partition numbers or create a second MSR if one already exists.
    $existing = @(Get-Partition -DiskNumber $diskNumber -ErrorAction Stop)
    $reservedType = [Guid]'e3c9e316-0b5c-4db8-817d-f92df00215ae'
    $efiType = [Guid]'c12a7328-f81f-11d2-ba4b-00a0c93ec93b'
    $dataType = [Guid]'ebd0a0a2-b9e5-4433-87c0-68b6b72699c7'
    $reservedCount = @($existing | Where-Object { [Guid]$_.GptType -eq $reservedType }).Count
    if ($reservedCount -gt 1 -or @($existing | Where-Object { [Guid]$_.GptType -eq $efiType }).Count -ne 1 -or @($existing | Where-Object { [Guid]$_.GptType -eq $dataType }).Count -ne 0) { throw 'Unexpected initial virtual disk layout.' }
    $checkDisk = @(Get-DiskImage -ImagePath $vhd -ErrorAction Stop | Get-Disk -ErrorAction Stop)
    if ($checkDisk.Count -ne 1 -or $checkDisk[0].Number -ne $diskNumber -or $checkDisk[0].IsBoot -or $checkDisk[0].IsSystem -or $checkDisk[0].Size -ne 64GB) { throw 'Virtual disk identity changed before OS partition creation.' }
    $msrCommand = if ($reservedCount -eq 0) { 'create partition msr size=16' } else { '' }
    $osCommands = @"
select disk $diskNumber
$msrCommand
create partition primary
format quick fs=ntfs label="LintelWindows"
assign
exit
"@
    $commandPath = Join-Path $root 'format-os.txt'
    $osCommands | Set-Content -LiteralPath $commandPath -Encoding ascii
    & diskpart.exe /s $commandPath
    if ($LASTEXITCODE -ne 0) { throw 'Could not create the OS partition on the isolated virtual disk.' }
    $partitions = @(Get-Partition -DiskNumber $diskNumber -ErrorAction Stop)
    $efiPartitions = @($partitions | Where-Object { [Guid]$_.GptType -eq $efiType })
    $osPartitions = @($partitions | Where-Object { [Guid]$_.GptType -eq $dataType })
    $reservedPartitions = @($partitions | Where-Object { [Guid]$_.GptType -eq $reservedType })
    if ($efiPartitions.Count -ne 1 -or $osPartitions.Count -ne 1 -or $reservedPartitions.Count -ne 1) { throw 'Unexpected virtual disk partition types. Refusing to apply Windows.' }
    # DriveLetter is often NUL for EFI partitions even after diskpart assigned
    # a letter. Map the partition's own volume GUID to a mounted drive letter
    # using the Windows mount manager; do not infer by label or disk number.
    if (-not ('LintelVolumeMapping' -as [type])) {
        Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class LintelVolumeMapping {
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    public static extern bool GetVolumeNameForVolumeMountPoint(string path, StringBuilder name, int length);
}
'@
    }
    function Find-PartitionLetter($partition) {
        $volumes = @($partition | Get-Volume -ErrorAction Stop)
        if ($volumes.Count -ne 1 -or -not $volumes[0].Path) { throw 'Could not resolve a unique virtual-disk volume.' }
        $volumePath = ([string]$volumes[0].Path).TrimEnd('\')
        $matches = @()
        foreach ($code in 65..90) {
            $letter = [char]$code
            $buffer = New-Object Text.StringBuilder 1024
            if ([LintelVolumeMapping]::GetVolumeNameForVolumeMountPoint("${letter}:\", $buffer, $buffer.Capacity) -and [string]::Equals($buffer.ToString().TrimEnd('\'), $volumePath, [StringComparison]::OrdinalIgnoreCase)) { $matches += [string]$letter }
        }
        if ($matches.Count -ne 1) { throw 'Could not map a unique drive letter to a virtual-disk volume.' }
        return $matches[0]
    }
    $esp = Find-PartitionLetter $efiPartitions[0]
    $os = Find-PartitionLetter $osPartitions[0]
    if ($esp -eq $os) { throw 'Virtual disk volume letters unexpectedly match.' }
    Write-Host ('Temporary virtual disk letters: EFI ' + $esp + ':, Windows ' + $os + ':')
    & dism.exe /Apply-Image "/ImageFile:$image" "/Index:$($selected.ImageIndex)" "/ApplyDir:${os}:\" /Compact /CheckIntegrity
    if ($LASTEXITCODE -ne 0) { throw 'DISM image application failed.' }
    & "$env:windir\System32\bcdboot.exe" "${os}:\Windows" /s "${esp}:" /f UEFI
    if ($LASTEXITCODE -ne 0) { throw 'ARM64 Windows boot-file preparation failed.' }
    $bootDirectory = "${esp}:\EFI\BOOT"
    New-Item -ItemType Directory -Path $bootDirectory -Force | Out-Null
    Copy-Item "${os}:\Windows\Boot\EFI\bootmgfw.efi" (Join-Path $bootDirectory 'BOOTAA64.EFI')
    $boot = [IO.File]::ReadAllBytes((Join-Path $bootDirectory 'BOOTAA64.EFI'))
    $peOffset = [BitConverter]::ToInt32($boot, 0x3c)
    if ([BitConverter]::ToUInt16($boot, $peOffset + 4) -ne 0xaa64) { throw 'Prepared EFI loader is not ARM64.' }
    Dismount-DiskImage -ImagePath $iso
    $isoMounted = $false
    if ($ownsISO) { Remove-Item -LiteralPath $iso }
    $disk = Get-DiskImage -ImagePath $vhd | Get-Disk
    if (@($disk).Count -ne 1 -or $disk.Number -ne $diskNumber -or $disk.IsBoot -or $disk.IsSystem -or $disk.Size -ne 64GB) { throw 'Refusing to operate on an unexpected virtual disk.' }
    Set-Disk -Number $disk.Number -IsOffline $true
    $device = '\\.\PhysicalDrive' + $disk.Number
    & python "$PSScriptRoot/pack_windows_disk.py" $device (Join-Path $output 'windows11.hvsparse') --logical-bytes $disk.Size
    if ($LASTEXITCODE -ne 0) { throw 'Disk transport packaging failed.' }
    @"
Experimental offline-provisioned Windows ARM64 disk. Not boot-tested.
Import windows11.hvsparse in Lintel. Only one disk format is needed.
No Windows activation, license, preconfigured administrator, or pairing data is included.
Complete Microsoft's setup and use your own license. See SHA256SUMS.
"@ | Set-Content (Join-Path $output 'READ-ME.txt')
} finally {
    $cleanupSafe = $true
    if ($isoMounted) {
        try { Dismount-DiskImage -ImagePath $iso -ErrorAction Stop | Out-Null }
        catch { $cleanupSafe = $false; Write-Warning ('Could not unmount ISO; temporary files retained at ' + $root + ': ' + $_.Exception.Message) }
    }
    if ($diskCreated -and (Test-Path -LiteralPath $vhd)) {
        try {
            $imageState = Get-DiskImage -ImagePath $vhd -ErrorAction Stop
            if ($imageState.Attached) { Dismount-DiskImage -ImagePath $vhd -ErrorAction Stop | Out-Null }
        } catch { $cleanupSafe = $false; Write-Warning ('Could not verify or detach VHDX; temporary files retained at ' + $root + ': ' + $_.Exception.Message) }
    }
    if ($cleanupSafe) { Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction SilentlyContinue }
}