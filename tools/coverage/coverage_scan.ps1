#requires -Version 7.4
param([Parameter(Mandatory)][string]$OutputDir,
      [Parameter(Mandatory)][string]$Base,
      [Parameter(Mandatory)][string]$Game,
      [Parameter(Mandatory)][string]$Smithbox,
      [switch]$PiecesOnly)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$sb=(Resolve-Path -LiteralPath $Smithbox).Path
$dest=(Resolve-Path -LiteralPath $OutputDir).Path
$mod=(Resolve-Path -LiteralPath $Base).Path
$gameRoot=(Resolve-Path -LiteralPath $Game).Path
if (Get-ChildItem -Force -LiteralPath $dest) {throw 'Expected empty staging directory'}
$lib="$sb\Andre.SoulsFormats.dll"
if ((Get-FileHash -LiteralPath $lib).Hash -ne 'C63D2F8947D30E85C81A0E78178CA8C0AB59B2D42C10ADF8D9A6720D929D1643' -or
    (Get-FileHash -LiteralPath "$sb\oo2core_6_win64.dll").Hash -ne '988E8226D129B03011A96F51B476E86D38C0C3E817266375A78A7CF3B85D93C4') {
    throw 'Recheck local Smithbox dependencies.'
}
[void][Reflection.Assembly]::LoadFrom($lib)
[void][System.Runtime.InteropServices.NativeLibrary]::Load("$sb\oo2core_6_win64.dll")
$refs=@($lib,"System.Numerics.Vectors","System.Collections","System.Runtime","System.Runtime.Numerics","System.Linq","System.Security.Cryptography","System.Console","System.Memory","System.IO.FileSystem")
Add-Type -Path "$PSScriptRoot\coverage_scan.cs" -ReferencedAssemblies $refs -IgnoreWarnings -WarningAction SilentlyContinue
$old=[Environment]::CurrentDirectory
try {
    [Environment]::CurrentDirectory=$sb
    [MapSurvey]::Run($gameRoot,$mod,$dest,(-not $PiecesOnly))
} finally {
    [Environment]::CurrentDirectory=$old
}
