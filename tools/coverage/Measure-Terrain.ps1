#requires -Version 7.4
param([Parameter(Mandatory)][string[]]$Layers,
      [Parameter(Mandatory)][string]$Smithbox,
      [Parameter(Mandatory)][ValidateRange(32,63)][int]$X,
      [Parameter(Mandatory)][ValidateRange(28,63)][int]$Z,
      [ValidateRange(0,99)][int]$Piece=0)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$sb=(Resolve-Path -LiteralPath $Smithbox).Path
$roots=@(foreach($p in $Layers){(Resolve-Path -LiteralPath $p).Path})
$lib="$sb\Andre.SoulsFormats.dll"
if ((Get-FileHash -LiteralPath $lib).Hash -ne 'C63D2F8947D30E85C81A0E78178CA8C0AB59B2D42C10ADF8D9A6720D929D1643' -or
    (Get-FileHash -LiteralPath "$sb\oo2core_6_win64.dll").Hash -ne '988E8226D129B03011A96F51B476E86D38C0C3E817266375A78A7CF3B85D93C4') {
    throw 'Recheck local Smithbox dependencies.'
}
[void][Reflection.Assembly]::LoadFrom($lib)
[void][System.Runtime.InteropServices.NativeLibrary]::Load("$sb\oo2core_6_win64.dll")
$old=[Environment]::CurrentDirectory
$timer=[Diagnostics.Stopwatch]::StartNew()
try {
    [Environment]::CurrentDirectory=$sb
    $rows=@("FCTERRAIN1 60 $X $Z")
    $previous=3000001
    $files=@()
    foreach($level in 0..2) {
        # The two coarser map names identify the parent tile. Their binders
        # retain the source piece suffix with an extra two-digit prefix.
        $id='m60_{0:00}_{1:00}_{2:00}' -f ($X -shr $level),($Z -shr $level),$level
        $suffix='{0:00}{1:00}{2:00}' -f $X,$Z,$Piece
        $pattern=if($level){"${id}_??$suffix.mapbnd.dcx"}else{"${id}_$suffix.mapbnd.dcx"}
        $path=$null
        foreach($root in $roots) {
            $dir=Join-Path $root "map\m60\$id"
            if (!(Test-Path -LiteralPath $dir -PathType Container)) {continue}
            $hit=@(Get-ChildItem -LiteralPath $dir -Filter $pattern -File)
            if ($hit.Count -gt 1) {throw "Multiple candidates for $id"}
            if ($hit.Count) { $path=$hit[0].FullName; break }
        }
        if (!$path) {throw "Missing piece for $id"}
        $binder=[SoulsFormats.BND4]::Read($path)
        $flver=@($binder.Files | Where-Object Name -Match '\.flver(\.dcx)?$')
        if ($flver.Count -ne 1) {throw "Ambiguous binder for $id"}
        $model=[SoulsFormats.FLVER2]::Read($flver[0].Bytes)
        if ($model.Header.BigEndian -or $model.Meshes.Count -ne 1) {throw "Expected one mesh for $id"}
        $m=$model.Meshes[0]
        if ($m.VertexBuffers.Count -ne 1 -or $m.VertexBuffers[0].EdgeCompressed -or
            $m.FaceSets.Count -ne 1 -or $m.FaceSets[0].TriangleStrip -or [int]$m.FaceSets[0].Flags -ne 0) {
            throw "Unsupported layout for $id"
        }
        $v=$m.Vertices.Count
        $stride=$model.BufferLayouts[$m.VertexBuffers[0].LayoutIndex].Size
        $n=$m.FaceSets[0].Indices.Count
        if ($v -lt 3 -or $v -ge 65535 -or $stride -lt 12 -or $stride -gt 128 -or $stride%4 -or
            $n -lt 3000 -or $n -ge $previous -or $n%3) {throw "Unexpected geometry for $id"}
        $previous=$n
        $rows+="$n $v $stride"
        $files+=@{file=[IO.Path]::GetRelativePath($root,$path);hash=(Get-FileHash -LiteralPath $path).Hash}
    }
    @{event='terrain.build'; profile=($rows -join "`n")+"`n"; files=$files; ms=$timer.ElapsedMilliseconds} | ConvertTo-Json -Depth 4
} finally {
    [Environment]::CurrentDirectory=$old
}
