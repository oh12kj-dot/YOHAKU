<#
.SYNOPSIS
  Removes generated build/validation copies, keeping the newest generation (default: 1) per family.

.DESCRIPTION
  Dry-run by default: lists candidates and their total size without deleting anything.
  Pass -Apply to actually delete. UE cache (apps/ue/Intermediate, Saved, Binaries) is only
  considered with -IncludeUeCache, and only while no UnrealEditor process is running.

  Retention families (newest -Keep families survive, older ones are deleted):
    artifacts/native-validation-<guid>          per-run evidence copies (test-native.ps1)
    artifacts/*-pending-verify                  verification package copies
    build/native-validation/<runId>[-symbols]   packaged archives + PDB copies (build-native.ps1)
    build/*_before_*                            retired previous release (promote-native.ps1)
    build/*-release-pending-* / *-release-failed-*   promotion staging / rollback leftovers
    build/<name>-pending[-symbols]              pending packages awaiting promotion
    build/<name>-validation[-symbols]           top-level validation packages
    build/native-scratch/<runId>                per-run scratch (shared 'ddc' cache is kept;
                                                runs modified within the last hour are skipped)

  Never deleted: build/windows (current release), local-models, local-runtime, .git,
  apps/ue/Content|Source|Config|Tools, images, and anything tracked by git.
  Aborts if a YOHAKU process runs from build/windows, if the release lock is held,
  or (with -IncludeUeCache) if UnrealEditor is running.

.EXAMPLE
  tools\cleanup-generated.ps1                  # dry-run, keep newest 1 generation
  tools\cleanup-generated.ps1 -Apply -IncludeUeCache
#>
param([switch]$Apply, [switch]$IncludeUeCache, [int]$Keep = 1)
$ErrorActionPreference = 'Stop'
if ($Keep -lt 0) { throw 'Keep must be >= 0' }
$workspaceRoot = [IO.Path]::GetFullPath((Split-Path -Parent $PSScriptRoot))
$buildRoot = Join-Path $workspaceRoot 'build'
$artifactsRoot = Join-Path $workspaceRoot 'artifacts'
$ueRoot = Join-Path $workspaceRoot 'apps/ue'
$windowsRoot = Join-Path $buildRoot 'windows'
$sep = [IO.Path]::DirectorySeparatorChar

function Get-RelativePath([string]$FullPath) {
    $full = [IO.Path]::GetFullPath($FullPath)
    if (-not $full.StartsWith($workspaceRoot, [StringComparison]::OrdinalIgnoreCase)) { throw "Outside workspace: $FullPath" }
    return $full.Substring($workspaceRoot.Length).TrimStart('\', '/') -replace '\\', '/'
}
function Get-DirMB([string]$Path) {
    $sum = (Get-ChildItem -LiteralPath $Path -Recurse -File -Force -ErrorAction SilentlyContinue | Measure-Object Length -Sum).Sum
    if ($null -eq $sum) { return 0 }
    return [math]::Round($sum / 1MB, 1)
}
function Test-Tracked([string]$RelPath) {
    $out = & git -C $workspaceRoot ls-files -- $RelPath 2>$null
    if ($LASTEXITCODE -ne 0) { return $true } # fail safe: unknown means do not delete
    return @($out).Count -gt 0
}
function Test-Reparse([string]$Path) {
    return [bool]((Get-Item -LiteralPath $Path -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)
}

# --- Safety guards -----------------------------------------------------------
if (@(Get-Process Yohaku* -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($windowsRoot + $sep, [StringComparison]::OrdinalIgnoreCase) }).Count) {
    throw 'YOHAKU is running from build/windows. Close it before cleanup.'
}
$lockPath = Join-Path $buildRoot '.yohaku-release.lock'
if (Test-Path -LiteralPath $lockPath) {
    try { $lock = [IO.File]::Open($lockPath, 'OpenOrCreate', 'ReadWrite', 'None'); $lock.Dispose() }
    catch { throw 'Release lock is held (promotion in progress). Cleanup aborted.' }
}
if ($IncludeUeCache -and @(Get-Process UnrealEditor* -ErrorAction SilentlyContinue).Count) {
    throw 'UnrealEditor is running. Close it before deleting UE cache (Intermediate/Saved/Binaries).'
}

# --- Collect retention families ---------------------------------------------
# Each family: @{ Group; Key; Paths=@(...); Time } — symbols copies pair with their package.
$families = @()
function Add-Family([string]$Group, [string]$Key, [string]$Path) {
    $existing = $families | Where-Object { $_.Group -eq $Group -and $_.Key -eq $Key } | Select-Object -First 1
    $time = (Get-Item -LiteralPath $Path -Force).LastWriteTime
    if ($existing) {
        $existing.Paths += $Path
        if ($time -gt $existing.Time) { $existing.Time = $time }
    } else {
        $script:families += [pscustomobject]@{ Group = $Group; Key = $Key; Paths = @($Path); Time = $time }
    }
}

# artifacts: per-run GUID evidence copies and pending-verify package copies
if (Test-Path -LiteralPath $artifactsRoot) {
    foreach ($d in Get-ChildItem -LiteralPath $artifactsRoot -Directory -Force) {
        if ($d.Name -match '^native-validation-[0-9a-f]{32}$') { Add-Family 'artifacts-validation' $d.Name $d.FullName }
        # Only large pending-verify dirs are package copies; small ones are per-feature evidence and stay.
        elseif ($d.Name -match '^[a-z0-9-]+-pending-verify$' -and (Get-DirMB $d.FullName) -ge 100) { Add-Family 'artifacts-pending-verify' $d.Name $d.FullName }
    }
}
# build/native-validation/<runId>[-symbols]
$nativeValidationRoot = Join-Path $buildRoot 'native-validation'
if (Test-Path -LiteralPath $nativeValidationRoot) {
    foreach ($d in Get-ChildItem -LiteralPath $nativeValidationRoot -Directory -Force) {
        Add-Family 'build-validation-runs' ($d.Name -replace '-symbols$', '') $d.FullName
    }
}
# build top-level families (package copy paired with its -symbols copy)
if (Test-Path -LiteralPath $buildRoot) {
    foreach ($d in Get-ChildItem -LiteralPath $buildRoot -Directory -Force) {
        if ($d.FullName -eq $windowsRoot) { continue }
        if ($d.Name -in @('native-validation', 'native-scratch')) { continue } # handled as their own families above/below
        $name = $d.Name
        $base = $name -replace '-symbols$', ''
        if ($name -like '*_before_*') { Add-Family 'retired-before' $name $d.FullName }
        elseif ($base -like '*-release-pending-*') { Add-Family 'promote-pending' $base $d.FullName }
        elseif ($base -like '*-release-failed-*') { Add-Family 'promote-failed' $base $d.FullName }
        elseif ($base -like '*-pending') { Add-Family 'pending-packages' $base $d.FullName }
        elseif ($base -like '*-validation') { Add-Family 'validation-packages' $base $d.FullName }
        elseif ($name -like '*-symbols') { Add-Family 'orphan-symbols' $base $d.FullName }
    }
}

$candidates = @()  # @{Group; Path; MB}
$skipped = @()
function Add-Candidate([string]$Group, [string]$Path, [string]$Note) {
    $full = [IO.Path]::GetFullPath($Path)
    if (-not $full.StartsWith($workspaceRoot + $sep, [StringComparison]::OrdinalIgnoreCase)) { $script:skipped += "outside workspace: $Path"; return }
    if ($full.Equals($windowsRoot, [StringComparison]::OrdinalIgnoreCase)) { $script:skipped += "current release, never deleted: $(Get-RelativePath $full)"; return }
    if (Test-Reparse $full) { $script:skipped += "reparse point skipped: $(Get-RelativePath $full)"; return }
    $rel = Get-RelativePath $full
    if (Test-Tracked $rel) { $script:skipped += "git-tracked, skipped: $rel"; return }
    $script:candidates += [pscustomobject]@{ Group = $Group; Path = $full; Rel = $rel; MB = Get-DirMB $full; Note = $Note }
}

# Retention: keep newest $Keep families per group, candidates are the rest
foreach ($group in $families | Select-Object -ExpandProperty Group -Unique) {
    $ordered = @($families | Where-Object { $_.Group -eq $group } | Sort-Object Time -Descending)
    Write-Host ("{0}: {1} generation(s), keeping newest {2}" -f $group, $ordered.Count, $Keep)
    for ($i = $Keep; $i -lt $ordered.Count; $i++) {
        foreach ($p in $ordered[$i].Paths) { Add-Candidate $group $p 'superseded generation' }
    }
}

# build/native-scratch/<runId>: shared 'ddc' kept; runs younger than 1h skipped
$scratchRoot = Join-Path $buildRoot 'native-scratch'
if (Test-Path -LiteralPath $scratchRoot) {
    foreach ($d in Get-ChildItem -LiteralPath $scratchRoot -Directory -Force | Where-Object { $_.Name -ne 'ddc' }) {
        if ($d.LastWriteTime -gt (Get-Date).AddHours(-1)) { $skipped += "recent scratch run skipped: native-scratch/$($d.Name)"; continue }
        Add-Candidate 'native-scratch' $d.FullName 'per-run scratch'
    }
}

# UE cache: explicit opt-in only
if ($IncludeUeCache) {
    foreach ($name in @('Intermediate', 'Saved', 'Binaries')) {
        $p = Join-Path $ueRoot $name
        if (Test-Path -LiteralPath $p) { Add-Candidate 'ue-cache' $p 'UE generated cache' }
    }
} else {
    $skipped += 'UE cache not considered (pass -IncludeUeCache; editor must be closed)'
}

# --- Report / apply ----------------------------------------------------------
if ($skipped.Count) { Write-Host "`nSkipped:"; $skipped | ForEach-Object { Write-Host "  - $_" } }
$totalMB = ($candidates | Measure-Object MB -Sum).Sum
if ($null -eq $totalMB) { $totalMB = 0 }
if (-not $candidates.Count) { Write-Host "`nNothing to clean."; return }

Write-Host ""
$candidates | Sort-Object MB -Descending | Format-Table -AutoSize @{Label='Group';Expression={$_.Group}}, @{Label='MB';Expression={$_.MB}}, @{Label='Path';Expression={$_.Rel}} | Out-String | Write-Host
Write-Host ("Total reclaimable: {0} MB ({1} candidate(s))" -f $totalMB, $candidates.Count)

if (-not $Apply) {
    Write-Host "`nDry-run only. Re-run with -Apply to delete (add -IncludeUeCache for UE cache)."
    return
}
foreach ($c in $candidates) {
    Write-Host "Deleting $($c.Rel) ($($c.MB) MB) ..."
    Remove-Item -LiteralPath $c.Path -Recurse -Force
    if (Test-Path -LiteralPath $c.Path) { throw "Failed to delete: $($c.Rel)" }
}
Write-Host "Deleted $($candidates.Count) item(s), freed approx $totalMB MB."
