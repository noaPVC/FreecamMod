#requires -Version 7.4
param([Parameter(Mandatory)][string]$Smithbox,[Parameter(Mandatory)][string[]]$Layers,
      [Parameter(Mandatory)][string]$Scratch)
$ErrorActionPreference='Stop'
Set-StrictMode -Version Latest
$build=Join-Path $PSScriptRoot 'Build-Architecture.ps1'
$root=Join-Path (Resolve-Path -LiteralPath $Scratch).Path ([Guid]::NewGuid().ToString('N'))
$origin=[Environment]::CurrentDirectory
$expected=@{Observe=0;Materials=7;Geometry=3}
foreach($mode in 'Observe','Materials','Geometry') {
    $out=Join-Path $root $mode
    $proof=& $build -Smithbox $Smithbox -Layers $Layers -Output $out -Mode $mode | ConvertFrom-Json
    $catalogue=Get-Content -LiteralPath (Join-Path $out 'architecture.txt')
    if ($proof.event -ne 'architecture.build' -or $proof.mode -ne $mode -or $proof.models.Count -ne 8 -or
        $catalogue[0] -ne "FCARCH1 60 44 52 $($proof.rows)" -or $proof.rows -ne ($catalogue.Count-1) -or
        $proof.rows -gt 384 -or $proof.rows -lt 1 -or $origin -ne [Environment]::CurrentDirectory) {
        throw 'Missing observation evidence.'
    }
    $prior=''
    $families=@{}
    foreach($line in $catalogue[1..($catalogue.Count-1)]) {
        $parts=[int[]]$line.Split(' ')
        if ($parts.Count -ne 5 -or $parts[0] -lt 0 -or $parts[0] -ge 24) {throw 'Bad layout.'}
        $key='{0:D9}{1:D9}{2:D9}{3:D3}' -f $parts[1],$parts[2],$parts[3],$parts[4]
        if([string]::CompareOrdinal($key,$prior) -le 0) {throw 'Unsorted or conflicting geometry.'}
        $prior=$key
        $families[[int][math]::Floor([double]$parts[0]/3)]=1
    }
    if ($families.Count -ne 8 -or @(Get-ChildItem -LiteralPath $out -Filter '*.dcx' -File -Recurse).Count -ne $expected[$mode]) {
        throw 'Incomplete catalogue or unexpected override.'
    }
    if ($mode -ne 'Observe') {
        $layer=$proof.layer
        if($layer.files.Count -ne $expected[$mode] -or $layer.added -le 0 -or $layer.added -gt $layer.limit) {throw 'Layer cost.'}
        $cost=0
        foreach($row in $layer.files) {
            $file=Join-Path $out ('overlay\'+$row.file)
            if ($row.source -eq $row.output -or $row.output -ne (Get-FileHash -LiteralPath $file).Hash) {throw 'File mismatch.'}
            if($mode -eq 'Geometry'){
                if (($row.before.sets -join ',') -ne ($row.after.sets -join ',') -or
                    $row.before.tri[0] -ne $row.after.tri[0] -or $row.before.tri[1] -ne $row.after.tri[1] -or
                    $row.after.tri[2] -gt $row.after.tri[1]) {throw 'Changed near geometry or material passes.'}
                $cost+=($row.after.tri[2]-$row.before.tri[2])*$row.placements
            } else {
                if ($row.before -ge $row.after -or $row.after -gt 1024) {throw 'Invalid color texture.'}
                $cost+=$row.extra
            }
        }
        if ($cost -ne $layer.added) {throw 'Wrong total cost.'}
    }
    "architecture.test mode=$mode layouts=$($proof.rows) files=$($expected[$mode]) result=ok"
}
foreach ($case in @(
    @{name='Observe';opts=@{};reason='Choose a new experiment'},
    @{name='UnderMemory';opts=@{Mode='Materials';LimitMiB=1};reason='Payload budget exceeded'},
    @{name='UnderGeometry';opts=@{Mode='Geometry';MaxTriangles=1};reason='Triangle budget exceeded'}
)) {
    $out=Join-Path $root $case.name
    $opts=$case.opts
    $rejected=$false
    try { $null=& $build -Smithbox $Smithbox -Layers $Layers -Output $out @opts }
    catch {if($_.Exception.Message -notlike ($case.reason+'*')) {throw}; $rejected=$true}
    if (!$rejected -or ($case.name -ne 'Observe' -and (Test-Path -LiteralPath $out)) -or
        $origin -ne [Environment]::CurrentDirectory) {throw 'Invalid build accepted or left output.'}
    "architecture.test case=$($case.name) rejected=1 result=ok"
}
