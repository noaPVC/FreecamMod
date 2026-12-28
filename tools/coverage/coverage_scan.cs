// Build local scenery overlays from the effective map, without changing any models.
using System;
using System.IO;
using System.Linq;
using System.Numerics;
using System.Collections.Generic;
using System.Security.Cryptography;
using SoulsFormats;

public static class MapSurvey {
    static string Hash(byte[] bytes) => Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant();
    static bool Overlap(uint[] a, uint[] b) {
        for (int i=0;i<8;i++) if ((a[i]&b[i])!=0) return true;
        return false;
    }
    static bool CanExpand(uint[] mask, uint[][] floors) =>
        floors.Any(f=>Overlap(mask,f)) && floors.Any(f=>!Overlap(mask,f));
    static bool Visual(MSBE.Part p) => !p.IsShadowOnly && !p.DrawOnlyReflectCam &&
        p.GameEditionDisable==0 && p.MapStudioLayer!=0 && p.EntityID==0 &&
        !p.EntityGroupIDs.Any(v=>v!=0);
    static string Bits(uint[] mask) => string.Join("-",mask.Select(x=>x.ToString("X8")));
    static string MapFile(string root,string id) => Path.Combine(root,"map","MapStudio",id+".msb.dcx");
    static bool Block(string id) {
        if(id.Length!=12 || id[0]!='m') return false;
        for(int i=1;i<id.Length;i++)
            if((i%3==0) ? id[i]!='_' : !char.IsAsciiDigit(id[i])) return false;
        return true;
    }
    static void Check(bool test,string reason) { if(!test) throw new InvalidDataException(reason); }
    static void Exclusive(string path,byte[] bytes) {
        using var s=new FileStream(path,FileMode.CreateNew,FileAccess.Write);
        s.Write(bytes,0,bytes.Length);
    }
    public static void Run(string game,string mod,string output,bool linked) {
        var before=DateTime.UtcNow;
        var ids=new SortedSet<string>(StringComparer.Ordinal);
        foreach (var root in new[]{game,mod}) {
            string d=Path.Combine(root,"map","MapStudio");
            if(Directory.Exists(d)) foreach(var path in Directory.GetFiles(d,"*.msb.dcx")) {
                string id=Path.GetFileName(path).Split('.')[0];
                if(Block(id) && Path.GetFileName(path)==id+".msb.dcx") ids.Add(id);
            }
        }
        Check(ids.Count>0,"No effective maps");
        Directory.CreateDirectory(Path.Combine(output,"overlay","map","MapStudio"));
        using var report=File.CreateText(Path.Combine(output,"maps.tsv"));
        using var models=File.CreateText(Path.Combine(output,"models.tsv"));
        report.AutoFlush=true;
        report.WriteLine("map\tsource\tinput_sha256\tstatus\tfloors\tpieces\tassets\teligible_assets\tchanged\tadded_bits\toutput_sha256\tmilliseconds");
        models.WriteLine("map\tpart\tmodel\toriginal_mask\tlayout\tmeshes\tboxes");
        int seen=0,changed=0,errors=0;
        foreach(var id in ids) {
            var start=DateTime.UtcNow;
            bool custom=File.Exists(MapFile(mod,id));
            var source=MapFile(custom?mod:game,id);
            int edits=0,added=0,groups=0,parts=0,assets=0,props=0;
            string sha="-",dest="-",status="unchanged";
            try {
                byte[] original=File.ReadAllBytes(source);
                sha=Hash(original);
                var map=MSBE.Read(original);
                var floors=map.Parts.Collisions.Select(c=>c.DisplayDataStruct.DisplayGroups)
                    .Where(x=>x.Any(v=>v!=0)).GroupBy(Bits).Select(x=>x.First()).ToArray();
                groups=floors.Length;
                parts=map.Parts.MapPieces.Count;
                assets=map.Parts.Assets.Count;
                if(groups<2) status="no_group_split";
                else {
                    var union=new uint[8];
                    foreach(var f in floors) for(int i=0;i<8;i++) union[i]|=f[i];
                    var links=map.Parts.Collisions.ToDictionary(c=>c.Name,c=>c.DisplayDataStruct.DisplayGroups);
                    var scenery=map.Parts.Assets.Where(p=>linked && Visual(p) && p.ModelName.StartsWith("AEG",StringComparison.Ordinal)
                        && !p.ApplyDestructionToAdjacentAssets && p.AssetSfxParamRelativeID==-1 && p.UnkModelMaskAndAnimID==-1
                        && CanExpand(p.DisplayDataStruct.DrawGroups,floors) && p.PartNames.Any(s=>s!=null &&
                            links.TryGetValue(s,out var display) && Overlap(p.DisplayDataStruct.DrawGroups,display))).ToList();
                    props=scenery.Count;
                    var todo=map.Parts.MapPieces.Where(p=>Visual(p) && CanExpand(p.DisplayDataStruct.DrawGroups,floors)).ToList();
                    if(todo.Count+props>0) {
                        var raw=DCX.Decompress(original.AsMemory()).ToArray();
                        var canonical=map.Write(DCX.Type.None);
                        Check(raw.Length==canonical.Length,"noncanonical_size");
                        var prior=new Dictionary<string,uint[]>();
                        void Expand(string name,uint[] mask) {
                            prior.Add(name,(uint[])mask.Clone());
                            for(int i=0;i<8;i++) {
                                added+=BitOperations.PopCount(union[i]&~mask[i]);
                                mask[i]|=union[i];
                            }
                        }
                        foreach(var p in todo) Expand(p.Name,p.DisplayDataStruct.DrawGroups);
                        foreach(var p in scenery) Expand(p.Name,p.DisplayDataStruct.DrawGroups);
                        // Preserve original padding and every byte outside the exact mask delta,
                        // including fields a serializer normalizes on an unedited round trip.
                        var edited=map.Write(DCX.Type.None);
                        Check(edited.Length==raw.Length,"unexpected_size");
                        var patch=(byte[])raw.Clone();
                        int flips=0;
                        for(int i=0;i<edited.Length;i++) if(edited[i]!=canonical[i]) {
                            Check(raw[i]==canonical[i] && (raw[i]&edited[i])==raw[i],"ambiguous_delta");
                            flips+=BitOperations.PopCount((uint)(edited[i]^raw[i]));
                            patch[i]=edited[i];
                        }
                        Check(flips==added && added>0,"unexpected_delta");
                        var bytes=DCX.Compress(patch.AsSpan(),map.Compression);
                        var restored=DCX.Decompress(bytes.AsMemory()).ToArray();
                        Check(patch.SequenceEqual(restored),"dcx");
                        for(int i=0;i<edited.Length;i++) if(edited[i]!=canonical[i]) restored[i]=canonical[i];
                        Check(raw.SequenceEqual(restored),"raw_restore");
                        var decoded=MSBE.Read(bytes);
                        Check(decoded.Compression==map.Compression,"compression");
                        int n=0;
                        void Restore(string name,uint[] mask) {
                            if(!prior.TryGetValue(name,out var old)) return;
                            n++;
                            for(int i=0;i<8;i++) {
                                Check(mask[i]==(old[i]|union[i]),"wrong_mask");
                                mask[i]=old[i];
                            }
                        }
                        foreach(var p in decoded.Parts.MapPieces) Restore(p.Name,p.DisplayDataStruct.DrawGroups);
                        foreach(var p in decoded.Parts.Assets) Restore(p.Name,p.DisplayDataStruct.DrawGroups);
                        Check(n==todo.Count+props && canonical.SequenceEqual(decoded.Write(DCX.Type.None)),"restore");
                        var rows=new List<string>();
                        foreach(var p in todo) {
                            var shape=Shape(id,p,map,game,mod);
                            rows.Add($"{id}\t{p.Name}\t{p.ModelName}\t{Bits(prior[p.Name])}\t{shape}");
                        }
                        dest=Hash(bytes);
                        Exclusive(MapFile(Path.Combine(output,"overlay"),id),bytes);
                        foreach(string row in rows) models.WriteLine(row);
                        edits=todo.Count; changed++; status="expanded";
                    }
                }
            } catch(Exception e) {
                status="error_"+(e is InvalidDataException ? e.Message.Split('\n')[0].Replace('\t',' ') : e.GetType().Name);
                Console.WriteLine($"coverage.skip map={id} reason={status}");
                errors++;
            }
            report.WriteLine($"{id}\t{(custom?"mod":"game")}\t{sha}\t{status}\t{groups}\t{parts}\t{assets}\t{props}\t{edits}\t{added}\t{dest}\t{(int)(DateTime.UtcNow-start).TotalMilliseconds}");
            if(++seen%100==0) Console.WriteLine($"coverage.scan maps={seen} changed={changed} errors={errors}");
        }
        Console.WriteLine($"coverage.complete total={seen} overlays={changed} errors={errors} seconds={(DateTime.UtcNow-before).TotalSeconds:F2}");
    }
    static string Shape(string id,MSBE.Part.MapPiece p,MSBE map,string game,string mod) {
        string skip(string reason)=>reason+"\t-\t-";
        if(p.ModelName.Length!=7 || p.ModelName[0]!='m' || !p.ModelName.Skip(1).All(char.IsAsciiDigit)) return skip("model_name");
        if(map.Parts.MapPieces.Count(x=>x.ModelName==p.ModelName)!=1) return skip("shared");
        if(p.Scale!=Vector3.One || p.Rotation.Length()>.001f) return skip("transform");
        string relative=Path.Combine("map",id.Substring(0,3),id,id+"_"+p.ModelName.Substring(1)+".mapbnd.dcx");
        if(File.Exists(Path.Combine(mod,relative))) return skip("custom");
        string path=Path.Combine(game,relative);
        if(!File.Exists(path)) return skip("missing");
        try {
            var b=BND4.Read(path);
            var files=b.Files.Where(x=>x.Name.EndsWith(".flver",StringComparison.OrdinalIgnoreCase) ||
                x.Name.EndsWith(".flver.dcx",StringComparison.OrdinalIgnoreCase)).ToArray();
            if(files.Length!=1) return skip("binder");
            var f=FLVER2.Read(files[0].Bytes);
            if(f.Meshes.Count==0 || f.Header.BigEndian) return skip("empty");
            var sets=new List<string>();
            foreach(var m in f.Meshes) {
                if(m.FaceSets.Count<1 || m.VertexBuffers.Count!=1 || m.VertexBuffers[0].EdgeCompressed) return skip("lod");
                int v=m.Vertices.Count,s=f.BufferLayouts[m.VertexBuffers[0].LayoutIndex].Size;
                if(v<3 || v>=65535 || s<12 || s>128 || s%4!=0 ||
                    m.FaceSets.Any(fs=>fs.Indices.Count>3000000 || fs.TriangleStrip)) return skip("format");
                sets.Add($"{v},{s},"+string.Join(",",m.FaceSets.Select(x=>x.Indices.Count)));
            }
            var bounds=new Coverage();
            foreach(var m in f.Meshes) {
                var render=m.FaceSets.Where(fs=>(int)fs.Flags==0).ToArray();
                if(render.Length!=1) return skip("base");
                bounds.Add(m.Vertices,render[0].Triangulate(true,false),p.Position);
            }
            var boxes=bounds.Rows();
            if(boxes.Length==0 || boxes.Length>512) return skip("capacity");
            return "packed\t"+string.Join(";",sets)+"\t"+String.Join(" ",boxes);
        } catch(Exception e) {return skip("unsupported_"+e.GetType().Name);}
    }
}

// Conservative outward-rounded bounds from cells of triangle centroids.
public sealed class Coverage {
    readonly SortedDictionary<(int,int,int),(Vector3 lo,Vector3 hi)> cells=new();
    public void Add(List<FLVER.Vertex> verts, List<int> indices, Vector3 translation) {
        for(int i=0;i+2<indices.Count;i+=3) {
            var a=verts[indices[i]].Position+translation;
            var b=verts[indices[i+1]].Position+translation;
            var c=verts[indices[i+2]].Position+translation;
            var p=(a+b+c)/(3*64f);
            var key=((int)MathF.Floor(p.X),(int)MathF.Floor(p.Y),(int)MathF.Floor(p.Z));
            var lo=Vector3.Min(a,Vector3.Min(b,c));
            var hi=Vector3.Max(a,Vector3.Max(b,c));
            if(cells.TryGetValue(key,out var old)) {
                lo=Vector3.Min(old.lo,lo);
                hi=Vector3.Max(old.hi,hi);
            }
            cells[key]=(lo,hi);
        }
    }
    public string[] Rows() {
        var result=new List<string>();
        foreach(var cell in cells.Values) {
            var l=cell.lo;
            var h=cell.hi;
            result.Add(String.Join(" ",MathF.Floor(l.X),MathF.Floor(l.Y),MathF.Floor(l.Z),
                                       MathF.Ceiling(h.X),MathF.Ceiling(h.Y),MathF.Ceiling(h.Z)));
        }
        return result.ToArray();
    }
}
