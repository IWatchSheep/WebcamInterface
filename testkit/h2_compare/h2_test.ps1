# The formal test H2 from PROJECT_PLAN.md: 20 captures of 2 seconds in one process, then one in a new
# process. Handles and frame rate are judged separately. Works in Windows PowerShell 5.1.
# -CameraPermission: given only after the Author agreed. -Pattern tries the script without a camera.
# -JudgeOnly reads finished logs in the folder again and starts nothing.
param(
    [Parameter(Mandatory)][string]$Folder,
    [string]$Program, [string]$Camera,
    [switch]$CameraPermission, [switch]$Pattern, [switch]$JudgeOnly
)
$ErrorActionPreference = 'Stop'
# The limits of H1 and H2. Not to be changed without the Author's approval.
$mostHandles = 10; $mostMegabytes = 5; $leastRate = 80; $firstFrameLimit = 5000; $gapLimit = 500; $closeLimit = 2000
$timeLimit = 180 # Seconds for each process
$runs = @(@{ Name = 'H2_1_twenty_rounds'; Rounds = 20 }, @{ Name = 'H2_2_new_process'; Rounds = 1 })

if (-not $JudgeOnly) {
    if (-not $Pattern -and (-not $CameraPermission -or -not $Camera -or $Camera.Contains('"'))) { 'Not started: no permission or no camera name.'; exit 2 }
    foreach ($run in $runs) {
        $arguments = if ($Pattern) { '--seconds 2' } else { "--camera `"$Camera`" --assume-progressive --seconds 2" }
        if ($run.Rounds -gt 1) { $arguments += " --repeat $($run.Rounds)" }
        Write-Host "$($run.Name) ..."
        $start = New-Object Diagnostics.ProcessStartInfo $Program, $arguments
        $start.UseShellExecute = $false
        $start.RedirectStandardOutput = $true
        $process = [Diagnostics.Process]::Start($start)
        $output = $process.StandardOutput.ReadToEndAsync()
        $inTime = $process.WaitForExit($timeLimit * 1000)
        if (-not $inTime) { try { $process.Kill() } catch { } }
        $ended = $process.WaitForExit(10000)
        $text = if ($output.Wait(10000)) { $output.Result } else { "OUTPUT NOT CLOSED`r`n" }
        Start-Sleep -Milliseconds 500
        $left = @(Get-Process capture_probe -ErrorAction SilentlyContinue).Count
        $code = if ($ended) { $process.ExitCode } else { 'none' }
        $text = "> capture_probe $arguments`r`n" + $text + "Run ended: exit code $code, in time $inTime, processes left $left`r`n"
        [IO.File]::WriteAllText((Join-Path $Folder "$($run.Name).txt"), $text)
        if ($code -ne 0 -or -not $inTime -or $left -ne 0) { Write-Host 'Stopped here, so nothing is started after a problem.'; break }
    }
}

$problems = @(); $rates = @(); $limits = @(); $use = @{}
foreach ($run in $runs) {
    $path = Join-Path $Folder "$($run.Name).txt"
    if (-not (Test-Path -LiteralPath $path)) { $problems += "$($run.Name) was not measured"; continue }
    $lines = [IO.File]::ReadAllLines($path)
    if ($lines -cnotcontains 'OK' -or -not ($lines -ceq 'Run ended: exit code 0, in time True, processes left 0')) { $problems += "$($run.Name) did not end properly" }
    if (-not ($lines -cmatch '^Capture freed after \d+ ms$')) { $problems += "$($run.Name): cleanup was not confirmed" }
    $values = @{ first = @(); rate = @(); gap = @(); close = @() }
    foreach ($line in $lines) {
        if ($line -match '^First frame: .*, (\d+) ms after the start$') { $values.first += [double]$Matches[1] }
        elseif ($line -match '^Measured rate: .*, ([\d.]+) % of the offered rate$') { $values.rate += [double]$Matches[1] }
        elseif ($line -match '^Longest gap between frames: ([\d.]+) ms$') { $values.gap += [double]$Matches[1] }
        elseif ($line -match $(if ($run.Rounds -gt 1) { '^Stopped after (\d+) ms$' } else { '^(?:Session closed|Closed) after (\d+) ms$' })) { $values.close += [double]$Matches[1] }
        elseif ($run.Rounds -gt 1 -and $line -match '^Process after round (\d+): (\d+) handles, ([\d.]+) MB') { $use[[int]$Matches[1]] = @([int]$Matches[2], [double]$Matches[3]) }
    }
    foreach ($name in $values.Keys) { if ($values[$name].Count -ne $run.Rounds) { $problems += "$($run.Name): $($values[$name].Count) of $($run.Rounds) values for '$name'" } }
    $rates += $values.rate
    if ($values.first | Where-Object { $_ -gt $firstFrameLimit }) { $limits += "first frame over $firstFrameLimit ms" }
    if ($values.gap | Where-Object { $_ -gt $gapLimit }) { $limits += "gap over $gapLimit ms" }
    if ($values.close | Where-Object { $_ -gt $closeLimit }) { $limits += "closing over $closeLimit ms" }
}
$text = @("H2: 20 rounds and 1 new process$(if ($Pattern) { ', TRIAL WITH THE TEST PATTERN, NOT A TEST RESULT' })")
$handlesMet = $false; $memoryMet = $false; $rateMet = $false
if ($use.ContainsKey(5) -and $use.ContainsKey(20)) {
    $handles = $use[20][0] - $use[5][0]; $megabytes = $use[20][1] - $use[5][1]
    $handlesMet = $handles -le $mostHandles; $memoryMet = $megabytes -le $mostMegabytes
    $text += "Handles, round 5 to 20: $handles, limit ${mostHandles}: $(if ($handlesMet) { 'MET' } else { 'NOT MET' })"
    $text += "Memory, round 5 to 20: $($megabytes.ToString('0.00', [Globalization.CultureInfo]::InvariantCulture)) MB, limit ${mostMegabytes}: $(if ($memoryMet) { 'MET' } else { 'NOT MET' })"
} else { $problems += 'no values for rounds 5 and 20' }
if ($rates.Count) {
    $reached = @($rates | Where-Object { $_ -ge $leastRate }).Count
    $rateMet = $reached -eq 21
    $range = $rates | Measure-Object -Minimum -Maximum
    $text += [string]::Format([Globalization.CultureInfo]::InvariantCulture, 'Frame rate: {0:0.00} to {1:0.00} % of the offered rate, {2} of 21 reach {3} %: {4}', $range.Minimum, $range.Maximum, $reached, $leastRate, $(if ($rateMet) { 'MET' } else { 'NOT MET' }))
}
$text += "First frame, gaps and closing: $(if ($limits.Count) { "NOT MET ($(($limits | Select-Object -Unique) -join ', '))" } else { 'MET' })"
$complete = $problems.Count -eq 0
$text += "H2 measurement: $(if ($complete) { 'COMPLETE' } else { "NOT COMPLETE ($($problems -join '; '))" })"
$text += "H2 result: $(if (-not $complete) { 'NOT JUDGED' } elseif ($handlesMet -and $memoryMet -and $rateMet -and -not $limits.Count) { 'PASSED' } else { 'NOT PASSED' })"
if (-not $JudgeOnly) { [IO.File]::WriteAllText((Join-Path $Folder 'H2_SUMMARY.txt'), (($text -join "`r`n") + "`r`n")) }
$text
if (-not $complete) { exit 1 }
