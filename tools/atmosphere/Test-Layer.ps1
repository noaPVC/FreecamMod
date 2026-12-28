#requires -Version 7.4
param([Parameter(Mandatory)][string]$Smithbox,[Parameter(Mandatory)][string[]]$Layers,
      [Parameter(Mandatory)][string]$Scratch)
$ErrorActionPreference='Stop'
$root=Join-Path $Scratch ([Guid]::NewGuid().ToString('N'))
$build=Join-Path $PSScriptRoot 'Build-Layer.ps1'
function Invoke-LayerCase($name,$opts) {
    $out=Join-Path $root $name
    $log=& $build -Smithbox $Smithbox -Layers $Layers -Output $out @opts | ConvertFrom-Json
    if ($log.event -ne 'atmosphere.build' -or ($log.files.Count -ne @(Get-ChildItem $out -File -Recurse).Count)) {
        throw 'Missing evidence.'
    }
    foreach ($row in $log.files) {
        if ($row.source -eq $row.output -or $row.output -ne (Get-FileHash (Join-Path $out $row.file)).Hash) {
            throw 'Unexpected layer contents.'
        }
    }
    $log
}
$mist=Invoke-LayerCase 'mist' @{ClearSnowMist=$true}
if (($mist.files.edits -join ',') -ne '7,6,6') { throw 'Unexpected placement count.' }
$sun=Invoke-LayerCase 'sun' @{AngleX=-30;AngleY=60}
if ($sun.angles -ne 73 -or $sun.volumes -or $sun.files.Count -ne 2) { throw 'Unexpected light keys.' }
$volume=Invoke-LayerCase 'fog' @{VolumePercent=25}
if ($volume.volumes -ne 1 -or $volume.angles -or $volume.files.Count -ne 1) { throw 'Unexpected density keys.' }
foreach ($bad in @(@{AngleX=5},@{AngleX=20;AngleY=190},@{VolumePercent=101},@{},@{ClearSnowMist=$true})) {
    $rejected=$false
    try { Invoke-LayerCase $(if ($bad.ClearSnowMist) {'mist'} else {'bad'}) $bad }
    catch { $rejected=$true }
    if (!$rejected) { throw 'Invalid or duplicate layer accepted.' }
}
'Atmosphere OK. Checked mist, sun, volume, input limits and refusal to overwrite.'
