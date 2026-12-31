# Guides through the final hardware tests, one after the other. Windows 11 gets the full plan, Windows 10 a
# short regression. Before each camera test, camera_test.ps1 asks for permission: only YES turns the camera on.
#   -ListOnly  only shows the plan
#   -Only H4   runs only these tests, for example after a break
param([string]$Camera = 'USB 2.0 Camera', [string[]]$Only = @(), [switch]$ListOnly)
Set-Location $PSScriptRoot
$Only = @($Only -split ',' | ForEach-Object { $_.Trim() } | Where-Object { $_ }) # A .cmd file passes "H1,H2" as one word
$full = [Environment]::OSVersion.Version.Build -ge 22000

$same = 'Plug it in again in the SAME port.'
$close = 'Close every program that uses the camera.'
$steps = @(
    @{ Test = 'H1'; Do = "$close Bright light, the same for all tests." }
    @{ Test = 'H2'; Do = "Nothing. About a minute."; Short = $true }
    @{ Test = 'H3'; Do = 'Open the Windows Camera app, so that it shows the picture. Leave it open.' }
    @{ Test = 'H3Recovery'; Do = 'Close the Windows Camera app.' }
    @{ Test = 'H4'; Do = "Includes H5. Unplug the camera when asked. $same"; Times = 3; Short = $true }
    @{ Test = 'H6'; Do = 'Settings > Privacy & security > Camera: switch "Let desktop apps access your camera" off.' }
    @{ Test = 'H6Recovery'; Do = 'Switch the same setting on again.' }
    @{ Test = 'H7'; Do = 'Runs for 30 minutes. The PC must not go to sleep. Do not change its power settings.' }
    @{ Test = 'H8'; Hand = 'In the viewer: choose the camera, tick "Treat as progressive", press Start and Stop ten times. The picture must come and go each time.'; Short = $true }
    @{ Test = 'H9'; Hand = "In the viewer: Start, then unplug the camera. There must be a clear message. $same Press Refresh, then Start. It must work again." }
    @{ Test = 'H10'; Hand = 'In the viewer: look at skin, white, black and a waving hand. They must look natural, or a setting must solve it. Note the setting.' }
    @{ Test = 'H11'; Hand = 'Close the viewer while the camera runs. After 10 seconds, "Get-Process webcam_viewer" in another window must find nothing.'; Short = $true }
)
if (-not $full) { $steps = @($steps | Where-Object { $_.Short }) }
$wrong = @($Only | Where-Object { $_ -notin $steps.Test })
if ($wrong) { "Not in the plan for this PC: $($wrong -join ', ')"; exit 1 }
if ($Only) { $steps = @($steps | Where-Object { $_.Test -in $Only }) }

"$(if ($full) { 'Windows 11: all final tests' } else { 'Windows 10: short regression' }), camera `"$Camera`""
foreach ($step in $steps) {
    $times = $(if ($full -and $step.Times) { " ($($step.Times) times)" })
    "  $($step.Test)${times}: $(if ($step.Hand) { "by hand. $($step.Hand)" } else { $step.Do })"
}
if ($full) { '  Not here: H12 needs a PC without Visual Studio, H13 needs the example programs. See TESTING_GUIDE.md.' }
if ($ListOnly) { return }

New-Item -ItemType Directory -Force results | Out-Null
$summary = Join-Path $PSScriptRoot "results\FINAL_$(Get-Date -Format 'yyyy-MM-dd_HHmmss').txt"
function Add-Line([string]$text) { $text; [IO.File]::AppendAllText($summary, "$text`r`n") }
Add-Line "Final tests, $(Get-Date -Format 'yyyy-MM-dd HH:mm'), $(if ($full) { 'full plan' } else { 'short regression' }), Windows build $([Environment]::OSVersion.Version.Build), camera: $Camera"
$check = @(& "$PSScriptRoot\check_pc.ps1" | Where-Object { $_ -cmatch '^(Checksums: |  MISSING: |  CHANGED: |  SHA256SUMS)' })
$check | ForEach-Object { Add-Line $_ }
if (-not ($check -cmatch '^Checksums: OK')) { Add-Line 'Stopped: the kit is damaged. Copy it again.'; exit 1 }

$stop = $false
foreach ($step in $steps) {
    $times = $(if ($full -and $step.Times) { $step.Times } else { 1 })
    for ($round = 1; $round -le $times -and -not $stop; $round++) {
        ''
        "=== $($step.Test)$(if ($times -gt 1) { ", $round of $times" })"
        if ($step.Hand) {
            $step.Hand
            $answer = Read-Host 'p = passed, f = failed, s = skip, q = stop here'
            if ($answer -eq 'q') { $stop = $true; break }
            $result = switch ($answer) { 'p' { 'PASSED' } 'f' { 'FAILED' } default { 'NOT RUN' } }
            $note = $(if ($result -ne 'NOT RUN') { Read-Host 'Note, or Enter' })
            Add-Line "$($step.Test): $result, by hand$(if ($note) { ". $note" })"
            continue
        }
        $step.Do
        $answer = Read-Host 'Enter = ready, s = skip, q = stop here'
        if ($answer -eq 'q') { $stop = $true; break }
        if ($answer -eq 's') { Add-Line "$($step.Test): NOT RUN"; continue }
        $before = @(Get-ChildItem results -Filter "$($step.Test)_*.txt" | ForEach-Object Name)
        & "$PSScriptRoot\camera_test.ps1" -Test $step.Test -Camera $Camera -Note 'final tests'
        $new = @(Get-ChildItem results -Filter "$($step.Test)_*.txt" | Where-Object Name -NotIn $before)
        if (-not $new) { Add-Line "$($step.Test): NOT RUN"; continue }
        Add-Line "$($new[-1].Name)"
        Get-Content -LiteralPath $new[-1].FullName | Where-Object { $_ -cmatch '^(H\d[^,]*: |Functional recovery|Everything except|Frame rate: )' } | ForEach-Object { Add-Line "  $_" }
    }
    if ($stop) { break }
}
Add-Line $(if ($stop) { 'Stopped by you. Tests that are not in this list were not run.' } else { 'End of the plan.' })
"Written to $($summary.Substring($PSScriptRoot.Length + 1))"
