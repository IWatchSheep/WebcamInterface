# Compares a finished result file of camera_test.ps1 with the limits. Starts nothing, changes nothing.
# How well the camera worked and its frame rate are judged separately: a camera that is too slow by
# itself must not hide whether the library recovered. The limits are those of PROJECT_PLAN.md and may
# only be changed by the Author.
param(
    [Parameter(Mandatory)][string]$File,
    [Parameter(Mandatory)][ValidateSet('H1', 'H2', 'H3', 'H3Recovery', 'H4', 'H6', 'H6Recovery', 'H7')][string]$Test
)
$ErrorActionPreference = 'Stop'
$firstFrame = 5000; $gap = $(if ($Test -eq 'H7') { 1000 } else { 500 }); $close = 2000; $rate = 80
$lost = 5000; $stopAfterLoss = 10000; $errorWithin = 15000; $closeAfterError = 10000
$mostHandles = 10; $mostMegabytes = 5
$lines = @(Get-Content -LiteralPath $File)

function Get-Numbers([string]$pattern) {
    , @($lines | ForEach-Object { if ($_ -match $pattern) { [double]$Matches[1] } })
}
function Get-Range($values, [string]$unit) {
    $range = $values | Measure-Object -Minimum -Maximum
    $text = [string]::Format([Globalization.CultureInfo]::InvariantCulture, '{0:0.##}', $range.Minimum)
    if ($range.Maximum -ne $range.Minimum) { $text += [string]::Format([Globalization.CultureInfo]::InvariantCulture, ' to {0:0.##}', $range.Maximum) }
    "$text $unit"
}
$script:bad = @(); $script:unknown = @()
function Test-Limit([string]$name, $values, [double]$limit, [string]$unit, [int]$expected) {
    if ($values.Count -ne $expected) { $script:unknown += "$name ($($values.Count) of $expected values)"; "  ${name}: NOT MEASURED"; return }
    $met = -not ($values | Where-Object { $_ -gt $limit })
    if (-not $met) { $script:bad += $name }
    "  ${name}: $(Get-Range $values $unit), limit $limit $unit, $(if ($met) { 'met' } else { 'NOT MET' })"
}
function Get-Verdict { if ($script:bad) { "FAILED ($($script:bad -join ', '))" } elseif ($script:unknown) { "NOT JUDGED ($($script:unknown -join ', '))" } else { 'PASSED' } }

$first = Get-Numbers '^First frame: .*, (\d+) ms after the start$'
$rates = Get-Numbers '^Measured rate: .*, ([\d.]+) % of the offered rate$'
$gaps = Get-Numbers '^Longest gap between frames: ([\d.eE+-]+) ms$'
$closed = Get-Numbers '^(?:Session closed|Closed) after (\d+) ms$'
$stopped = Get-Numbers '^Stopped after (\d+) ms$'
$codes = @($lines -match '^Program ended: ')
$good = $codes.Count -gt 0 -and -not ($codes -cnotmatch '^Program ended: True, exit code: 0$')
$clean = $lines -ccontains 'Still running: 0' -and -not ($lines -cmatch '^(TIME LIMIT|CLEANUP NOT CONFIRMED)') -and -not ($codes -cnotmatch '^Program ended: True')

"Judged against the limits:"
if (-not $clean) { $script:bad += 'the program did not end properly' }
$captures = $(if ($Test -eq 'H2') { 21 } else { 1 })
$rateMet = $rates.Count -eq $captures -and -not ($rates | Where-Object { $_ -lt $rate })
$rateLine = $(if ($rates.Count) { "Frame rate: $(Get-Range $rates '%') of the offered rate, limit $rate %: $(if ($rateMet) { 'MET' } else { 'NOT MET' })" } else { 'Frame rate: NOT MEASURED' })

if ($Test -in 'H1', 'H3Recovery', 'H6Recovery', 'H7', 'H2') {
    if (-not $good) { $script:bad += 'the program reported a failure' }
    Test-Limit 'First frame' $first $firstFrame 'ms' $captures
    Test-Limit 'Longest gap' $gaps $gap 'ms' $captures
    if ($Test -eq 'H2') {
        Test-Limit 'Stopping' $stopped $close 'ms' 20
        $use = @{}
        foreach ($line in $lines) { if ($line -match '^Process after round (\d+): (\d+) handles, ([\d.]+) MB') { $use[[int]$Matches[1]] = @([double]$Matches[2], [double]$Matches[3]) } }
        $both = $use.ContainsKey(5) -and $use.ContainsKey(20)
        Test-Limit 'Handles, round 5 to 20' @(if ($both) { $use[20][0] - $use[5][0] }) $mostHandles 'more' 1
        Test-Limit 'Memory, round 5 to 20' @(if ($both) { $use[20][1] - $use[5][1] }) $mostMegabytes 'MB more' 1
    }
    # In H2 the first of the two is about a session that is already over
    Test-Limit 'Closing' $closed $close 'ms' $(if ($Test -eq 'H2') { 2 } else { 1 })
    if ($Test -eq 'H7') {
        Test-Limit 'Memory at the end' (Get-Numbers '^Growth, .*: (-?[\d.eE+-]+) MB, ') $mostMegabytes 'MB more' 1
        Test-Limit 'Handles at the end' (Get-Numbers '^Growth, .* MB, (-?[\d.eE+-]+) handles$') $mostHandles 'more' 1
    }
    $working = Get-Verdict
    if ($Test -like '*Recovery') {
        "Functional recovery after $($Test.Substring(0, 2)): $working"
        "$rateLine. This belongs to H1 and says nothing about the recovery."
    } else {
        "Everything except the frame rate: $working"
        $rateLine
        "${Test}: $(if ($working -eq 'PASSED' -and $rateMet) { 'PASSED' } elseif ($working -like 'NOT JUDGED*') { 'NOT JUDGED' } else { 'NOT PASSED' })"
    }
} elseif ($Test -eq 'H4') {
    Test-Limit 'H4, reported as lost' (Get-Numbers '^Reported as lost ([\d.eE+-]+) ms after the last frame$') $lost 'ms' 1
    Test-Limit 'H4, stopped' $stopped $stopAfterLoss 'ms' 1
    "H4: $(Get-Verdict)"
    $script:bad = @(); $script:unknown = @()
    if (-not $clean) { $script:bad += 'the program did not end properly' }
    Test-Limit 'H5, listed after the first notice' (Get-Numbers '^Listed again (\d+) ms after the first notice, limit') 15000 'ms' 1
    Test-Limit 'H5, first frame' @($first | Select-Object -Skip 1) $firstFrame 'ms' 1
    if (-not $script:unknown -and -not $good) { $script:bad += 'the program reported a failure' }
    $why = @($lines -cmatch '^MEASUREMENT UNCERTAIN: ')
    "H5: $(if ($why) { "UNCERTAIN, not a pass ($($why[0].Substring(23)))" } else { Get-Verdict })"
    "$rateLine. This belongs to H1 and says nothing about H4 and H5."
} else {
    $failure = @($lines -cmatch '^(The capture|Starting) failed: .+\(result -')
    # The whole run includes starting, the message and closing, so the message cannot have come later.
    if ($failure) { "  $($failure[0])"; Test-Limit 'Message, at the latest' (Get-Numbers '^Run took: (\d+) ms$') $errorWithin 'ms' 1 }
    Test-Limit 'Closing' $closed $closeAfterError 'ms' 1
    if ($Test -eq 'H6') {
        if ($first.Count) { $script:bad += 'a frame arrived although the camera is blocked' }
        elseif (-not $failure) { $script:unknown += 'no error message' }
        "H6 while blocked: $(Get-Verdict)"
    } elseif ($first.Count -and $good) {
        Test-Limit 'First frame' $first $errorWithin 'ms' 1
        "H3 while busy: $(Get-Verdict). The camera could be shared. If the other program was not using it, repeat the test."
    } else {
        if (-not $failure) { $script:unknown += 'neither frames nor an error message' }
        "H3 while busy: $(Get-Verdict)"
    }
    "Now $(if ($Test -eq 'H6') { 'allow the camera again' } else { 'close the other program' }) and run -Test ${Test}Recovery."
}
