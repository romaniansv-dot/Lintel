from pathlib import Path
import plistlib
r=Path.cwd();s=r/'windows/ios/Sources'
p=s/'GuidedMachineSetup.swift';t=p.read_text()
if 'selectedISO' not in t:
 t=t.replace('    @State private var picker = false','    @State private var picker = false\n    @State private var selectedISO: ISOSelection?')
 t=t.replace('I have a disk — import it','Import Windows ISO or prepared disk')
 t=t.replace('            .fileImporter(isPresented:', '            .sheet(item: $selectedISO, onDismiss: refresh) { item in ISOImportView(vm: vm, source: item.url) }\n            .fileImporter(isPresented:')
 t=t.replace('case .success(let urls):\n                    importing', '''case .success(let urls):
                    if urls.count == 1, let file = urls.first, file.pathExtension.lowercased() == "iso" { selectedISO = ISOSelection(url: file); return }
                    if urls.contains(where: { $0.pathExtension.lowercased() == "iso" }) { message = "Import one ISO at a time, separately from prepared machine files."; return }
                    importing''')
 t=t.replace('            Section("I only have Windows installation media") {','            Section("I only have Windows installation media") {\n                NavigationLink("Import an ISO and convert automatically") { ISOImportView(vm: vm, source: nil) }')
 p.write_text(t)
p=s/'ISOImport.swift';t=p.read_text().replace('return data.isEmpty ? [:] : try JSONSerialization.jsonObject(with: data)','if data.isEmpty { return [:] }; return try JSONSerialization.jsonObject(with: data)');p.write_text(t)
p=s/'Info.plist';d=plistlib.loads(p.read_bytes());d['CFBundleShortVersionString']='0.4.0';d['CFBundleVersion']='4';p.write_bytes(plistlib.dumps(d))
p=r/'windows/ios/project.yml';p.write_text(p.read_text().replace('CFBundleShortVersionString: "0.3.0"','CFBundleShortVersionString: "0.4.0"').replace('CFBundleVersion: "3"','CFBundleVersion: "4"'))
p=r/'Makefile';t=p.read_text()
if 'test_iso_relay.py' not in t:t=t.replace('python3 windows/tests/test_cloud_pack.py','python3 windows/tests/test_cloud_pack.py\n\tpython3 windows/tests/test_iso_relay.py')
p.write_text(t)
p=r/'windows/scripts/prepare_windows_cloud.ps1';t=p.read_text()
if '$IsoPath' not in t:
 a=t.index('param(');b=t.index('$root =')
 t=t[:a]+'''param([Parameter(ParameterSetName='Download',Mandatory=$true)][string]$IsoUrl,
      [Parameter(ParameterSetName='Local',Mandatory=$true)][string]$IsoPath,
      [Parameter(Mandatory=$true)][string]$IsoSHA256)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'
if ($PSCmdlet.ParameterSetName -ne 'Local') {
    $uri = [Uri]$IsoUrl
    if ($uri.Scheme -ne 'https' -or $uri.UserInfo -or -not ($uri.Host.EndsWith('.microsoft.com') -or $uri.Host.EndsWith('.windowsupdate.com'))) { throw 'Only HTTPS Microsoft ISO URLs without credentials are accepted.' }
}
if ($IsoSHA256 -notmatch '^[0-9a-fA-F]{64}$') { throw 'Expected an ISO SHA-256.' }
'''+t[b:]
 t=t.replace("$iso = Join-Path $root 'windows.iso'",'''$ownsISO = $PSCmdlet.ParameterSetName -ne 'Local'
$iso = if ($ownsISO) { Join-Path $root 'windows.iso' } else { (Resolve-Path -LiteralPath $IsoPath).Path }
if (-not $ownsISO) {
    $item = Get-Item -LiteralPath $iso
    if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -or $item.Length -lt 64MB -or $item.Length -gt 16GB) { throw 'Invalid local ISO file.' }
}''')
 t=t.replace("    Write-Host 'Downloading Microsoft ISO (URL is not logged)…'", "    if ($ownsISO) {\n    Write-Host 'Downloading Microsoft ISO (URL is not logged)…'")
 t=t.replace('    if ((Get-FileHash $iso -Algorithm SHA256)', '    }\n    if ((Get-FileHash $iso -Algorithm SHA256)')
 t=t.replace('    Remove-Item $iso','    if ($ownsISO) { Remove-Item -LiteralPath $iso }')
 p.write_text(t)
print('ISO entry, safe local media provisioning and version 0.4 applied')
