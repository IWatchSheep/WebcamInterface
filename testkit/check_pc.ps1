# Checks the kit and writes down the state of this PC. Changes no setting and starts no camera.
$ErrorActionPreference = 'Continue'
Set-Location $PSScriptRoot
New-Item -ItemType Directory -Force results | Out-Null
$file = "results\check_pc_$(Get-Date -Format 'yyyy-MM-dd_HHmmss').txt"

# Not Get-FileHash: when it is missing or fails, a file must count as bad and not be passed over.
function Get-Sha256([string]$path) {
    try {
        $sha = [Security.Cryptography.SHA256]::Create()
        [BitConverter]::ToString($sha.ComputeHash([IO.File]::ReadAllBytes((Join-Path $PSScriptRoot $path)))) -replace '-'
    } catch { 'could not be read' }
}
$bad = 0; $checked = 0
$text = @(foreach ($line in Get-Content SHA256SUMS.txt) {
    $hash, $name = $line -split '  ', 2
    $checked++
    if (-not (Test-Path -LiteralPath $name)) { $bad++; "  MISSING: $name" }
    # You are meant to fill in the checklist, so it may differ
    elseif ((Get-Sha256 $name) -ne $hash -and $name -ne 'HARDWARE_CHECKLIST.md') { $bad++; "  CHANGED: $name" }
})
if ($checked -eq 0) { $bad++; $text = @('  SHA256SUMS.txt is empty or missing') }
$out = @("Checksums: $(if ($bad) { 'FAILED' } else { "OK, $checked files" })") + $text

$system = Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion'
$info = Get-CimInstance Win32_ComputerSystem
$out += "Windows: $((Get-CimInstance Win32_OperatingSystem).Caption) $($system.DisplayVersion), build $($system.CurrentBuild).$($system.UBR)"
$out += "PC: $($info.Manufacturer) $($info.Model), $([math]::Round($info.TotalPhysicalMemory / 1GB)) GB"
$out += "Processor: $((Get-CimInstance Win32_Processor | Select-Object -First 1).Name)"
$state = (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\CI\Policy' -ErrorAction SilentlyContinue).VerifiedAndReputablePolicyState
$out += "Smart App Control: $(switch ($state) { 0 { 'off' } 1 { 'on' } 2 { 'evaluation' } default { 'unknown' } })"

# Programs that could bring files the packages should bring themselves
$lists = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*', 'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\*', 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\*'
$programs = @(Get-ItemProperty $lists -ErrorAction SilentlyContinue | Where-Object DisplayName | ForEach-Object DisplayName | Sort-Object -Unique)
$tools = @($programs | Where-Object { $_ -match '^(Visual Studio|Microsoft Visual Studio|CLion|JetBrains|Qt\b|CMake|Windows Software Development Kit|MSYS2|LLVM)' })
foreach ($folder in "$env:ProgramFiles\Microsoft Visual Studio", "${env:ProgramFiles(x86)}\Microsoft Visual Studio", 'C:\Qt', "$env:USERPROFILE\Qt") {
    if (Test-Path $folder) { $tools += "Folder: $($folder -replace [regex]::Escape($env:USERPROFILE), '(user folder)')" }
}
$out += "Clean PC: $(if ($tools) { 'no' } else { 'yes' })"
$out += $tools | ForEach-Object { "  Found: $_" }
foreach ($dll in 'vcruntime140.dll', 'vcruntime140_1.dll', 'msvcp140.dll') {
    $path = "$env:SystemRoot\System32\$dll"
    $out += "Visual C++ runtime in Windows, ${dll}: $(if (Test-Path $path) { (Get-Item $path).VersionInfo.FileVersion } else { 'not there' })"
}
$out += $programs | Where-Object { $_ -match 'Visual C\+\+.*Redistributable' } | ForEach-Object { "  Installed: $_" }

# Names and drivers only. Serial numbers are left out.
$cameras = @(Get-CimInstance Win32_PnPEntity | Where-Object { $_.PNPClass -in 'Camera', 'Image' -and $_.Present })
$out += "Cameras: $($cameras.Count)"
foreach ($camera in $cameras) {
    $driver = Get-PnpDeviceProperty -InstanceId $camera.DeviceID -KeyName DEVPKEY_Device_DriverVersion -ErrorAction SilentlyContinue
    $out += "  $($camera.Name), service $($camera.Service), driver $($driver.Data), status $($camera.Status)"
}
$out | Tee-Object -FilePath $file
"Written to $file"
if ($bad) { exit 1 }
