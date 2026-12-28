"""Generate a local-only mod overlay and native shape table. Installation is separate."""
import argparse
import collections
import csv
import hashlib
import json
from pathlib import Path
import re
import subprocess

HERE = Path(__file__).resolve().parent
MAP = Path("map/MapStudio")

def require(ok, message):
    if not ok:
        raise ValueError(message)

def sha(data):
    return hashlib.sha256(data).hexdigest()

MAP_ID = re.compile(r'm\d\d_\d\d_\d\d_\d\d',re.ASCII)


def read_table(path):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        return list(csv.DictReader(stream,delimiter="\t"))


def layouts(value):
    """16-bit native FLVER layouts only. Never match an index count on its own."""
    meshes = [list(map(int, x.split(","))) for x in value.split(";")]
    def align(x):
        return (x+15)//16*16
    def keys(group):
        index_bytes = sum(align(i*2) for _,_,*indices in group for i in indices)
        vertex_bytes = sum(align(v*s) for v,s,*_ in group)
        remaining = index_bytes+vertex_bytes
        for v,s,*indices in group:
            for n in indices:
                if 9000 <= n <= 3000000 and n%3 == 0 and remaining <= 268435456:
                    yield n,remaining,vertex_bytes,s
                remaining -= align(n*2)
            vertex_bytes -= align(v*s)
    yield from keys(meshes)
    if len(meshes)>1:
        for mesh in meshes:
            yield from keys([mesh])


def catalogue(maps, rows):
    groups=collections.defaultdict(list)
    owners=collections.defaultdict(set)
    for row in rows:
        if row["layout"]!="packed":
            continue
        model=(row["map"],row["part"])
        for key in set(layouts(row["meshes"])):
            owners[key].add(model)
        groups[row["map"]].append(row)
    data=[f"FCCOVER1 {len(maps)}"]
    slots={}
    for m in maps:
        block=m["map"]
        parts=[]
        signatures={}
        names=[]
        for row in groups[block]:
            unique={k for k in layouts(row["meshes"]) if len(owners[k])==1}
            if not unique: continue
            fields=list(map(int,row["boxes"].split()))
            require(0<len(fields)<=512*6 and len(fields)%6==0 and max(map(abs,fields))<=10000,"Bad bounds")
            for key in unique:
                signatures[key]=len(parts)
            names.append(row["part"])
            parts.append(f"{len(fields)//6} "+row["boxes"])
        slots[block]=names
        require(len(parts)<=512 and len(signatures)<=16384,"Coverage limit")
        header=[*map(int,block[1:].split('_')),m['changed'],m['eligible_assets'],len(parts),len(signatures)]
        data.append(" ".join(map(str,header)))
        data.extend(parts)
        data.extend(" ".join(map(str,(*key,slot))) for key,slot in sorted(signatures.items()))
    return ("\n".join(data)+"\n").encode("ascii"),slots



def publish(folder,game,base):
    rows=read_table(folder/"maps.tsv")
    expected={f.name.split('.')[0] for root in (game,base) for f in (root/MAP).glob("*.msb.dcx")
              if MAP_ID.fullmatch(f.name.split('.')[0])}
    require(len(rows)==len(expected) and {r['map'] for r in rows}==expected,"Incomplete inventory")
    require(all(r["status"] in ("unchanged","no_group_split","expanded") for r in rows),"Scan errors")
    maps=[r for r in rows if r["status"]=="expanded"]
    require(0<len(maps)<=256,"No supported maps or too many maps")
    entries=read_table(folder/"models.tsv")
    require(collections.Counter(r["map"] for r in entries)==collections.Counter(
        {r['map']:int(r["changed"]) for r in maps}),"Incomplete model report")
    data,slots=catalogue(maps,entries)
    require(len(data)<=16*1024*1024,"Catalogue file too large")
    model_count=sum(map(len,slots.values()))
    masks=sum(int(m["eligible_assets"]) for m in maps)
    outputs={}
    for row in maps:
        rel=MAP/(row['map']+".msb.dcx")
        base_file=base/rel
        source=base_file if base_file.exists() else game/rel
        require(sha(source.read_bytes())==row['input_sha256'],"Stale map "+row['map'])
        outputs[row["map"]]=sha((folder/"overlay"/rel).read_bytes())
        require(outputs[row["map"]]==row['output_sha256'],"Bad overlay "+row['map'])
    require(len([p for p in (folder/'overlay').rglob('*') if p.is_file()])==len(maps),"Unexpected overrides")
    proof=dict(scanned=len(rows),maps=len(maps),pieces=len(entries),assets=masks,models=model_count,
               catalog_sha256=sha(data),output_sha256=outputs,slots=slots)
    print("coverage.checked", {k:proof[k] for k in ("scanned","maps","pieces","assets","models")})
    (folder/"Freecam").mkdir()
    with (folder/"Freecam/coverage.txt").open("xb") as f:
        f.write(data)
    with (folder/"coverage-index.json").open("x", encoding="utf-8") as f:
        json.dump(proof,f,sort_keys=True,indent=2)
    return proof


if __name__=="__main__":
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--out",type=Path,required=True,help="New staging directory")
    ap.add_argument("--base",type=Path,required=True,help="Existing loose mod root")
    ap.add_argument("--game",type=Path,required=True,help="Locally unpacked game root")
    ap.add_argument("--smithbox",type=Path,required=True,help="Local directory with pinned dependencies")
    ap.add_argument("--pieces-only",action="store_true",help="Exclude linked scenery objects")
    args=ap.parse_args()
    folder=args.out.resolve()
    game,base,smithbox=(p.resolve(strict=True) for p in (args.game,args.base,args.smithbox))
    require((game/MAP).is_dir(),"Missing unpacked map data")
    require(all(folder!=p and p not in folder.parents for p in (game,base,smithbox)),
            "Use a separate output directory")
    folder.mkdir(parents=True)
    subprocess.run(["pwsh.exe","-NoProfile","-NonInteractive","-File",str(HERE/"coverage_scan.ps1"),
                    "-OutputDir",str(folder),"-Base",str(base),"-Game",str(game),"-Smithbox",str(smithbox),
                    *(["-PiecesOnly"] if args.pieces_only else [])],check=True)
    publish(folder,game,base)
