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
    ('FAIL: ' + $_.Exception.Message) | Set-Content -LiteralPath (Join-Path $env:RUNNER_TEMP 'lintel-vhd-result.txt') -Encoding UTF8
    throw
} finally {
    if (Test-Path -LiteralPath $vhd) {
        $state = Get-DiskImage -ImagePath $vhd -ErrorAction Stop
        if ($state.Attached) { Dismount-DiskImage -ImagePath $vhd -ErrorAction Stop | Out-Null }
        if ((Get-DiskImage -ImagePath $vhd -ErrorAction Stop).Attached) { throw 'VHD remains attached; fixture retained.' }
    }
    Remove-Item -LiteralPath $root -Recurse -Force -ErrorAction Stop
}
