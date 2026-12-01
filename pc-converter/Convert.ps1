# SPDX-License-Identifier: GPL-2.0-or-later
# Modified 2026-12-01: validate diskpart working path and report copy failures.
$ErrorActionPreference = 'Stop'
$transcript = $false
try {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = [Security.Principal.WindowsPrincipal]::new($identity)
    if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) { throw 'Run the EXE as administrator.' }
    $python = $null
    if (Get-Command py.exe -ErrorAction SilentlyContinue) {
        $candidate = & py.exe -3 -c 'import sys; print(sys.executable)' 2>$null
        if ($LASTEXITCODE -eq 0 -and $candidate -and (Test-Path -LiteralPath "$candidate")) { $python = "$candidate" }
    }
    if (-not $python) {
        $command = Get-Command python.exe -ErrorAction SilentlyContinue
        if ($command -and $command.Source -notlike '*\WindowsApps\*') { $python = $command.Source }
    }
    if (-not $python) { throw 'Python was not found. Install Python 3.11+ from python.org with Add python.exe to PATH, then reopen this EXE.' }
    & $python -c 'import sys; sys.exit(0 if sys.version_info >= (3,11) else 1)'
    if ($LASTEXITCODE -ne 0) { throw 'Python 3.11 or newer is required.' }
    $env:PATH = (Split-Path -Parent $python) + ';' + $env:PATH
    foreach ($command in @('Get-WindowsImage','Mount-DiskImage','Get-DiskImage','Get-Disk','Set-Disk')) {
        if (-not (Get-Command $command -ErrorAction SilentlyContinue)) { throw ('Missing Windows tool: ' + $command + '. A full Windows 10/11 installation with DISM and Storage tools is required.') }
    }
    # Resolve the real Downloads folder, including redirected Downloads locations.
    $shell = New-Object -ComObject Shell.Application
    $downloadsFolder = $shell.NameSpace('shell:Downloads')
    if (-not $downloadsFolder) { throw 'Could not locate your Downloads folder.' }
    $downloads = $downloadsFolder.Self.Path
    if (-not $downloads -or -not [IO.Path]::IsPathRooted($downloads)) { throw 'Downloads did not resolve to a filesystem folder.' }
    $finalRoot = Join-Path $downloads 'LINTEL'
    $runName = 'Windows-' + (Get-Date -Format 'yyyyMMdd-HHmmss') + '-' + [Guid]::NewGuid().ToString('N').Substring(0,8)
    $finalFolder = Join-Path $finalRoot $runName
    Add-Type -AssemblyName System.Windows.Forms
    $picker = New-Object System.Windows.Forms.OpenFileDialog
    $picker.Title = 'Choose your Windows 11 ARM64 ISO (not x64)'
    $picker.Filter = 'Windows ISO (*.iso)|*.iso'
    $picker.CheckFileExists = $true
    if ($picker.ShowDialog() -ne [Windows.Forms.DialogResult]::OK) { Write-Host 'Cancelled.'; exit 0 }
    $iso = $picker.FileName
    $picker.Dispose()
    $item = Get-Item -LiteralPath $iso
    if ($item.Length -lt 64MB -or $item.Length -gt 16GB) { throw 'The ISO must be between 64 MiB and 16 GiB.' }
    $folder = New-Object System.Windows.Forms.FolderBrowserDialog
    $folder.Description = 'Choose LOCAL working storage with at least 40 GB free. After success the result is copied to Downloads\LINTEL; allow space there for the finished disk too.'
    $folder.ShowNewFolderButton = $true
    if ($folder.ShowDialog() -ne [Windows.Forms.DialogResult]::OK) { Write-Host 'Cancelled.'; exit 0 }
    $base = $folder.SelectedPath
    $folder.Dispose()
    if ($base -match '[^\x20-\x7E]') { throw 'Choose a working folder with only ASCII characters in its path. The Windows disk tool cannot safely handle this path.' }
    $drive = [IO.Path]::GetPathRoot($base)
    if ($drive -notmatch '^[A-Za-z]:\\$') { throw 'Choose a local drive, not a network/UNC folder.' }
    $volume = Get-Volume -DriveLetter $drive.Substring(0,1)
    if ($volume.FileSystemType -notin @('NTFS','ReFS')) { throw 'Choose an NTFS or ReFS working drive for the virtual disk.' }
    if ($volume.SizeRemaining -lt 40GB) { throw 'At least 40 GB free is required on the working drive after downloading your ISO. More is recommended.' }
    Write-Host ('ISO: ' + $iso)
    Write-Host ('Working parent: ' + $base)
    Write-Host ('Finished output: ' + $finalFolder)
    Write-Host 'Creates its OWN temporary virtual disk and preserves your ISO. Does not format a selected host physical disk.'
    Write-Host 'This may take a long time. Windows license/activation are not included. Actual guest boot remains unverified.'
    if ((Read-Host 'Type CONVERT to begin') -cne 'CONVERT') { Write-Host 'Cancelled.'; exit 0 }
    $env:LINTEL_OUTPUT = Join-Path $base ('Lintel-Work-' + $runName)
    New-Item -ItemType Directory -Path $env:LINTEL_OUTPUT | Out-Null
    $env:RUNNER_TEMP = Join-Path $env:LINTEL_OUTPUT '.work'
    New-Item -ItemType Directory -Path $env:RUNNER_TEMP | Out-Null
    Start-Transcript -Path (Join-Path $env:LINTEL_OUTPUT 'conversion.log') | Out-Null
    $transcript = $true
    Write-Host 'Hashing ISO. Use official Microsoft media; this hash does not authenticate the publisher.'
    $sha = (Get-FileHash -LiteralPath $iso -Algorithm SHA256).Hash
    & (Join-Path $PSScriptRoot 'prepare_windows_local.ps1') -IsoPath $iso -IsoSHA256 $sha
    $result = Join-Path $env:LINTEL_OUTPUT 'windows11.hvsparse'
    if (-not (Test-Path -LiteralPath $result)) { throw 'No prepared disk was produced. See conversion.log.' }
    Write-Host ('Prepared working disk: ' + $result)
    Write-Host ('Copying successful output to: ' + $finalFolder)
    Stop-Transcript | Out-Null
    $transcript = $false
    # Keep the working result intact if copying to Downloads fails or is interrupted.
    $files = @(Get-ChildItem -LiteralPath $env:LINTEL_OUTPUT -File)
    [long]$required = ($files | Measure-Object -Property Length -Sum).Sum
    $destinationDrive = New-Object IO.DriveInfo ([IO.Path]::GetPathRoot($downloads))
    if ($destinationDrive.AvailableFreeSpace -lt ($required + 256MB)) { throw ('Not enough free space in Downloads for the finished files. Working output is preserved at ' + $env:LINTEL_OUTPUT) }
    New-Item -ItemType Directory -Path $finalRoot -Force | Out-Null
    $partial = Join-Path $finalRoot ('.partial-' + $runName)
    New-Item -ItemType Directory -Path $partial | Out-Null
    foreach ($file in $files) { Copy-Item -LiteralPath $file.FullName -Destination (Join-Path $partial $file.Name) -ErrorAction Stop }
    # Verify the disk before labelling this run complete. Existing runs are never overwritten.
    $copiedResult = Join-Path $partial 'windows11.hvsparse'
    if ((Get-FileHash -LiteralPath $result -Algorithm SHA256).Hash -ne (Get-FileHash -LiteralPath $copiedResult -Algorithm SHA256).Hash) { throw 'Downloaded-folder copy verification failed. Working output is preserved.' }
    Rename-Item -LiteralPath $partial -NewName $runName -ErrorAction Stop
    $result = Join-Path $finalFolder 'windows11.hvsparse'
    Write-Host ('DONE: ' + $result) -ForegroundColor Green
    Write-Host ('A backup working copy remains at: ' + $env:LINTEL_OUTPUT)
    Write-Host 'Copy windows11.hvsparse to your iPad and import it in Lintel. Keep your existing code.fd and vars.fd.'
    Write-Host 'The disk has not been boot-tested. Complete Microsoft first-run setup and activate with your own license.'
    Start-Process explorer.exe -ArgumentList ('/select,"' + $result + '"')
    exit 0
} catch {
    Write-Host ('ERROR: ' + $_.Exception.Message) -ForegroundColor Red
    Write-Host $_.ScriptStackTrace
    if ($env:LINTEL_OUTPUT) { Write-Host ('Output/log folder: ' + $env:LINTEL_OUTPUT) }
    if ($partial -and (Test-Path -LiteralPath $partial)) { Write-Host ('Incomplete copy retained at: ' + $partial) }
    exit 1
} finally {
    if ($transcript) { Stop-Transcript | Out-Null }
}
