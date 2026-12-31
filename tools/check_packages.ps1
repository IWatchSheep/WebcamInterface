# Checks finished Windows packages: checksums, the same library everywhere, what each program needs,
# licence texts, the Qt files and the matching Qt source. Reads only, and unpacks to a temporary folder.
#   pwsh -NoProfile -File tools/check_packages.ps1 -Qt C:/Qt/6.12.1/msvc2022_64
param(
    [string]$Release = 'out/release', [string]$Preview = 'out/preview',
    [Parameter(Mandatory)][string]$Qt,
    [string]$Library = '' # SHA-256 of the library that was tested with a camera, if it must be exactly that one
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$script:failed = 0
function Test-Fact($good, [string]$text) { $good = [bool]$good; if (-not $good) { $script:failed++ }; "$(if ($good) { 'ok    ' } else { 'FAILED' }) $text" }
function Get-Hash([string]$path) { (Get-FileHash -LiteralPath $path).Hash.ToLower() }

$work = Join-Path ([IO.Path]::GetTempPath()) "wc_packages_$PID"
New-Item -ItemType Directory $work | Out-Null
try {
    '1. Checksums'
    $archives = @(Get-Item "$Release/*win64.zip", "$Release/qtbase-*.tar.xz", "$Preview/*win64.zip")
    foreach ($archive in $archives) {
        $said = ((Get-Content "$archive.sha256" -TotalCount 1) -split '\s+', 2)
        Test-Fact ($said[0] -eq (Get-Hash $archive) -and $said[1].TrimStart('*') -eq $archive.Name) "$($archive.Name)  $($said[0])"
    }
    $folders = @{}
    foreach ($archive in $archives | Where-Object Extension -eq '.zip') {
        Expand-Archive -LiteralPath $archive -DestinationPath $work
        $folders[$archive.BaseName] = Join-Path $work $archive.BaseName
    }
    $kit = $folders.Values | Where-Object { $_ -like '*TestKit*' }
    $viewer = $folders.Values | Where-Object { $_ -like '*WebcamViewer*' }
    $sdks = @($folders.Values | Where-Object { $_ -like '*-SDK-*' })
    Test-Fact ($kit -and $viewer -and $sdks.Count -eq 2) "Found: $(($folders.Keys | Sort-Object) -join ', ')"
    $bad = @(Get-Content "$kit/SHA256SUMS.txt" | Where-Object { $hash, $name = $_ -split '  ', 2; $hash -ne (Get-Hash "$kit/$name") })
    Test-Fact (-not $bad) "Every file in the test kit fits its SHA256SUMS.txt"
    foreach ($inner in Get-Item "$kit/packages/*.zip") {
        Test-Fact ((Get-Hash $inner) -eq (Get-Hash "$Release/$($inner.Name)")) "The test kit holds the released $($inner.Name)"
    }

    '2. The library'
    $copies = @(Get-ChildItem $work -Recurse -Filter webcam_interface.dll)
    $hashes = @($copies | ForEach-Object { Get-Hash $_ } | Sort-Object -Unique)
    Test-Fact ($copies.Count -ge 4 -and $hashes.Count -eq 1) "$($copies.Count) copies of webcam_interface.dll, all $($hashes -join ' and ')"
    if ($Library) { Test-Fact ($hashes -eq $Library) 'It is the file that was tested with the camera' }
    $probes = @(Get-ChildItem $work -Recurse -Filter capture_probe.exe | ForEach-Object { Get-Hash $_ } | Sort-Object -Unique)
    Test-Fact ($probes.Count -eq 1) "The same capture_probe.exe everywhere: $probes"

    '3. What the programs need'
    $vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
    $dumpbin = Get-Item "$vs\VC\Tools\MSVC\*\bin\Hostx64\x64\dumpbin.exe" | Select-Object -Last 1
    foreach ($folder in @($sdks) + $viewer + "$kit/diagnostics") {
        $runtime = @(); $missing = @()
        foreach ($file in Get-ChildItem $folder -Recurse -Include *.exe, *.dll) {
            $text = & $dumpbin /nologo /dependents $file.FullName
            foreach ($line in $text) {
                if ($line -notmatch '^\s+(\S+\.dll)$') { continue }
                $name = $Matches[1]
                if ((Test-Path (Join-Path $file.DirectoryName $name)) -or (Test-Path (Join-Path $folder $name))) { continue }
                if ($name -match '^(msvcp140|vcruntime140|concrt140)') { $runtime += $name; continue }
                if ($name -match '^(api|ext)-ms-win-' -or (Test-Path "$env:SystemRoot\System32\$name")) { continue }
                $missing += "$($file.Name) needs $name"
            }
        }
        $short = $folder.Substring($work.Length + 1)
        Test-Fact (-not $missing) "${short}: everything else is part of Windows$(if ($missing) { ': ' + ($missing -join ', ') })"
        $runtime = @($runtime | Sort-Object -Unique)
        if ($short -like '*-SDK-*') {
            $guide = Get-Content "$folder/README.md" -Raw
            Test-Fact (-not $runtime -or $guide -match 'Visual C\+\+ Redistributable') "${short}: needs the Visual C++ runtime ($($runtime -join ', ')), and its README says so"
        } else {
            Test-Fact (-not $runtime) "${short}: brings the Visual C++ runtime itself$(if ($runtime) { ', missing: ' + ($runtime -join ', ') })"
        }
    }
    $debug = @(Get-ChildItem $work -Recurse -Include *.dll, *.exe, *.pdb | Where-Object { $_.Name -match '(140d|140_1d|ucrtbased|Qt6\w+d)\.dll$|\.pdb$|asan' })
    Test-Fact (-not $debug) 'No debug or sanitizer files'

    '4. Licences and Qt'
    foreach ($folder in $sdks) { Test-Fact ((Get-Hash "$folder/LICENSE") -eq (Get-Hash "$root/LICENSE")) "$(Split-Path $folder -Leaf): LICENSE" }
    Test-Fact ((Get-Hash "$viewer/LICENSE.txt") -eq (Get-Hash "$root/LICENSE")) 'Viewer: LICENSE.txt'
    $texts = @(Get-ChildItem "$root/viewer/licenses")
    $differs = @($texts | Where-Object { -not (Test-Path "$viewer/licenses/$($_.Name)") -or (Get-Hash "$viewer/licenses/$($_.Name)") -ne (Get-Hash $_) })
    Test-Fact ($texts.Count -gt 0 -and -not $differs) "Viewer: all $($texts.Count) licence texts"
    $version = (Get-Item "$viewer/Qt6Core.dll").VersionInfo.FileVersion -replace '\.0$'
    $notice = Get-Content "$viewer/NOTICE.txt" -Raw
    Test-Fact ($notice -match "version\s+$([regex]::Escape($version))," -and $notice.Contains("qtbase-everywhere-src-$version.tar.xz") -and $notice -notmatch '@') "NOTICE.txt names Qt $version and its source"
    $list = Get-Content "$viewer/licenses/qtbase-$version.spdx"
    # Follows Qt's own list from the five files that are shipped to every part they contain or need.
    $parts = @{}; $links = @{}; $part = $null
    foreach ($line in $list) {
        if ($line -match '^PackageName: (.+)$') { $part = @{ Name = $Matches[1]; Licence = '' } }
        elseif ($line -match '^FileName: ') { $part = $null }
        elseif ($part -and $line -match '^SPDXID: (.+)$') { $parts[$Matches[1]] = $part }
        elseif ($part -and $line -match '^PackageLicenseConcluded: (.+)$') { $part.Licence = $Matches[1] }
        elseif ($line -match '^Relationship: (\S+) (?:CONTAINS|DEPENDS_ON) (\S+)') { $links[$Matches[1]] += @($Matches[2]) }
    }
    $names = 'Core', 'Gui', 'Widgets', 'QWindowsIntegrationPlugin', 'QModernWindowsStylePlugin'
    $open = [Collections.Generic.Queue[string]]::new(); $reached = @{}
    foreach ($id in $parts.Keys) { if ($parts[$id].Name -in $names) { $open.Enqueue($id) } }
    Test-Fact ($open.Count -eq $names.Count) "Qt's list names the five shipped parts"
    while ($open.Count) {
        $id = $open.Dequeue()
        if (-not $parts.ContainsKey($id) -or $reached.ContainsKey($id)) { continue }
        $reached[$id] = $true
        foreach ($next in $links[$id]) { $open.Enqueue($next) }
    }
    # Qt itself is used under the LGPL, so the commercial licence it also offers needs no text.
    $without = @(foreach ($id in $reached.Keys) {
        foreach ($licence in $parts[$id].Licence -split '\s+(?:AND|OR|WITH)\s+|[()]' | ForEach-Object Trim) {
            if ($licence -and $licence -notin 'NOASSERTION', 'NONE', 'LicenseRef-Qt-Commercial' -and -not (Test-Path "$viewer/licenses/$licence.txt")) { "$($parts[$id].Name): $licence" }
        }
    })
    Test-Fact (-not $without -and $reached.Count -gt 30) "Viewer: a text for every licence of the $($reached.Count) Qt parts inside$(if ($without) { ', missing: ' + ($without -join ', ') })"
    $files = @(Get-ChildItem $viewer -Recurse -Include Qt6*.dll, q*.dll)
    foreach ($file in $files) {
        $source = Get-Item "$Qt/bin/$($file.Name)", "$Qt/plugins/platforms/$($file.Name)", "$Qt/plugins/styles/$($file.Name)" -ErrorAction SilentlyContinue | Select-Object -First 1
        Test-Fact ($source -and (Get-Hash $source) -eq (Get-Hash $file)) "$($file.Name) is Qt's own file, unchanged"
    }
    Test-Fact ($files.Count -eq 5) 'Exactly the five Qt files that NOTICE.txt names'
    $archive = Get-Item "$Release/qtbase-everywhere-src-$version.tar.xz"
    $known = [regex]::Match((Get-Content "$root/docs/VIEWER.md" -Raw), 'SHA-256 `([0-9a-f]{64})`').Groups[1].Value
    Test-Fact ($known -and (Get-Hash $archive) -eq $known) 'The Qt source is the archive that Qt published (SHA-256 noted in docs/VIEWER.md)'
    & "$env:SystemRoot\System32\tar.exe" -xf $archive.FullName -C $work "qtbase-everywhere-src-$version/.cmake.conf"
    $inside = Get-Content "$work/qtbase-everywhere-src-$version/.cmake.conf" -Raw
    Test-Fact ($inside -match "QT_REPO_MODULE_VERSION `"$([regex]::Escape($version))`"") "The Qt source says that it is version $version, as the DLLs do"
    $unsigned = @(Get-ChildItem $viewer, "$kit/diagnostics" -Filter *140*.dll | Where-Object { $s = Get-AuthenticodeSignature $_.FullName; $s.Status -ne 'Valid' -or $s.SignerCertificate.Subject -notmatch 'O=Microsoft Corporation' })
    Test-Fact (-not $unsigned) "The Visual C++ files are signed by Microsoft"

    '5. Nothing private'
    $name = $env:USERNAME
    $private = @(Get-ChildItem $work -Recurse -File -Exclude *.zip, .cmake.conf | Where-Object {
            $bytes = [IO.File]::ReadAllBytes($_.FullName)
            [Text.Encoding]::Latin1.GetString($bytes).Contains("\$name\") -or [Text.Encoding]::Latin1.GetString($bytes).Contains("/$name/") -or
            [Text.Encoding]::Unicode.GetString($bytes).Contains("\$name\") })
    Test-Fact (-not $private) "No file names this PC's user folder$(if ($private) { ': ' + ($private.Name -join ', ') })"
} finally {
    Remove-Item -Recurse -Force -LiteralPath $work
}
"Result: $(if ($script:failed) { "$($script:failed) FAILED" } else { 'OK' })"
if ($script:failed) { exit 1 }
