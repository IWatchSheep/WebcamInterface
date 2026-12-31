# Checks a transfer folder without changing anything in it: every file in SHA256SUMS.txt, no file missing
# from the list, and every Git bundle in its "git" folder. Put a copy into each new transfer folder, or give
# the folder with -Folder. It works anywhere: no Git repository is needed on the computer.
#
# "git bundle verify" needs a repository to run in and reads only the bundle's header. So each bundle is
# fetched into a new empty repository in the temporary folder, checked completely there, and compared with
# its .refs.txt file if there is one. The temporary repository is deleted afterwards.
param([string]$Folder = $PSScriptRoot)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath $Folder).ProviderPath.TrimEnd('\')
$script:problems = 0
function Add-Problem($text) { Write-Host $text; $script:problems++ }

# Runs Git and returns its output as text. The exit code is in $LASTEXITCODE.
function Invoke-Git {
    $ErrorActionPreference = 'Continue' # Git also writes ordinary messages to its error output.
    & git @args 2>&1 | ForEach-Object { "$_" }
}

$listed = @{}
foreach ($line in Get-Content -LiteralPath (Join-Path $root 'SHA256SUMS.txt')) {
    if ($line -notmatch '^([0-9a-f]{64}) \*(.+)$') { Add-Problem "BAD LINE: $line"; continue }
    $expected = $Matches[1]; $relative = $Matches[2]
    $listed[$relative] = $true
    $path = Join-Path $root $relative
    if (-not (Test-Path -LiteralPath $path -PathType Leaf)) { Add-Problem "MISSING: $relative"; continue }
    $actual = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($actual -ne $expected) { Add-Problem "CHANGED: $relative" }
}
foreach ($file in Get-ChildItem -LiteralPath $root -Recurse -File -Force) {
    $relative = $file.FullName.Substring($root.Length + 1).Replace('\', '/')
    if ($relative -ne 'SHA256SUMS.txt' -and -not $listed.ContainsKey($relative)) { Add-Problem "NOT IN THE LIST: $relative" }
}
Write-Host "Checked $($listed.Count) files from SHA256SUMS.txt"
if ($listed.Count -eq 0) { Add-Problem 'SHA256SUMS.txt lists no files' }

$bundles = @(Get-ChildItem -LiteralPath (Join-Path $root 'git') -Filter '*.bundle' -File -ErrorAction SilentlyContinue)
if ($bundles.Count -eq 0) { Add-Problem 'NO BUNDLES in the folder "git"' }
if ($bundles.Count -gt 0 -and -not (Get-Command git -ErrorAction SilentlyContinue)) {
    Add-Problem 'BUNDLES NOT CHECKED: Git is not installed'
    $bundles = @()
}
foreach ($bundle in $bundles) {
    $repository = Join-Path ([IO.Path]::GetTempPath()) "verify_transfer_$([Guid]::NewGuid().ToString('N'))"
    try {
        $steps = @(
            @('init', '--bare', '--quiet', $repository),
            @('-C', $repository, 'bundle', 'verify', '--quiet', $bundle.FullName),
            @('-C', $repository, 'fetch', '--quiet', '--no-write-fetch-head', $bundle.FullName, '+refs/*:refs/*'),
            @('-C', $repository, 'fsck', '--full', '--strict', '--no-dangling', '--no-progress')
        )
        $bad = $null
        foreach ($step in $steps) {
            $output = @(Invoke-Git @step)
            if ($LASTEXITCODE -ne 0) { $bad = $output -join ' '; break }
        }
        # Every branch and tag of the list must be in the bundle, at the same commit.
        $refList = Join-Path $bundle.DirectoryName "$($bundle.BaseName).refs.txt"
        if (-not $bad -and (Test-Path -LiteralPath $refList)) {
            $found = @(Invoke-Git -C $repository bundle list-heads $bundle.FullName)
            foreach ($ref in Get-Content -LiteralPath $refList) {
                if ($ref -match '^[0-9a-f]{40,64} ' -and $found -cnotcontains $ref.Trim()) { $bad = "differs from its list: $ref"; break }
            }
        }
        if ($bad) { Add-Problem "BUNDLE NOT OK: $($bundle.Name): $bad" } else { Write-Host "Bundle OK: $($bundle.Name)" }
    } finally {
        if (Test-Path -LiteralPath $repository) { Remove-Item -LiteralPath $repository -Recurse -Force }
    }
}
if ($script:problems -eq 0) { Write-Host 'ALL OK'; exit 0 }
Write-Host "$($script:problems) PROBLEM(S)"
exit 1
