param([string]$Python = 'C:/AI/ComfyUI_windows_portable/python_embeded/python.exe', [switch]$Experimental)
$ErrorActionPreference = 'Stop'
$workspace = Split-Path -Parent $PSScriptRoot
$pythonPath = (Get-Command $Python -ErrorAction Stop).Source
$scratch = Join-Path $workspace ('build/python-validation/' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $scratch -Force | Out-Null
$oldTemp, $oldTmp = $env:TEMP, $env:TMP
$env:TEMP = $env:TMP = $scratch
try {
    & $pythonPath -B -X utf8 (Join-Path $PSScriptRoot 'run-python-tests.py') @($(if ($Experimental) { '--experimental' }))
    if ($LASTEXITCODE -ne 0) { throw "Python verification failed. Scratch path: $scratch" }
} finally {
    $env:TEMP, $env:TMP = $oldTemp, $oldTmp
}
