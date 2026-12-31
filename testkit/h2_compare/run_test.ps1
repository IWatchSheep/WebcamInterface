# Part 1, the H2 comparison on another PC: does the library lose no handles without help?
# Part 2, the formal test H2 (h2_test.ps1), with its own permission.
# Checks the kit and the camera, asks for permission, runs the series "Compare" under its time limits,
# reads the camera's power state from outside meanwhile, and collects everything in "results".
# Works in Windows PowerShell 5.1. Changes nothing outside "results" except temporary files.
param([switch]$CheckOnly) # Checks everything and turns no camera on
$ErrorActionPreference = 'Stop'
$cameraName = 'USB 2.0 Camera'
$cameraId = 'VID_1BD1&PID_284F'
$limit = 10 # Handles from round 5 to 20, as in test H2. Not to be changed.
$trialLimit = 30 # Seconds for the trial without a camera, which normally takes about one
# The runs of the series "Compare", and the rounds each must have been judged over.
$expected = [ordered]@{
    '01_open' = 5, 20; '02_library' = 5, 20; '03_open-persistent-com' = 5, 20; '04_library-persistent-com' = 5, 20
    '05_open-persistent' = 5, 20; '06_library-persistent' = 5, 20; '07_library-persistent-idle' = 1, 2; '08_library-idle' = 1, 2
}
$program = Join-Path $PSScriptRoot 'program\lifecycle_check.exe'
$probe = Join-Path $PSScriptRoot 'program\capture_probe.exe'
$results = Join-Path $PSScriptRoot 'results'

function Stop-Test($text) { Write-Host "`nNOT STARTED: $text" -ForegroundColor Red; exit 1 }
function Write-Lines($file, $lines) { [IO.File]::WriteAllText($file, (($lines -join "`r`n") + "`r`n")) }

Write-Host '1. Checking the files ...'
$listed = @{}
foreach ($line in [IO.File]::ReadAllLines((Join-Path $PSScriptRoot 'SHA256SUMS.txt'))) {
    if ($line -notmatch '^([0-9a-f]{64}) \*(.+)$') { Stop-Test "SHA256SUMS.txt has a bad line: $line" }
    $hash = $Matches[1]; $name = $Matches[2]; $listed[$name] = $true
    $path = Join-Path $PSScriptRoot $name
    if (-not (Test-Path -LiteralPath $path)) { Stop-Test "$name is missing. Copy the folder again." }
    if ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash -ne $hash) { Stop-Test "$name is damaged or was changed. Copy the folder again." }
}
foreach ($file in Get-ChildItem -LiteralPath (Join-Path $PSScriptRoot 'program') -Force) {
    if (-not $listed.ContainsKey("program/$($file.Name)")) { Stop-Test "program\$($file.Name) does not belong to the kit." }
}
Write-Host "   $($listed.Count) files are right."

Write-Host '2. Starting the programs without a camera ...'
foreach ($try in @($program, '--mode com-mf --cycles 3 --settle 100 --from 1 --persistent-com'), @($probe, '--seconds 1')) {
$start = New-Object Diagnostics.ProcessStartInfo $try[0], $try[1]
$start.UseShellExecute = $false
$start.RedirectStandardOutput = $true
$trial = [Diagnostics.Process]::Start($start)
$output = $trial.StandardOutput.ReadToEndAsync()
if (-not $trial.WaitForExit($trialLimit * 1000)) {
    try { $trial.Kill() } catch { }
    $gone = $trial.WaitForExit(10000)
    Stop-Test "The program did not finish within $trialLimit seconds and was $(if ($gone) { 'stopped' } else { 'told to stop, but is still there' }). No camera was involved."
}
$lines = if ($output.Wait(5000)) { $output.Result -split "`r?`n" } else { @() }
if ($trial.ExitCode -ne 0 -or $lines -cnotcontains 'OK') { $lines | Write-Host; Stop-Test "The program does not run here (exit code $($trial.ExitCode))." }
}
Write-Host '   They work.'

Write-Host '3. Looking for the camera. It is not turned on ...'
$named = @(Get-PnpDevice -Class Camera, Image -PresentOnly -ErrorAction SilentlyContinue | Where-Object { $_.FriendlyName -ceq $cameraName })
if ($named.Count -ne 1) { Stop-Test "$($named.Count) cameras are called `"$cameraName`". Exactly one must be connected." }
$device = $named[0].InstanceId
if ($device -notlike "*$cameraId*") { Stop-Test "The camera is $device, not the expected $cameraId." }
if ($named[0].Status -ne 'OK') { Stop-Test "Windows reports the camera as $($named[0].Status)." }
Write-Host "   Found: $cameraName, $device"
$busy = @(Get-Process lifecycle_check, capture_probe, camera_rate_check, webcam_viewer -ErrorAction SilentlyContinue)
if ($busy.Count -gt 0) { Stop-Test "Close this program first: $(($busy | ForEach-Object ProcessName) -join ', ')" }
$windows = Get-CimInstance Win32_OperatingSystem
Write-Host "   $($windows.Caption) $($windows.Version)"
if ($CheckOnly) { Write-Host "`nEverything is ready. No camera was turned on."; exit 0 }

Write-Host "`nPART 1 of 2, the comparison. It starts and stops this camera 124 times. It takes about 5 minutes."
Write-Host 'Pictures are not shown, saved or sent. Close other programs that use the camera, and do not unplug it.'
if ((Read-Host 'Type YES to allow it') -cne 'YES') { Stop-Test 'Not allowed. The camera was not turned on.' }

# The camera's power state, read from outside about three times a second. D0 is on, D3 is off.
$flag = Join-Path ([IO.Path]::GetTempPath()) "h2_compare_$PID.stop"
$power = Join-Path ([IO.Path]::GetTempPath()) "h2_compare_$PID.csv"
$sampler = Start-Job -ArgumentList $device, $flag, $power {
    param($device, $flag, $power)
    [IO.File]::AppendAllText($power, "time,state`r`n")
    while (-not (Test-Path $flag)) {
        try { $state = "D$([BitConverter]::ToInt32((Get-PnpDeviceProperty -InstanceId $device -KeyName 'DEVPKEY_Device_PowerData').Data, 4) - 1)" } catch { $state = '?' }
        [IO.File]::AppendAllText($power, "$(Get-Date -Format 'HH:mm:ss.fff'),$state`r`n")
        Start-Sleep -Milliseconds 200
    }
}
$before = @(Get-ChildItem -LiteralPath $results -Directory -ErrorAction SilentlyContinue | ForEach-Object Name)
$console = New-Object 'Collections.Generic.List[string]'
try {
    Start-Sleep 3
    $ErrorActionPreference = 'Continue' # An error text of the series must be recorded, not end this script.
    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'lifecycle_series.ps1') -Series Compare -Camera $cameraName -Program $program -OutputFolder $results -CameraPermission 2>&1 |
        ForEach-Object { Write-Host "$_"; $console.Add("$_") }
    $code = $LASTEXITCODE
    $ErrorActionPreference = 'Stop'
    Start-Sleep 3
} finally {
    [IO.File]::WriteAllText($flag, 'stop')
    $sampler | Wait-Job -Timeout 15 | Out-Null
    $sampler | Remove-Job -Force
    Remove-Item $flag -ErrorAction SilentlyContinue
}
$folder = @(Get-ChildItem -LiteralPath $results -Directory -ErrorAction SilentlyContinue | Where-Object { $before -notcontains $_.Name })
if ($folder.Count -ne 1) { Write-Host 'FAILED: the series wrote no results.' -ForegroundColor Red; exit 1 }
$folder = $folder[0].FullName
if (Test-Path $power) { Move-Item $power (Join-Path $folder 'POWER.csv') }
Write-Lines (Join-Path $folder 'CONSOLE.txt') $console

$driver = (Get-PnpDeviceProperty -InstanceId $device -KeyName 'DEVPKEY_Device_DriverVersion').Data
$service = (Get-PnpDeviceProperty -InstanceId $device -KeyName 'DEVPKEY_Device_Service').Data
$text = @("Windows: $($windows.Caption) $($windows.Version)", "Camera: $cameraName, $device", "Driver: $service $driver",
    "Program: $((Get-FileHash $program).Hash.ToLower())", "Series exit code: $code",
    "Probe: $((Get-FileHash $probe).Hash.ToLower())", "Library: $((Get-FileHash (Join-Path $PSScriptRoot 'program\webcam_interface.dll')).Hash.ToLower())",
    "Programs left: $(@(Get-Process lifecycle_check -ErrorAction SilentlyContinue).Count)", '',
    "Handle growth from round 5 to 20, unchanged limit of H2: $limit")
$valid = 0
foreach ($name in $expected.Keys) {
    $from, $to = $expected[$name]
    $path = Join-Path $folder "$name.txt"
    if (-not (Test-Path -LiteralPath $path)) { $text += "${name}: NOT MEASURED"; continue }
    $lines = [IO.File]::ReadAllLines($path)
    # Valid means measured as planned. How many handles were lost does not matter for that.
    $problems = @()
    $verdict = $lines | Where-Object { $_ -cin 'OK', 'FAILED', 'UNCERTAIN' } | Select-Object -Last 1
    if ($verdict -cne 'OK') { $problems += "verdict $(if ($verdict) { $verdict } else { 'missing' })" }
    if (-not ($lines -clike 'Run * verdict OK, exit code 0,*, ended by itself True, processes left 0')) { $problems += 'the time limit script did not confirm the run' }
    if ($lines -cnotcontains "Rounds completed: $to of $to") { $problems += "not $to of $to rounds completed" }
    $numbers = @($lines | Where-Object { $_ -match '^Round (\d+):' } | ForEach-Object { [int]($_ -replace '^Round (\d+):.*$', '$1') })
    if (($numbers -join ' ') -ne ((1..$to) -join ' ')) { $problems += "not every round from 1 to $to is there" }
    $judged = 'no growth measured'
    $change = $null
    foreach ($line in $lines) { if ($line -match "^Round $from to ${to}: ([+-]\d+) handles") { $change = [int]$Matches[1] } }
    if ($null -eq $change) { $problems += "no growth from round $from to $to" } else {
        $judged = "$(if ($change -ge 0) { '+' })$change handles (round $from to $to)"
        if ($to -ne 20) { $judged += ', not judged' } elseif ($change -le $limit) { $judged += ', within the limit' } else { $judged += ', OVER THE LIMIT' }
    }
    # The first type table. Its last column must be numbers that add up to the change of all handles.
    $types = @(); $sum = 0; $rows = 0; $all = $null; $inside = $false
    foreach ($line in $lines) {
        if ($line -ceq "Change = last round minus round $from") { $inside = $true; continue }
        if (-not $inside) { continue }
        if ($line -eq '') { break }
        if ($line -match '^  (\S.*?)\s{2,}.*\s([+-]?\d+)$') {
            $type = $Matches[1]; $number = [int]$Matches[2]
            if ($type -eq 'All handles') { $all = $number } elseif ($type -ne 'Threads') { $rows++; $sum += $number; if ($number -ne 0) { $types += "$type $($Matches[2])" } }
        }
    }
    if ($rows -eq 0 -or $null -eq $all -or $sum -ne $all -or $all -ne $change) { $problems += 'the handle types are missing or do not add up' }
    if ($problems.Count -eq 0) { $valid++ }
    $text += "${name}: $(if ($problems.Count) { "NOT VALID ($($problems -join '; '))" } else { 'valid' }), $judged, types: $(if ($types.Count) { $types -join ', ' } else { 'none' })"
}
$complete = $code -eq 0 -and $valid -eq $expected.Count
$text += '', "Valid measurements: $valid of $($expected.Count)", "Measurement: $(if ($complete) { 'COMPLETE' } else { 'NOT COMPLETE' })"
Write-Lines (Join-Path $folder 'SUMMARY.txt') $text
function Write-Sums {
$sums = Get-ChildItem -LiteralPath $folder -File | Where-Object Name -ne 'SHA256SUMS.txt' | Sort-Object Name | ForEach-Object { "$((Get-FileHash -LiteralPath $_.FullName).Hash.ToLower()) *$($_.Name)" }
Write-Lines (Join-Path $folder 'SHA256SUMS.txt') $sums
}
Write-Sums

Write-Host ''
$text | Write-Host
Write-Host "`nThe results are in $folder"
if (-not $complete) { Write-Host 'Do not run it again. Bring the results back first, so the cause can be found.' -ForegroundColor Yellow; exit 1 }

Write-Host "`nPART 2 of 2, the formal test H2. It starts and stops this camera 21 times and takes about 1 minute."
Write-Host 'Use the usual bright light. Pictures are not shown, saved or sent.'
if ((Read-Host 'Type YES to allow it') -cne 'YES') { Write-Host 'Part 2 was not run. Part 1 is saved.' -ForegroundColor Yellow; exit 1 }
& powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot 'h2_test.ps1') -Folder $folder -Program $probe -Camera $cameraName -CameraPermission | Write-Host
$code = $LASTEXITCODE
Write-Sums
Write-Host "`nAll results are in $folder"
if ($code -ne 0) { Write-Host 'Do not run it again. Bring the results back first, so the cause can be found.' -ForegroundColor Yellow; exit 1 }
