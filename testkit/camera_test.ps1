# Runs one camera test. Asks first, stops a test that hangs, writes only numbers and compares them with the limits.
# H3Recovery and H6Recovery run the same capture as H1, directly after H3 and H6.
param(
    [Parameter(Mandatory)][ValidateSet('Rate', 'H1', 'H2', 'H3', 'H3Recovery', 'H4', 'H6', 'H6Recovery', 'H7')][string]$Test,
    [Parameter(Mandatory)][string]$Camera,
    [string]$Note = ''
)
Set-Location $PSScriptRoot
if ($Camera.Contains('"')) { 'The name cannot contain quotation marks.'; exit 1 }
$probe = "--camera `"$Camera`" --assume-progressive"
$program = 'capture_probe'
switch ($Test) {
    'Rate' { $program = 'camera_rate_check'; $runs = @("--camera `"$Camera`" --seconds 5"); $limit = 60 }
    'H2' { $runs = @("$probe --seconds 2 --repeat 20", "$probe --seconds 2"); $limit = 180 }
    'H4' { $runs = @("$probe --seconds 30 --wait-for-return"); $limit = 180 }
    'H7' { $runs = @("$probe --seconds 1800"); $limit = 1900 }
    default { $runs = @("$probe --seconds 3"); $limit = 45 }
}
"This turns on the camera `"$Camera`" for test $Test, for at most $limit seconds per run. Runs: $($runs.Count)."
'No picture is shown, saved or sent.'
if ((Read-Host 'Type YES to start') -cne 'YES') { 'Not started.'; exit 1 }

New-Item -ItemType Directory -Force results | Out-Null
$file = Join-Path $PSScriptRoot "results\${Test}_$(Get-Date -Format 'yyyy-MM-dd_HHmmss').txt"
"Test $Test, $(Get-Date -Format 'yyyy-MM-dd HH:mm'), camera: $Camera, note: $Note" | Tee-Object $file
$good = $true
foreach ($arguments in $runs) {
    "> $program $arguments" | Tee-Object $file -Append
    # Shares this window, so its questions, such as "unplug the camera", appear at once
    $start = New-Object Diagnostics.ProcessStartInfo "$PSScriptRoot\diagnostics\$program.exe", $arguments
    $start.UseShellExecute = $false
    $start.RedirectStandardOutput = $true
    $process = [Diagnostics.Process]::Start($start)
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $stopped = $false
    $line = $process.StandardOutput.ReadLineAsync()
    while ($true) {
        if ($line.Wait(200)) {
            if ($null -eq $line.Result) { break }
            $line.Result | Tee-Object $file -Append
            $line = $process.StandardOutput.ReadLineAsync()
        } elseif (-not $stopped -and $clock.Elapsed.TotalSeconds -gt $limit) {
            $process.Kill()
            $stopped = $true
        }
    }
    $ended = $process.WaitForExit(5000)
    if ($stopped) { "TIME LIMIT: stopped after $limit seconds" | Tee-Object $file -Append }
    "Run took: $([long]$clock.Elapsed.TotalMilliseconds) ms" | Tee-Object $file -Append
    "Program ended: $ended, exit code: $(if ($ended) { $process.ExitCode })" | Tee-Object $file -Append
    $good = $good -and $ended -and -not $stopped -and $process.ExitCode -eq 0
}
"Still running: $(@(Get-Process $program -ErrorAction SilentlyContinue).Count)" | Tee-Object $file -Append
"Program result: $(if ($good) { 'OK' } else { 'FAILED' })" | Tee-Object $file -Append
if ($Test -ne 'Rate') {
    $verdict = @(& "$PSScriptRoot\judge_result.ps1" -File $file -Test $Test) # Reads the file before it is written to again
    $verdict | Tee-Object $file -Append
}
"Written to $file" -replace [regex]::Escape("$PSScriptRoot\"), ''
if (-not $good) { exit 1 }
