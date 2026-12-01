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
    $commands = @"
select disk $diskNumber
convert gpt
create partition efi size=260
format quick fs=fat32 label="LINTEL_EFI"
assign
create partition msr size=16
create partition primary
format quick fs=ntfs label="LintelWindows"
assign
exit
"@
    $commandPath = Join-Path $root 'format-virtual-disk.txt'
    $commands | Set-Content -LiteralPath $commandPath -Encoding ascii
    & diskpart.exe /s $commandPath
    if ($LASTEXITCODE -ne 0) { throw 'Could not partition the isolated virtual disk.' }
    # diskpart chooses free letters at assignment time, avoiding a stale or
    # incomplete Get-Volume snapshot. Resolve them only from our validated disk.
    $partitions = @(Get-Partition -DiskNumber $diskNumber -ErrorAction Stop)
    $efiPartitions = @($partitions | Where-Object { $_.PartitionNumber -eq 1 })
    $osPartitions = @($partitions | Where-Object { $_.PartitionNumber -eq 3 })
    if ($efiPartitions.Count -ne 1 -or $osPartitions.Count -ne 1) { throw 'Unexpected virtual disk partition layout. Refusing to apply Windows.' }
    $efiPartition = $efiPartitions[0]; $osPartition = $osPartitions[0]
    # Log exact values before the guard so a mismatch can be diagnosed without
    # relaxing checks or modifying any other disk. Access paths can reveal local
    # mount paths; review the transcript before sharing it.
    foreach ($p in @($efiPartition, $osPartition)) {
        $letterCode = if ($null -eq $p.DriveLetter) { 'null' } else { [string][int][char]$p.DriveLetter }
        Write-Host ('Partition diagnostic: disk={0} partition={1} GPT={2} letter={3} letterCode={4} accessPaths={5} hidden={6} offline={7}' -f $diskNumber, $p.PartitionNumber, $p.GptType, $p.DriveLetter, $letterCode, ($p.AccessPaths -join ';'), $p.IsHidden, $p.IsOffline)
    }
    if ([Guid]$efiPartition.GptType -ne [Guid]'c12a7328-f81f-11d2-ba4b-00a0c93ec93b' -or [Guid]$osPartition.GptType -ne [Guid]'ebd0a0a2-b9e5-4433-87c0-68b6b72699c7' -or -not $efiPartition.DriveLetter -or -not $osPartition.DriveLetter -or $efiPartition.DriveLetter -eq $osPartition.DriveLetter) { throw 'Virtual disk partition types or drive letters did not match. Refusing to apply Windows.' }
    $esp = [string]$efiPartition.DriveLetter; $os = [string]$osPartition.DriveLetter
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