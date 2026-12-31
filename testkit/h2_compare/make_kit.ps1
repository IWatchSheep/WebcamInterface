# Collects the H2 comparison kit into a new folder:  pwsh -File testkit\h2_compare\make_kit.ps1 -Output FOLDER
# Uses the finished Release build and the C++ runtime files of the newest installed compiler.
param([Parameter(Mandatory)][string]$Output)
$ErrorActionPreference = 'Stop'
if (Test-Path $Output) { "$Output exists already."; exit 1 }
$source = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$studio = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -property installationPath
$runtime = Get-ChildItem "$studio\VC\Redist\MSVC\*\x64\Microsoft.VC*.CRT" -Directory | Sort-Object { [version]$_.Parent.Parent.Name } | Select-Object -Last 1
$folder = (New-Item -ItemType Directory $Output).FullName
New-Item -ItemType Directory "$folder\program" | Out-Null
Copy-Item "$source\build\Release\lifecycle_check.exe", "$source\build\Release\capture_probe.exe", "$source\build\Release\webcam_interface.dll" "$folder\program"
Copy-Item "$runtime\msvcp140.dll", "$runtime\vcruntime140.dll", "$runtime\vcruntime140_1.dll" "$folder\program"
Copy-Item "$PSScriptRoot\START_TEST.cmd", "$PSScriptRoot\run_test.ps1", "$PSScriptRoot\h2_test.ps1", "$PSScriptRoot\INSTRUCTIONS.txt", "$source\tools\lifecycle_series.ps1", "$source\LICENSE" $folder
$sums = Get-ChildItem $folder -Recurse -File | Sort-Object FullName | ForEach-Object {
    "$((Get-FileHash $_.FullName).Hash.ToLower()) *$($_.FullName.Substring($folder.Length + 1).Replace('\', '/'))" }
[IO.File]::WriteAllText("$folder\SHA256SUMS.txt", (($sums -join "`r`n") + "`r`n"))
$sums
