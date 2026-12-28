#requires -Version 7.4
# Read from the same loose-file search order as the offline test profile.
[CmdletBinding()]
param([Parameter(Mandatory)][string]$Smithbox,
      [Parameter(Mandatory)][string[]]$Layers,
      [Parameter(Mandatory)][string]$Output,
      [ValidateSet('Observe','Materials','Geometry')][string]$Mode='Observe',
      [ValidateRange(1,4)][int]$LimitMiB=4,
      [ValidateRange(1,85000)][int]$MaxTriangles=85000)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$sb=(Resolve-Path -LiteralPath $Smithbox).Path
$roots=@(foreach($p in $Layers){(Resolve-Path -LiteralPath $p).Path})
$dest=$ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($Output)
if (Test-Path -LiteralPath $dest) {throw 'Choose a new experiment.'}
foreach ($root in ($roots+@($sb))) {
    if ($dest.StartsWith($root.TrimEnd('\')+'\',[StringComparison]::OrdinalIgnoreCase)) {throw 'Output overlaps a source.'}
}
if ((Get-FileHash -LiteralPath "$sb\Andre.SoulsFormats.dll").Hash -ne 'C63D2F8947D30E85C81A0E78178CA8C0AB59B2D42C10ADF8D9A6720D929D1643' -or
    (Get-FileHash -LiteralPath "$sb\oo2core_6_win64.dll").Hash -ne '988E8226D129B03011A96F51B476E86D38C0C3E817266375A78A7CF3B85D93C4') { throw 'Recheck the local Smithbox build.' }
[void][Reflection.Assembly]::LoadFrom("$sb\Andre.SoulsFormats.dll")
[void][System.Runtime.InteropServices.NativeLibrary]::Load("$sb\oo2core_6_win64.dll")
function Find-Source([string]$key) {
    foreach ($root in $roots) {
        $path=Join-Path $root $key
        if (Test-Path -LiteralPath $path -PathType Leaf) { return $path }
    }
    throw "Source missing for $key"
}
function Get-Digest([byte[]]$bytes) { [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes)) }
function Test-Color($entry) {
    $b=$entry.Bytes
    if($b.Length -lt 148 -or $entry.Platform -ne 'PC' -or $entry.Type -ne 'Texture' -or
       $entry.Format -ne 0 -or $entry.Flags1 -ne 0 -or [Text.Encoding]::ASCII.GetString($b,0,4) -cne 'DDS ' -or
       [Text.Encoding]::ASCII.GetString($b,84,4) -cne 'DX10' -or
       [BitConverter]::ToUInt32($b,128) -ne 72 -or [BitConverter]::ToUInt32($b,132) -ne 3 -or
       [BitConverter]::ToUInt32($b,136) -ne 0 -or [BitConverter]::ToUInt32($b,140) -ne 1 -or
       [BitConverter]::ToUInt32($b,144) -ne 0) {throw 'Expected one BC1 sRGB 2D color texture.'}
    $size=[BitConverter]::ToUInt32($b,16)
    if ($size -notin 128,256,512,1024 -or [BitConverter]::ToUInt32($b,12) -ne $size -or
        [BitConverter]::ToUInt32($b,20) -ne ($size*$size/2) -or $entry.Mipmaps -ne (1+[Math]::Log2($size)) -or
        [BitConverter]::ToUInt32($b,28) -ne $entry.Mipmaps) {throw 'Invalid color dimensions or mip count.'}
    $length=148
    for ($pixels=$size; $pixels -gt 0; $pixels=$pixels -shr 1) {
        $length+=[Math]::Max(8,[int]($pixels*$pixels/2))
    }
    if ($b.Length -ne $length) {throw 'Incomplete texture.'}
    return $size
}
function Get-Signature($tex) {
    "$($tex.Name):$($tex.Format):$($tex.Type):$($tex.Flags1):$($tex.Mipmaps):$(Get-Digest $tex.Bytes)"
}
function New-MaterialLayer {
    $timer=[Diagnostics.Stopwatch]::StartNew()
    $raw=@{}
    $cost=0
    $files=foreach ($key in 'AET003_240','AET003_243','AET003_244','AET030_341','AET008_003','AET008_006','AET008_009') {
        $base="asset\aet\$($key.Substring(0,6))\$key"
        $file=$base+'_l.tpf.dcx'
        $src=Find-Source $file
        $full=Find-Source "$base.tpf.dcx"
        $lo=[SoulsFormats.TPF]::Read($src)
        $hi=[SoulsFormats.TPF]::Read($full)
        $a=@($hi.Textures | Where-Object Name -eq ($key+'_a'))
        $b=@($lo.Textures | Where-Object Name -eq ($key+'_a_l'))
        if ($a.Count -ne 1 -or $b.Count -ne 1 -or $lo.Compression -ne 'DCX_KRAK') {throw "Unrecognized package $key"}
        $before=Test-Color $b[0]
        $after=Test-Color $a[0]
        if($after -le $before) {throw "No upgrade available for $key"}
        $extra=$a[0].Bytes.Length-$b[0].Bytes.Length
        $cost+=$extra
        if($cost -gt ($LimitMiB*1MB)) {throw 'Payload budget exceeded.'}
        $b[0].Bytes=$a[0].Bytes
        $b[0].Mipmaps=$a[0].Mipmaps
        $bytes=$lo.Write($lo.Compression)
        $check=[SoulsFormats.TPF]::Read($bytes)
        if ($check.Textures.Count -ne $lo.Textures.Count -or $check.Compression -ne $lo.Compression) {throw 'Package mismatch.'}
        for($i=0;$i -lt $check.Textures.Count;$i++){
            if ((Get-Signature $check.Textures[$i]) -cne (Get-Signature $lo.Textures[$i])) {throw "Roundtrip failed $key $i"}
        }
        $raw[$file]=$bytes
        @{file=$file;full="$base.tpf.dcx";source=(Get-FileHash -LiteralPath $src).Hash; donor=(Get-FileHash -LiteralPath $full).Hash; output=(Get-Digest $bytes);extra=$extra;before=$before;after=$after}
    }
    return @{event="architecture.materials";files=$files;added=$cost;limit=($LimitMiB*1MB);ms=$timer.ElapsedMilliseconds;payload=$raw}
}
function Get-Levels($f) {
    $counts=@(0,0,0)
    $draws=@(0,0,0)
    foreach($mesh in $f.Meshes) {
        if ($mesh.Dynamic -or $mesh.UseBoneWeights -or $mesh.VertexBuffers.Count -ne 1 -or
            $mesh.VertexBuffers[0].EdgeCompressed -or $mesh.Vertices.Count -ge 65535) {throw 'Unsupported mesh.'}
        $mask=0
        foreach($face in $mesh.FaceSets) {
            $level=@('None','LodLevel1','LodLevel2').IndexOf("$($face.Flags)")
            if ($level -lt 0 -or $face.TriangleStrip -or !$face.Indices.Count -or $face.Indices.Count%3 -or
                ($mask -band (1 -shl $level))) {throw 'Unexpected face layout.'}
            $mask=$mask -bor (1 -shl $level)
            $counts[$level]+=$face.Indices.Count/3
            $draws[$level]++
        }
    }
    @{tri=$counts;sets=$draws}
}
function Get-Part([string]$src) {
    $b=[SoulsFormats.BND4]::Read($src)
    if ($b.Files.Count -ne 1 -or $b.Files[0].ID -ne 200 -or $b.Compression -ne 'DCX_KRAK') {throw 'Unexpected archive.'}
    $b
}
function New-GeometryLayer {
    $timer=[Diagnostics.Stopwatch]::StartNew()
    $raw=@{}
    $cost=0
    # Count each base parent once. A story variant replaces the base,
    # so take the larger population of the two, never their sum.
    $placements=@{AEG004_128=0;AEG004_035=0;AEG004_129=0}
    foreach ($tile in '10_12','11_13') {
        $maximum=@{}
        foreach ($suffix in '02','12') {
            $id='m60_'+$tile+'_'+$suffix
            $rel="map\MapStudio\$id.msb.dcx"
            if ($suffix -eq '12' -and !($roots | Where-Object {Test-Path -LiteralPath (Join-Path $_ $rel)})) {continue}
            $map=[SoulsFormats.MSBE]::Read((Find-Source $rel))
            foreach ($model in $placements.Keys) {
                $count=@($map.Parts.Assets | Where-Object ModelName -eq $model).Count
                $maximum[$model]=[Math]::Max([int]$maximum[$model],$count)
            }
        }
        foreach ($model in @($placements.Keys)) { $placements[$model]+=$maximum[$model] }
    }
    if ($placements.AEG004_128 -ne 4 -or $placements.AEG004_035 -ne 3 -or $placements.AEG004_129 -ne 3) {throw 'Unexpected placements. Review the cost limit.'}
    $files=foreach ($key in 'AEG004_128','AEG004_035','AEG004_129') {
        $file="asset\aeg\AEG004\$key.geombnd.dcx"
        $src=Find-Source $file
        $b=Get-Part $src
        $bytes0=$b.Files[0].Bytes.ToArray()
        $orig=Get-Digest $bytes0
        $f=[SoulsFormats.FLVER2]::Read($bytes0)
        if ($f.Header.Version -ne 131098 -or $f.Header.BigEndian -or (Get-Digest $f.Write()) -ne $orig) {
            throw 'Model does not round-trip.'
        }
        $before=Get-Levels $f
        $undo=@()
        # Resolve by material identity rather than mesh order. Never fill a slot
        # the original far model omitted. Process backwards to remove tail meshes.
        $originalSlots=@(for($i=$f.Meshes.Count-1;$i -ge 0;$i--) {
            if ($f.Meshes[$i].FaceSets.Flags -contains 'LodLevel2') { $i }
        })
        foreach($i in $originalSlots) {
            $dst=$f.Meshes[$i]
            $old=@($dst.FaceSets | Where-Object Flags -eq LodLevel2)
            if (!$old.Count) {continue}
            $mat=$f.Materials[$dst.MaterialIndex]
            $indexes=@(for ($j=0;$j -le $i;$j++) {
                $m=$f.Meshes[$j]
                $ref=$f.Materials[$m.MaterialIndex]
                if ($m.FaceSets.Flags -contains 'LodLevel1' -and $ref.Index -eq $mat.Index -and
                    $ref.Name -ceq $mat.Name -and $ref.MTD -ceq $mat.MTD -and $ref.GXIndex -eq $mat.GXIndex) {$j}
            })
            if ($indexes.Count -ne 1) {throw "No unique medium source in $key"}
            $j=$indexes[0]
            $donor=$f.Meshes[$j]
            $medium=@($donor.FaceSets | Where-Object Flags -eq LodLevel1)[0]
            if ($old[0].CullBackfaces -ne $medium.CullBackfaces -or $old[0].Unk06 -ne $medium.Unk06 -or
                ($j -ne $i -and ($dst.FaceSets.Count -ne 1 -or $i -ne $f.Meshes.Count-1))) {
                throw 'Unexpected slot correspondence.'
            }
            if ($j -eq $i) {
                if ($dst.FaceSets[$dst.FaceSets.Count-1].Flags -ne 'LodLevel2') {throw 'Unexpected slot order.'}
                $dst.FaceSets.RemoveAt($dst.FaceSets.Count-1)
            } else {
                $f.Meshes.RemoveAt($i)
            }
            $donor.FaceSets.Add([SoulsFormats.FLVER2+FaceSet]::new($old[0].Flags,$false,$medium.CullBackfaces,
                  $medium.Unk06,$medium.Indices))
            $undo+=@{i=$i;j=$j;mesh=$dst;old=$old[0]}
        }
        $encoded=$f.Write()
        $b.Files[0].Bytes=[System.Memory[byte]]::new($encoded)
        $bytes=$b.Write($b.Compression)
        $check=[SoulsFormats.BND4]::Read($bytes)
        if($check.Files.Count -ne 1 -or $check.Files[0].Name -cne $b.Files[0].Name -or
           (Get-Digest $check.Files[0].Bytes.ToArray()) -ne (Get-Digest $encoded)) {throw 'Repacked model changed.'}
        $decoded=[SoulsFormats.FLVER2]::Read($check.Files[0].Bytes)
        $after=Get-Levels $decoded
        if (($before.sets -join ',') -ne ($after.sets -join ',') -or $before.tri[0] -ne $after.tri[0] -or
            $before.tri[1] -ne $after.tri[1] -or $before.tri[2] -ge $after.tri[2] -or
            $after.tri[2] -gt $after.tri[1] -or $undo.Count -ne $before.sets[2]) {throw "Geometry budget mismatch $key. Before $($before.tri) after $($after.tri) changed $($undo.Count)."}
        # Undo on the reread output. Byte equality verifies every untouched field,
        # including all original near meshes, material data and vertex streams.
        for($k=$undo.Count-1;$k -ge 0;$k--){
            $u=$undo[$k]
            $faces=$decoded.Meshes[$u.j].FaceSets
            $idx=$faces.Count-1
            $mid=@($faces | Where-Object Flags -eq LodLevel1)[0]
            if ($faces[$idx].Flags -ne 'LodLevel2' -or
                ![Linq.Enumerable]::SequenceEqual[int]($faces[$idx].Indices,$mid.Indices)) {throw 'LOD mismatch.'}
            $faces.RemoveAt($idx)
            if($u.i -eq $u.j) {$faces.Add($u.old)} else {$decoded.Meshes.Insert($u.i,$u.mesh)}
        }
        if ((Get-Digest $decoded.Write()) -ne $orig){throw 'Model restoration failed.'}
        $cost+=($after.tri[2]-$before.tri[2])*$placements[$key]
        if($cost -gt $MaxTriangles){throw 'Triangle budget exceeded.'}
        $raw[$file]=$bytes
        @{file=$file;key=$key;source=(Get-FileHash -LiteralPath $src).Hash;output=(Get-Digest $bytes);
          placements=$placements[$key];before=$before;after=$after;delta_bytes=($encoded.Length-$bytes0.Length)}
    }
    return @{event="architecture.geometry";files=$files;added=$cost;limit=$MaxTriangles;ms=$timer.ElapsedMilliseconds;payload=$raw}
}
function Get-ArchitectureLayout {
    $keys=@('AEG004_128','AEG004_035','AEG004_129','AEG004_036','AEG008_167','AEG008_169','911012','911113')
    $files=foreach ($key in $keys) {
        $relative=if($key -match '^AEG'){"asset\aeg\$($key.Substring(0,6))\$key.geombnd.dcx"}else{"map\m60\m60_00_00_99\m60_00_00_99_$key.mapbnd.dcx"}
        $src=Find-Source $relative
        $b=[SoulsFormats.BND4]::Read($src)
        $fl=@($b.Files | Where-Object Name -Match '\.flver(\.dcx)?$')
        if ($fl.Count -ne 1){ throw "Ambiguous $key" }
        $f=[SoulsFormats.FLVER2]::Read($fl[0].Bytes)
        $meshes=foreach ($m in $f.Meshes) {
            if ($m.VertexBuffers.Count -ne 1 -or $m.VertexBuffers[0].EdgeCompressed -or $m.Vertices.Count -ge 65535) {throw "Unsupported $key"}
            $faces=foreach ($s in $m.FaceSets) {
                if ($s.TriangleStrip -or "$($s.Flags)" -notin 'None','LodLevel1','LodLevel2') {throw "Unsupported faces $key"}
                @{count=$s.Indices.Count;level=@('None','LodLevel1','LodLevel2').IndexOf("$($s.Flags)")}
            }
            @{stride=$f.BufferLayouts[$m.VertexBuffers[0].LayoutIndex].Size; vertices=$m.Vertices.Count;faces=@($faces)}
        }
        @{file=$relative;key=$key;hash=(Get-FileHash -LiteralPath $src).Hash;meshes=@($meshes)}
    }
    return $files
}
function Align-Bytes([int]$n) {($n+15) -band -16}
function Add-Layout($group,$slot) {
    $ib=0
    $vb=0
    foreach($mesh in $group) {
        $vb+=Align-Bytes ($mesh.vertices*$mesh.stride)
        foreach($face in $mesh.faces) {$ib+=Align-Bytes ($face.count*2)}
    }
    $bytes=$ib+$vb
    foreach ($mesh in $group) {
        foreach ($face in $mesh.faces) {
            $n=$face.count
            if ($n -ge 240 -and $n%3 -eq 0) {
                $k="$n $bytes $vb $($mesh.stride)"
                $value=$slot*3+$face.level
                if ($rows.ContainsKey($k) -and $rows[$k] -ne $value) {$value=-1}
                $rows[$k]=$value
            }
            $bytes-=Align-Bytes ($n*2)
        }
        $vb-=Align-Bytes ($mesh.vertices*$mesh.stride)
    }
}
$previous=[Environment]::CurrentDirectory
$elapsed=[Diagnostics.Stopwatch]::StartNew()
try {
    [Environment]::CurrentDirectory=$sb
    $proof=@{event='architecture.build';mode=$Mode}
    $layer=switch ($Mode) {
        'Geometry' {New-GeometryLayer}
        'Materials' {New-MaterialLayer}
        'Observe' {$null}
    }
    $null=New-Item -ItemType Directory -Path $dest -ErrorAction Stop
    if ($layer) {
        $overlay=Join-Path $dest 'overlay'
        foreach($key in $layer.payload.Keys) {
            $target=Join-Path $overlay $key
            $null=[IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target))
            [IO.File]::WriteAllBytes($target,$layer.payload[$key])
        }
        [void]$layer.Remove('payload')
        $proof.layer=$layer
        $roots=@($overlay)+$roots
    }
    $models=Get-ArchitectureLayout
    $rows=@{}
    for ($i=0;$i -lt $models.Count;$i++) {
        $meshes=$models[$i].meshes
        Add-Layout $meshes $i
        foreach($mesh in $meshes) { Add-Layout @($mesh) $i }
    }
    $valid=@($rows.Keys | Where-Object {$rows[$_] -ge 0} |
        Sort-Object {[int]$_.Split(' ')[0]},{[int]$_.Split(' ')[1]},{[int]$_.Split(' ')[2]},{[int]$_.Split(' ')[3]})
    if ($valid.Count -lt 1 -or $valid.Count -gt 384) {throw 'Unexpected catalogue count.'}
    $lines=@("FCARCH1 60 44 52 $($valid.Count)")
    foreach($key in $valid) {$lines+="$($rows[$key]) $key"}
    $proof.rows=$valid.Count
    $proof.ambiguous=$rows.Count-$valid.Count
    $proof.models=$models
    $proof.ms=$elapsed.ElapsedMilliseconds
    [IO.File]::WriteAllText((Join-Path $dest 'architecture.txt'),($lines -join "`n")+"`n",[Text.Encoding]::ASCII)
    $proof | ConvertTo-Json -Depth 10 | Set-Content -LiteralPath (Join-Path $dest 'proof.json') -Encoding utf8
    $proof | ConvertTo-Json -Depth 10
} finally {
    [Environment]::CurrentDirectory=$previous
}
