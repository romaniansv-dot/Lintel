# SPDX-License-Identifier: GPL-2.0-or-later
# Integration test: an isolated, disposable VHDX on a GitHub-hosted runner.
# No Windows image is applied and no physical disk is intentionally selected.
$ErrorActionPreference = 'Stop'
$root = Join-Path $env:RUNNER_TEMP ('lintel-vhd-fixture-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root | Out-Null
$vhd = Join-Path $root 'windows.vhdx'
try {
    $source = Get-Content -LiteralPath (Join-Path $env:GITHUB_WORKSPACE 'windows/scripts/prepare_windows_cloud.ps1') -Raw
    $first = $source.IndexOf('    # diskpart scripts use ASCII;')
    $last = $source.IndexOf('    & dism.exe /Apply-Image', $first)
    if ($first -lt 0 -or $last -le $first) { throw 'Could not locate production virtual disk setup.' }
    $block = [scriptblock]::Create($source.Substring($first, $last - $first))
    & $block
    Write-Host 'PASS: production virtual disk setup and partition verification.'
    'PASS: disposable VHD fixture' | Set-Content -LiteralPath (Join-Path $env:RUNNER_TEMP 'lintel-vhd-result.txt') -Encoding UTF8
} catch {
    $failure = $_.Exception.Message
    try {
        $testDisk = @(Get-DiskImage -ImagePath $vhd -ErrorAction Stop | Get-Disk -ErrorAction Stop)
        if ($testDisk.Count -eq 1 -and -not $testDisk[0].IsBoot -and -not $testDisk[0].IsSystem) {
            $summary = @(Get-Partition -DiskNumber $testDisk[0].Number -ErrorAction Stop | ForEach-Object {
                $kind = ([string]$_.GptType).Trim('{}')
                if ($kind.Length -gt 8) { $kind = $kind.Substring(0, 8) }
                '{0}:{1}/{2}' -f $_.PartitionNumber, $kind, [int][char]$_.DriveLetter
            }) -join ','
            $volumes = @(Get-Volume -ErrorAction Stop | Where-Object { $_.FileSystemLabel -in @('LINTEL_EFI','LintelWindows') } | ForEach-Object { '{0}:{1}' -f $_.FileSystemLabel, [int][char]$_.DriveLetter }) -join ','
            Add-Type -TypeDefinition @'
using System; using System.Text; using System.Runtime.InteropServices;
public static class LintelVolumeTest {
  [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
  public static extern bool GetVolumeNameForVolumeMountPoint(string path, StringBuilder name, int length);
}
'@
            $efi = @(Get-Partition -DiskNumber $testDisk[0].Number | Where-Object { [string]$_.GptType -eq '{c12a7328-f81f-11d2-ba4b-00a0c93ec93b}' })
            $efiVol = @($efi | Get-Volume)
            $matches = @()
            foreach ($code in 67..90) {
                $letter = [char]$code; $buf = New-Object Text.StringBuilder 1024
                if ([LintelVolumeTest]::GetVolumeNameForVolumeMountPoint("${letter}:\", $buf, $buf.Capacity)) {
                    if ($efiVol.Count -eq 1 -and $buf.ToString().TrimEnd('\') -eq ([string]$efiVol[0].Path).TrimEnd('\')) { $matches += [string]$letter }
                }
            }
            $failure = 'EFIvol=' + $efiVol.Count + ' paths=' + ($matches -join ',') + ' vol=' + $volumes + ' all=' + $summary + ' ' + $failure
        }
    } catch { $failure += ' diagnostic-error' }
    ('FAIL: ' + $failure) | Set-Content -LiteralPath (Join-Path $env:RUNNER_TEMP 'lintel-vhd-result.txt') -Encoding UTF8
    throw
} finally {
    if (Test-Path -LiteralPath $vhd) {
        $state = Get-DiskImage -ImagePath $vhd -ErrorAction Stop
        if ($state.Attached) { Dismount-DiskImage -ImagePath $vhd -ErrorAction Stop | Out-Null }
        if ((Get-DiskImage -ImagePath $vhd -ErrorAction Stop).Attached) { throw 'VHD remains attached; fixture retained.' }
    }
    Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction Stop
}
