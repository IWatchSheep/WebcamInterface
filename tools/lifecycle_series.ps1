# Runs a series of lifecycle_check experiments, each in a new process with a time limit, for test H2.
#
# A camera driver may block any call, so the time limit is kept here, outside the program. The series
# stops at the first run that fails, is uncertain, runs out of time or leaves a process behind, so a
# camera in an unknown state is not used again. Every run is written to its own file with its exact
# command. Series that turn a camera on need -CameraPermission, given only after the Author agreed.
# Works in PowerShell 7 and in Windows PowerShell 5.1.
param(
    [Parameter(Mandatory)][ValidateSet('NoCamera', 'Pilot', 'Compare', 'Main', 'Long')][string]$Series,
    [string]$Camera = 'USB 2.0 Camera',
    [string]$Program = (Join-Path $PSScriptRoot '..\build\Release\lifecycle_check.exe'),
    [string]$OutputFolder = (Join-Path $PSScriptRoot '..\out\lifecycle'),
    [switch]$CameraPermission
)
$ErrorActionPreference = 'Stop'
if ($Camera.Contains('"')) { 'The name cannot contain quotation marks.'; exit 2 }
$Program = (Resolve-Path $Program).Path

# Adds each line to the file and passes it on. Always UTF-8: the two PowerShell versions differ in their own choice.
function Write-Log([string]$File) { process { [IO.File]::AppendAllText($File, "$_`r`n"); $_ } }

# The mode this library chose for the camera in H1 to H7 ("Source: 640x480, YUY2, 30 fps offered").
$cameraMode = @('--format', 'YUY2', '--width', '640', '--height', '480', '--fps', '30')
function Plain($mode, $rounds, $from, [switch]$Persistent) {
    $arguments = @('--mode', $mode, '--camera', $Camera) + $cameraMode + @('--cycles', "$rounds", '--frames', '30', '--from', "$from")
    if ($Persistent) { $arguments += '--persistent-mf' }
    $arguments
}
function Library($rounds, $from, [switch]$Persistent) {
    $arguments = @('--mode', 'library', '--camera', $Camera, '--assume-progressive', '--cycles', "$rounds", '--frames', '30', '--from', "$from")
    if ($Persistent) { $arguments += '--persistent-mf' }
    $arguments
}

$runs = switch ($Series) {
    'NoCamera' {
        @{ Name = 'pattern'; Limit = 300; Arguments = @('--mode', 'pattern', '--cycles', '50', '--frames', '30') }
        @{ Name = 'com-mf'; Limit = 300; Arguments = @('--mode', 'com-mf', '--cycles', '100', '--settle', '300') }
        @{ Name = 'com-mf-persistent'; Limit = 300; Arguments = @('--mode', 'com-mf', '--cycles', '100', '--settle', '300', '--persistent-mf') }
        @{ Name = 'com-mf-persistent-com'; Limit = 300; Arguments = @('--mode', 'com-mf', '--cycles', '100', '--settle', '300', '--persistent-com') }
        @{ Name = 'list'; Limit = 300; Arguments = @('--mode', 'list', '--cycles', '50', '--settle', '300') }
        @{ Name = 'library-list'; Limit = 300; Arguments = @('--mode', 'library-list', '--cycles', '50', '--settle', '300') }
    }
    'Pilot' {
        @{ Name = 'open'; Limit = 120; Arguments = (Plain 'open' 5 2) }
        @{ Name = 'sync'; Limit = 120; Arguments = (Plain 'sync' 5 2) }
        @{ Name = 'async'; Limit = 120; Arguments = (Plain 'async' 5 2) }
        @{ Name = 'library'; Limit = 120; Arguments = (Library 5 2) }
    }
    'Main' {
        @{ Name = 'open'; Limit = 300; Arguments = (Plain 'open' 30 5) }
        @{ Name = 'sync'; Limit = 300; Arguments = (Plain 'sync' 30 5) }
        @{ Name = 'async'; Limit = 300; Arguments = (Plain 'async' 30 5) }
        @{ Name = 'library'; Limit = 300; Arguments = (Library 30 5) }
        @{ Name = 'open-persistent'; Limit = 300; Arguments = (Plain 'open' 30 5 -Persistent) }
        @{ Name = 'sync-persistent'; Limit = 300; Arguments = (Plain 'sync' 30 5 -Persistent) }
        @{ Name = 'async-persistent'; Limit = 300; Arguments = (Plain 'async' 30 5 -Persistent) }
        @{ Name = 'library-persistent'; Limit = 300; Arguments = (Library 30 5 -Persistent) }
    }
    # Short comparison of two computers. 20 rounds judged from round 5 is exactly the window of test H2.
    # The last two idle 10 s after each stop, to see from outside that the camera is closed meanwhile.
    # "library" and "library-idle" get no help from the program: only the library itself keeps COM started.
    'Compare' {
        @{ Name = 'open'; Limit = 120; Arguments = (Plain 'open' 20 5) }
        @{ Name = 'library'; Limit = 180; Arguments = (Library 20 5) }
        @{ Name = 'open-persistent-com'; Limit = 120; Arguments = (Plain 'open' 20 5) + @('--persistent-com') }
        @{ Name = 'library-persistent-com'; Limit = 180; Arguments = (Library 20 5) + @('--persistent-com') }
        @{ Name = 'open-persistent'; Limit = 120; Arguments = (Plain 'open' 20 5 -Persistent) }
        @{ Name = 'library-persistent'; Limit = 180; Arguments = (Library 20 5 -Persistent) }
        @{ Name = 'library-persistent-idle'; Limit = 90; Arguments = (Library 2 1 -Persistent) + @('--settle', '10000') }
        @{ Name = 'library-idle'; Limit = 90; Arguments = (Library 2 1) + @('--settle', '10000') }
    }
    'Long' {
        @{ Name = 'library-100'; Limit = 600; Arguments = (Library 100 5) }
        @{ Name = 'async-100'; Limit = 600; Arguments = (Plain 'async' 100 5) }
    }
}

$usesCamera = $Series -ne 'NoCamera'
if ($usesCamera -and -not $CameraPermission) {
    "Series $Series turns on the camera `"$Camera`". Add -CameraPermission only after the Author agreed."
    exit 2
}
# Programs that may hold the camera or confuse the count of leftover processes.
$watched = 'lifecycle_check', 'capture_probe', 'camera_rate_check', 'webcam_viewer'
$busy = @(Get-Process $watched -ErrorAction SilentlyContinue)
if ($busy.Count -gt 0) { "Not started: $(($busy | ForEach-Object { "$($_.ProcessName) ($($_.Id))" }) -join ', ') already running."; exit 1 }

$folder = Join-Path $OutputFolder "$(Get-Date -Format 'yyyy-MM-dd_HHmmss')_$Series"
$folder = (New-Item -ItemType Directory -Force $folder).FullName
$summary = Join-Path $folder 'SERIES.txt'
$programHash = (Get-FileHash $Program -Algorithm SHA256).Hash.ToLower()
$what = if ($usesCamera) { 'camera "' + $Camera + '"' } else { 'no camera turned on' }
@(
    "Series $Series, $(Get-Date -Format 'yyyy-MM-dd HH:mm:ss'), $what"
    "Program: $Program"
    "SHA-256: $programHash"
    "Windows: $((Get-CimInstance Win32_OperatingSystem).Caption) $([Environment]::OSVersion.Version)"
) | Write-Log $summary

$number = 0
$good = $true
foreach ($run in $runs) {
    $number++
    $file = Join-Path $folder ('{0:D2}_{1}.txt' -f $number, $run.Name)
    $shown = ($run.Arguments | ForEach-Object { if ($_ -match '\s') { "`"$_`"" } else { $_ } }) -join ' '
    @("Run $number, $($run.Name), time limit $($run.Limit) s, started $(Get-Date -Format 'HH:mm:ss')", "> lifecycle_check $shown") | Write-Log $file | Out-Null
    "Run ${number}: $($run.Name) ..."

    $start = New-Object Diagnostics.ProcessStartInfo $Program
    $start.Arguments = $shown
    $start.UseShellExecute = $false
    $start.RedirectStandardOutput = $true
    $process = [Diagnostics.Process]::Start($start)
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $stopped = $false
    $outputOpen = $true
    $line = $process.StandardOutput.ReadLineAsync()
    while ($outputOpen) {
        # The deadline is checked on every pass, also while output keeps coming.
        if (-not $stopped -and $clock.Elapsed.TotalSeconds -gt $run.Limit) {
            try { $process.Kill() } catch { }
            $stopped = $true
            $killedAt = $clock.Elapsed.TotalSeconds
        }
        # After a kill, output is awaited for at most 10 more seconds.
        if ($stopped -and $clock.Elapsed.TotalSeconds -gt $killedAt + 10) { break }
        if ($line.Wait(200)) {
            if ($null -eq $line.Result) { $outputOpen = $false; break }
            $line.Result | Write-Log $file | Out-Null
            $line = $process.StandardOutput.ReadLineAsync()
        }
    }
    $ended = $process.WaitForExit(10000)
    $code = if ($ended) { $process.ExitCode } else { 'none' }
    Start-Sleep -Milliseconds 500
    $left = @(Get-Process $watched -ErrorAction SilentlyContinue).Count
    $verdict = (Get-Content $file | Where-Object { $_ -in 'OK', 'FAILED', 'UNCERTAIN' } | Select-Object -Last 1)
    $result = "Run ${number} $($run.Name): verdict $verdict, exit code $code, $([int]$clock.Elapsed.TotalSeconds) s, ended by itself $(-not $stopped), processes left $left"
    if ($stopped) { $result += ", STOPPED BY THE TIME LIMIT" }
    if ($outputOpen) { $result += ", OUTPUT NOT CLOSED" }
    if ($verdict -cne 'OK') { $result += ", VERDICT NOT OK" }
    $result | Write-Log $file | Out-Null
    $result | Write-Log $summary
    if ($stopped -or -not $ended -or $code -ne 0 -or $left -ne 0 -or $verdict -cne 'OK' -or $outputOpen) {
        $good = $false
        "The series stops here, so nothing is started after a problem." | Write-Log $summary
        break
    }
}
"Series result: $(if ($good) { 'OK' } else { 'FAILED' })" | Write-Log $summary
"Written to $folder"
if (-not $good) { exit 1 }
