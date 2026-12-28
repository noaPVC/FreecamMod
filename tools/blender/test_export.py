"""Run in Blender in background factory mode, only writes under the specified test directory."""
import bpy
import sys
import math
from mathutils import Quaternion, Vector
from pathlib import Path
import tempfile

sys.path.insert(0,str(Path(__file__).parent))
import freecam_sequence as fc

def near(a,b,tol=2e-5):
    assert abs(a-b)<tol, (a,b)
def vector(a,b):
    assert (Vector(a)-Vector(b)).length < 2e-5,(a,b)
def rejected(fn):
    try:
        fn()
    except ValueError:
        return
    raise AssertionError("Expected rejection")

def run():
    ctx=bpy.context
    scene=ctx.scene
    camera=scene.camera
    scene.render.fps=30
    scene.render.fps_base=1.001
    scene.frame_start=11
    scene.frame_end=71
    scene.render.resolution_x=1920
    scene.render.resolution_y=1080
    scene.render.resolution_percentage=100
    cam=camera.data
    cam.lens=50
    cam.sensor_width=36
    cam.sensor_fit='HORIZONTAL'
    for frame, x, rot in ((11,1,0),(41,4,0.3),(71,9,0.7)):
        scene.frame_set(frame)
        camera.location=(x,2,3)
        camera.rotation_euler=(math.pi/2,0,-rot)
        camera.keyframe_insert(data_path="location")
        camera.keyframe_insert(data_path="rotation_euler")
        cam.lens=50-(frame-11)*.4
        cam.keyframe_insert(data_path="lens")
    scene.frame_set(21,subframe=.25)
    rows,fps=fc.bake(ctx)
    assert scene.frame_current==21 and abs(scene.frame_subframe-.25)<1e-5
    near(fps,30/1.001)
    assert len(rows)==61
    near(rows[-1][0],2.002)
    vector(rows[0][1],(1,3,2))
    vector(rows[-1][1],(9,3,2))
    vector(rows[0][2],(0,0,0,1))
    near(rows[0][3],2*math.atan(36*9/16/100))
    near(rows[-1][3],2*math.atan(36*9/16/52))
    for a,b in zip(rows,rows[1:]):
        assert Vector(a[2]).dot(Vector(b[2]))>=0
    r=rows[-1][2]
    vector(Quaternion((r[3],*r[:3])) @ Vector((0,0,1)),(math.sin(.7),0,math.cos(.7)))
    scaled,_=fc.bake(ctx,mode="FIRST",scale=2,anchor=(3,4,5),axis='HORIZONTAL')
    vector(scaled[0][1],(3,4,5))
    vector(scaled[-1][1],(19,4,5))
    near(scaled[0][3],2*math.atan(36/100))
    dest=Path(tempfile.mkdtemp(dir=sys.argv[-1]))/'BlenderDemo.fcseq'
    assert bpy.ops.export_scene.freecam_sequence(filepath=str(dest))=={'FINISHED'}
    raw=dest.read_bytes()
    assert raw==fc.encode(rows,fps)
    rejected(lambda:fc.write_take(ctx,dest))
    assert dest.read_bytes()==raw
    for name in ('bad name','NUL','COM1','A'*41):
        rejected(lambda:fc.checked_name(dest.with_name(name+'.fcseq')))
    cam.shift_x=.5
    rejected(lambda:fc.bake(ctx))
    assert scene.frame_current==21 and abs(scene.frame_subframe-.25)<1e-5
    cam.shift_x=0
    cam.type='ORTHO'
    rejected(lambda:fc.bake(ctx))
    cam.type='PERSP'
    scene.frame_end=18011
    rejected(lambda:fc.bake(ctx))
    scene.frame_end=scene.frame_start
    scene.render.pixel_aspect_y=2
    near(fc.bake(ctx)[0][0][3],2*math.atan(36*9/8/100))
    print("FREECAM_FIXTURE="+str(dest))
    print("Blender export checks passed")
fc.register()
try:
    run()
finally:
    fc.unregister()
