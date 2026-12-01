$ErrorActionPreference='Stop'
$workspace=Split-Path -Parent $PSScriptRoot
$engine=if($env:YOHaku_UE_ROOT){$env:YOHaku_UE_ROOT}else{'C:/Program Files/Epic Games/UE_5.8'}
$exe=Join-Path $engine 'Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
$root=Join-Path $workspace ('artifacts/layout-race-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path "$root/layouts" -Force | Out-Null
$workers=@(foreach($role in @('first','second')){
    $args=@("`"$workspace/apps/ue/Yohaku.uproject`"","-YohakuCrossLayoutRole=$role","-YohakuLayoutRoot=`"$root/layouts`"",
        "-YohakuModelRoot=`"$root/$role/models`"","-YohakuTextModelRoot=`"$root/$role/text`"","-YohakuCandidateRoot=`"$root/$role/candidates`"",
        "-UserDir=`"$root/$role/user`"","-ReportExportPath=`"$root/$role/report`"","-abslog=`"$root/$role/editor.log`"",
        '-ExecCmds="Automation RunTests Yohaku.Native.LayoutProcessRace"','-TestExit="Automation Test Queue Empty"',
        '-Multiprocess','-NullRHI','-unattended','-nosplash','-nosound','-NoSourceControl','-NoLiveCoding')
    [pscustomobject]@{role=$role;process=(Start-Process $exe -ArgumentList $args -WindowStyle Hidden -PassThru)}
})
try {
    foreach($worker in $workers){
        if(!$worker.process.WaitForExit(120000)){throw "Timed out: $($worker.role)"}
        if($worker.process.ExitCode -ne 0){throw "Automation failed: $($worker.role) ($root)"}
        $report=Get-Content -LiteralPath "$root/$($worker.role)/report/index.json" -Raw | ConvertFrom-Json
        if($report.failed -ne 0 -or ($report.succeeded+$report.succeededWithWarnings) -ne 1){throw "Missing pass: $($worker.role)"}
    }
} finally {
    foreach($worker in $workers){if(!$worker.process.HasExited){$worker.process.Kill()}}
}
Write-Host "Layout save and deletion race PASS: $root"
