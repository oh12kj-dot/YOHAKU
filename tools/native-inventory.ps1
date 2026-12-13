function Get-NativeInventory([string]$Root) {
    if ((Get-Item -LiteralPath $Root -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw "The package root cannot be a link: $Root"
    }
    @(Get-ChildItem -LiteralPath $Root -Recurse -Force | Sort-Object FullName | ForEach-Object {
        if ($_.Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw "The package cannot contain linked files or directories: $($_.FullName)"
        }
        if ($_.PSIsContainer) { return }
        [pscustomobject]@{
            path = $_.FullName.Substring($Root.Length + 1)
            bytes = $_.Length
            sha256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash
        }
    })
}

function Get-NativeInventoryKey($Files) {
    ConvertTo-Json -InputObject @($Files) -Depth 5 -Compress
}

function Install-NativePackage([string]$Staging, [string]$Destination, [string]$Retired, [string]$Failed, [scriptblock]$Verify) {
    Move-Item -LiteralPath $Destination -Destination $Retired -ErrorAction Stop
    try {
        Move-Item -LiteralPath $Staging -Destination $Destination -ErrorAction Stop
        & $Verify
    } catch {
        $failure = $_.Exception.Message
        if (Test-Path -LiteralPath $Destination) {
            Move-Item -LiteralPath $Destination -Destination $Failed -ErrorAction Stop
        }
        Move-Item -LiteralPath $Retired -Destination $Destination -ErrorAction Stop
        throw "Previous release restored after failure: $failure"
    }
}

# Shared packaged-smoke runner: launch Yohaku.exe hidden with the given mode args,
# enforce the timeout, require a fresh evidence JSON, and (by default) require
# evidence.passed. Callers pass -ValidateEvidence for script-specific assertions.
# Returns the parsed evidence object. Replaces the Start-Process/WaitForExit/
# evidence-check loop that was repeated in test-native, test-expansion-native,
# test-product-native and test-interaction-native.
function Invoke-YohakuSmoke([string]$Exe, [string[]]$Arguments, [string]$EvidencePath, [int]$TimeoutMs = 120000, [scriptblock]$ValidateEvidence) {
    $ended = Get-Date
    $p = Start-Process -FilePath $Exe -ArgumentList $Arguments -WindowStyle Hidden -PassThru
    if (-not $p.WaitForExit($TimeoutMs)) {
        $p.Kill()
        throw "Smoke timed out after ${TimeoutMs}ms: $Exe $Arguments"
    }
    if ($p.ExitCode -ne 0) { throw "Smoke process failed with exit code $($p.ExitCode): $Arguments (evidence: $EvidencePath)" }
    if (-not (Test-Path $EvidencePath) -or (Get-Item $EvidencePath).LastWriteTime -lt $ended) {
        throw "Missing fresh smoke evidence: $EvidencePath"
    }
    $evidence = Get-Content $EvidencePath -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($ValidateEvidence) { & $ValidateEvidence $evidence }
    elseif (-not $evidence.passed) {
        $failed = @($evidence.checks | Where-Object { $_ -like 'FAIL*' })
        throw "Smoke checks failed: $($failed -join '; ') Evidence: $EvidencePath"
    }
    return $evidence
}

# Standard offscreen windowed arguments for packaged smoke runs.
function Get-YohakuWindowArgs([string]$LogPath) {
    @('-RenderOffscreen', '-unattended', '-nosplash', '-nosound', '-windowed', '-ForceRes', '-ResX=1600', '-ResY=1000', "-abslog=$LogPath")
}

# Fresh GUID test-root directory under artifacts/<Name>-<guid>, created and returned.
function New-YohakuTestRoot([string]$Name) {
    $root = Join-Path (Split-Path -Parent $PSScriptRoot) "artifacts/$Name-$([guid]::NewGuid().ToString('N'))"
    New-Item -ItemType Directory -Path $root -Force | Out-Null
    return $root
}
