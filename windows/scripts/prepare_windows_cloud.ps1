# SPDX-License-Identifier: GPL-2.0-or-later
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
    $used = (Get-Volume).DriveLetter
    $letters = @('Z','Y','X','W','V','U','T','S','R','Q') | Where-Object { $used -notcontains $_ }
    if ($letters.Count -lt 2) { throw 'No free drive letters for temporary virtual disk.' }
    $esp = $letters[0]; $os = $letters[1]
    # All destructive diskpart commands target this newly-created VHDX, never a physical host disk.
    $commands = @"
create vdisk file="$vhd" maximum=65536 type=expandable
select vdisk file="$vhd"
attach vdisk
convert gpt
create partition efi size=260
format quick fs=fat32 label="LINTEL_EFI"
assign letter=$esp
create partition msr size=16
create partition primary
format quick fs=ntfs label="LintelWindows"
assign letter=$os
exit
"@
    $commandPath = Join-Path $root 'create-virtual-disk.txt'
    $commands | Set-Content $commandPath -Encoding ascii
    $diskCreated = $true
    & diskpart.exe /s $commandPath
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path "${os}:\") -or -not (Test-Path "${esp}:\")) { throw 'Could not create and format the isolated virtual disk.' }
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
    if (-not $disk -or $disk.IsBoot -or $disk.IsSystem -or $disk.Size -ne 64GB) { throw 'Refusing to operate on an unexpected virtual disk.' }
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
    if ($isoMounted) { Dismount-DiskImage -ImagePath $iso -ErrorAction SilentlyContinue }
    if ($diskCreated -and (Test-Path $vhd)) { Dismount-DiskImage -ImagePath $vhd -ErrorAction SilentlyContinue }
    Remove-Item $root -Recurse -Force -ErrorAction SilentlyContinue
}