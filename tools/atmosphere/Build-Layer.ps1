#requires -Version 7.4
# Generate a separate, local ModEngine layer. No assets are included in source.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Smithbox,
    [Parameter(Mandatory)][string[]]$Layers,
    [Parameter(Mandatory)][string]$Output,
    [switch]$ClearSnowMist,
    [ValidateRange(0,100)][int]$VolumePercent=100,
    [ValidateRange(-89,89)][double]$AngleX,
    [ValidateRange(-180,180)][double]$AngleY,
    [ValidateSet('m60_00_0000','s60_51_0000','m15_00_0000')][string[]]$Banks=@('m60_00_0000','s60_51_0000')
)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$light=$PSBoundParameters.ContainsKey('AngleX')
if ($light -ne $PSBoundParameters.ContainsKey('AngleY') -or
    ![double]::IsFinite($AngleX) -or ![double]::IsFinite($AngleY)) { throw 'Supply two finite light angles.' }
if (!$light -and !$ClearSnowMist -and $VolumePercent -eq 100) { throw 'No change selected.' }
$roots=@($Layers | ForEach-Object { (Resolve-Path -LiteralPath $_).Path })
$dest=$ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Output)
if (Test-Path -LiteralPath $dest) { throw 'Choose a new, empty output location.' }
foreach ($root in $roots) {
    if ($dest.StartsWith($root.TrimEnd('\')+'\',[StringComparison]::OrdinalIgnoreCase)) { throw 'Output overlaps a source.' }
}
$sb=(Resolve-Path -LiteralPath $Smithbox).Path
if ((Get-FileHash -LiteralPath "$sb\Andre.SoulsFormats.dll").Hash -ne 'C63D2F8947D30E85C81A0E78178CA8C0AB59B2D42C10ADF8D9A6720D929D1643' -or
    (Get-FileHash -LiteralPath "$sb\oo2core_6_win64.dll").Hash -ne '988E8226D129B03011A96F51B476E86D38C0C3E817266375A78A7CF3B85D93C4') {
    throw 'Recheck the local Smithbox build.'
}
[void][Reflection.Assembly]::LoadFrom("$sb\Andre.SoulsFormats.dll")
[void][System.Runtime.InteropServices.NativeLibrary]::Load("$sb\oo2core_6_win64.dll")
$old=[Environment]::CurrentDirectory
$files=@{}
$log=@()
function Find-SourceFile([string]$key) {
    foreach ($root in $roots) {
        $path=Join-Path $root $key
        if (Test-Path -LiteralPath $path -PathType Leaf) { return $path }
    }
    throw "Source missing for $key"
}
function Get-Digest([byte[]]$bytes) {
    [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes))
}
try {
    [Environment]::CurrentDirectory=$sb
    $targets=@{}
    if ($ClearSnowMist) {
        $targets['map\MapStudio\m60_47_51_00.msb.dcx']=7
        $targets['map\MapStudio\m60_48_51_00.msb.dcx']=6
        $targets['map\MapStudio\m60_49_52_00.msb.dcx']=6
    }
    if ($light -or $VolumePercent -ne 100) {
        foreach ($bank in $Banks) { $targets["param\drawparam\$bank.gparam.dcx"]=0 }
    }
    $lights=0
    $volumes=0
    foreach ($key in ($targets.Keys | Sort-Object)) {
        $timer=[Diagnostics.Stopwatch]::StartNew()
        $path=Find-SourceFile $key
        $src=[IO.File]::ReadAllBytes($path)
        $isMap=$targets[$key] -gt 0
        $doc=if ($isMap) { [SoulsFormats.MSBE]::Read($src) } else { [SoulsFormats.GPARAM]::Read($src) }
        $compression=$doc.Compression
        $plain=[SoulsFormats.DCX+Type]::None
        $raw=[SoulsFormats.DCX]::Decompress($path).ToArray()
        if (![Linq.Enumerable]::SequenceEqual($raw,$doc.Write($plain))) { throw "Lossy round trip for $key" }
        $edits=[Collections.Generic.List[object]]::new()
        if ($isMap) {
            $entries=@($doc.Regions.SFX | Where-Object EffectID -eq 800540)
            if ($entries.Count -ne $targets[$key]) { throw "Unexpected effect count for $key" }
            foreach ($s in $entries) {
                if ($s.StartDisabled -ne 0 -or $s.EntityID -ne 0 -or $s.ActivationPartName -or
                    $s.MapID -ne -1 -or $s.Shape.GetType().Name -ne 'Point' -or
                    $s.Name -notmatch '^【雪山】フォグ_800540_[0-9]+$') { throw "Linked or unfamiliar SFX in $key" }
                $edits.Add(@($s,'StartDisabled',$s.StartDisabled,1))
            }
        } else {
            foreach ($group in $doc.Params) {
                foreach ($field in $group.Fields) {
                    $sun=$light -and $group.Key -ceq 'LightSet ParamEditor' -and $field.Key -ceq 'Directional Light Angle0'
                    $fog=$VolumePercent -ne 100 -and $field.Key -ceq 'FogVolume Density Intensity'
                    if (!$sun -and !$fog) { continue }
                    foreach ($entry in $field.Values) {
                        $v=$entry.Value
                        if ($sun) {
                            if ($v -isnot [Numerics.Vector2]) { throw 'Unexpected light direction type.' }
                            $new=[Numerics.Vector2]::new($AngleX*[Math]::PI/180,$AngleY*[Math]::PI/180)
                            ++$lights
                        } else {
                            if ($v -isnot [single] -or ![single]::IsFinite($v) -or $v -lt 0) { throw 'Invalid volume intensity.' }
                            $new=[single]($v*$VolumePercent/100)
                            ++$volumes
                        }
                        if (!$new.Equals($v)) { $edits.Add(@($entry,'Value',$v,$new)) }
                    }
                }
            }
        }
        if (!$edits.Count) { continue }
        foreach ($e in $edits) { $e[0].($e[1])=$e[3] }
        $changed=$doc.Write($plain)
        $packed=$doc.Write($compression)
        $check=if ($isMap) { [SoulsFormats.MSBE]::Read($packed) } else { [SoulsFormats.GPARAM]::Read($packed) }
        if ($changed.Length -ne $raw.Length -or [Linq.Enumerable]::SequenceEqual($raw,$changed) -or
            ![Linq.Enumerable]::SequenceEqual($changed,$check.Write($plain))) { throw "Invalid output for $key" }
        if ($isMap) {
            $diff=0
            for ($i=0;$i -lt $raw.Length;++$i) {
                if ($raw[$i] -eq $changed[$i]) { continue }
                if ($raw[$i] -ne 0 -or $changed[$i] -ne 1) { throw 'Unexpected map diff.' }
                ++$diff
            }
            if ($diff -ne $edits.Count) { throw 'Unexpected changed byte count.' }
        }
        # Changing back just the edited fields must reconstruct every byte,
        # including unrelated time keys, event links and weather curves.
        foreach ($e in $edits) { $e[0].($e[1])=$e[2] }
        if (![Linq.Enumerable]::SequenceEqual($raw,$doc.Write($plain))) { throw 'Inconsistent reversal.' }
        $files[$key]=$packed
        $log+= [ordered]@{file=$key; edits=$edits.Count; source=(Get-Digest $src); output=(Get-Digest $packed);
            ms=$timer.ElapsedMilliseconds}
    }
    if (!$files.Count -or ($light -and !$lights) -or ($VolumePercent -ne 100 -and !$volumes)) { throw 'No matching data.' }
    foreach ($key in $files.Keys) {
        $path=Join-Path $dest $key
        [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($path))
        $stream=[IO.File]::Open($path,'CreateNew','Write','None')
        try { $stream.Write($files[$key]) } finally { $stream.Dispose() }
        if (![Linq.Enumerable]::SequenceEqual($files[$key],[IO.File]::ReadAllBytes($path))) { throw 'File mismatch.' }
    }
    [ordered]@{event='atmosphere.build';snow=[bool]$ClearSnowMist;volume_pct=$VolumePercent;
        light=$light;x=$AngleX;y=$AngleY;angles=$lights;volumes=$volumes;files=$log} | ConvertTo-Json -Depth 4
} finally {
    [Environment]::CurrentDirectory=$old
}
