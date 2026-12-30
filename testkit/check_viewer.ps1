# Opens the unpacked viewer, lists the files it loaded, and closes it. The viewer only lists cameras by itself.
Set-Location $PSScriptRoot
$folder = Join-Path $PSScriptRoot 'unpacked\WebcamViewer-1.0.0-win64'
if (-not (Test-Path "$folder\webcam_viewer.exe")) { 'Unpack the viewer first, see step A2.'; exit 1 }
New-Item -ItemType Directory -Force results | Out-Null
$file = "results\check_viewer_$(Get-Date -Format 'yyyy-MM-dd_HHmmss').txt"

# Only Windows' own folders in the search path, for this one program
$start = New-Object Diagnostics.ProcessStartInfo "$folder\webcam_viewer.exe"
$start.UseShellExecute = $false
$start.WorkingDirectory = $env:SystemRoot
$start.EnvironmentVariables['PATH'] = "$env:SystemRoot\System32;$env:SystemRoot"
foreach ($name in @($start.EnvironmentVariables.Keys)) { if ($name -like 'QT*') { $start.EnvironmentVariables.Remove($name) } }
try { $viewer = [Diagnostics.Process]::Start($start) } catch { $_.Exception.Message | Tee-Object $file; 'FAILED: Windows did not start it.' | Tee-Object $file -Append; exit 1 }
Start-Sleep 6
if ($viewer.HasExited) { "FAILED: the viewer ended by itself, code $($viewer.ExitCode)" | Tee-Object $file; exit 1 }
$viewer.Refresh()
$loaded = @($viewer.Modules | ForEach-Object FileName)
$window = $viewer.MainWindowTitle
$own = @($loaded | Where-Object { $_ -like "$folder\*" })
$other = @($loaded | Where-Object { $_ -notlike "$folder\*" -and $_ -notlike "$env:SystemRoot\*" })
$wrong = @($loaded | Where-Object { $_ -like "$env:SystemRoot\*" -and (Split-Path $_ -Leaf) -match '^(msvcp140|vcruntime140|concrt140|Qt6)' })
[void]$viewer.CloseMainWindow()
$closed = $viewer.WaitForExit(10000)
if (-not $closed) { $viewer.Kill() }

$good = $window -eq 'Webcam Viewer' -and $own.Count -ge 8 -and -not $other -and -not $wrong -and $closed
$hide = [regex]::Escape($env:USERPROFILE)
$out = @("Window: $window", "Files loaded: $($loaded.Count)", 'From the package:') + ($own | ForEach-Object { "  $(Split-Path $_ -Leaf)" })
$out += 'From somewhere else:'
$out += if ($other -or $wrong) { @($other) + @($wrong) | ForEach-Object { "  $($_ -replace $hide, '(user folder)')" } } else { '  none' }
$out += "Closed by itself: $closed"
$out += if ($good) { 'OK' } else { 'FAILED' }
$out | Tee-Object -FilePath $file
"Written to $file"
if (-not $good) { exit 1 }
