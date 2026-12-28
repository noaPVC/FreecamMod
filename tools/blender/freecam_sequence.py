"""Blender camera export for the FreecamMod sequence library."""
bl_info = {
    "name": "Freecam camera sequence",
    "author": "FreecamMod contributors",
    "version": (1, 0, 0),
    "blender": (4, 2, 0),
    "location": "File > Export > Freecam Camera (.fcseq)",
    "description": "Bake the evaluated perspective camera to Freecam timeline tracks",
    "category": "Import-Export",
}

import math
import os
from pathlib import Path
import re
import tempfile
import time

import bpy
from bpy.props import EnumProperty, FloatProperty, FloatVectorProperty, StringProperty
from bpy_extras.io_utils import ExportHelper
from mathutils import Matrix, Vector

# Blender is right-handed and looks down local -Z. Freecam uses its camera's
# right, up and forward columns, with Y up in the world. Both reflections matter.
WORLD = Matrix(((1, 0, 0), (0, 0, 1), (0, 1, 0)))
LENS = Matrix.Diagonal(Vector((1, 1, -1)))
LIMIT = 18000


def check(ok, problem):
    if not ok:
        raise ValueError(problem)


def checked_name(path):
    name = path.stem
    check(path.suffix == ".fcseq" and re.fullmatch(r"[a-zA-Z0-9_-]{1,40}", name),
          "Use 1–40 letters, digits, hyphens or underscores followed by .fcseq")
    check(not re.fullmatch(r"(?i)CON|PRN|AUX|NUL|COM[0-9]|LPT[0-9]", name), "Reserved filename")
    check(path.parent.is_dir(), "Select an existing folder")
    check(not os.path.lexists(path), "Choose a new name to preserve the existing take")


def sample(context, axis):
    scene = context.scene
    depsgraph = context.evaluated_depsgraph_get()
    camera = scene.camera
    check(camera is not None and camera.type == 'CAMERA', "No active camera")
    cam = camera.evaluated_get(depsgraph)
    check(cam.data.type == 'PERSP', "Only perspective cameras are supported")
    check(abs(cam.data.shift_x) < 1e-6 and abs(cam.data.shift_y) < 1e-6,
          "Freecam cannot represent lens shift")
    m = cam.matrix_world
    check(all(math.isfinite(x) for row in m for x in row), "Nonfinite camera transform")
    basis = m.to_3x3().normalized()
    check(abs(basis.determinant()-1) < 1e-5, "Mirrored, sheared or degenerate camera transform")
    q = (WORLD @ basis @ LENS).to_quaternion().normalized()
    # Use Blender's projection so AUTO sensor fit, aspect, portrait and pixel
    # aspect are all treated the same way as they are for the render.
    render = scene.render
    p = cam.calc_matrix_camera(depsgraph, x=render.resolution_x, y=render.resolution_y,
                               scale_x=render.pixel_aspect_x, scale_y=render.pixel_aspect_y)
    i = 0 if axis == 'HORIZONTAL' else 1
    angle = 2 * math.atan2(1.0, p[i][i])
    check(math.isfinite(angle) and 0.000126 <= angle <= 3.13, "Unsupported angle of view")
    return WORLD @ m.translation, q, angle


def bake(context, axis='VERTICAL', mode='WORLD', anchor=(0, 0, 0), scale=1.0):
    scene = context.scene
    start, end = scene.frame_start, scene.frame_end
    fps = scene.render.fps / scene.render.fps_base
    check(axis in ('VERTICAL','HORIZONTAL') and mode in ('WORLD','FIRST'), "Invalid export mode")
    check(1 <= end-start+1 <= LIMIT, "Export a range of 1 to 18,000 frames")
    check(0 < fps <= 1000 and (end-start)/fps <= 3600, "Invalid frame rate or over one hour")
    check(math.isfinite(scale) and scale > 0, "Scale must be positive")
    origin = Vector(anchor)
    rows = []
    previous = None
    original = scene.frame_current, scene.frame_subframe
    try:
        for frame in range(start, end+1):
            scene.frame_set(frame)
            try:
                pos, q, fov = sample(context, axis)
                if previous is None:
                    offset = pos.copy() if mode == 'FIRST' else Vector((0,0,0))
                elif previous.dot(q) < 0:
                    q.negate()
                previous = q.copy()
                pos = (pos-offset) * scale + origin
                check(all(abs(x) <= 100000 for x in pos), "Position outside supported range")
                rows.append(((frame-start)/fps, tuple(pos), (q.x, q.y, q.z, q.w), fov))
            except ValueError as exc:
                raise ValueError(f"Frame {frame} · {exc}") from exc
    finally:
        scene.frame_set(original[0], subframe=original[1])
    return rows, fps


def encode(rows, fps):
    def numbers(*xs):
        return " ".join(format(x, ".12g") for x in xs)
    duration = max(rows[-1][0], 1/fps)
    lines = ["FCSEQ 1", "duration "+numbers(duration), "modes linear linear linear", "motion 0 linear"]
    lines.extend("p "+numbers(t,*pos) for t,pos,q,fov in rows)
    lines.extend("r "+numbers(t,*q) for t,pos,q,fov in rows)
    lines.extend("f "+numbers(t,fov) for t,pos,q,fov in rows)
    data = ("\n".join(lines)+"\nend\n").encode("ascii")
    check(len(data) <= 8*1024*1024, "Sequence is too large")
    return data


def write_take(context, path, **settings):
    path = Path(path)
    started = time.perf_counter()
    checked_name(path)
    rows, fps = bake(context, **settings)
    data = encode(rows, fps)
    temp = None
    try:
        with tempfile.NamedTemporaryFile(dir=path.parent, delete=False, suffix=".part") as f:
            temp = Path(f.name)
            f.write(data)
            f.flush()
            os.fsync(f.fileno())
        # Publish only complete data and never replace an existing destination.
        if os.name == 'nt':
            os.rename(temp, path)
            temp = None
        else:
            os.link(temp, path)
    finally:
        if temp is not None:
            temp.unlink(missing_ok=True)
    print("freecam.export source=blender outcome=saved frames=%d fps=%.6f bytes=%d axis=%s mode=%s ms=%.2f" %
          (len(rows),fps,len(data),settings.get('axis','VERTICAL'),settings.get('mode','WORLD'),
           (time.perf_counter()-started)*1000))
    return len(rows)


class EXPORT_SCENE_OT_freecam(bpy.types.Operator, ExportHelper):
    bl_idname = "export_scene.freecam_sequence"
    bl_label = "Export Freecam Camera"
    bl_options = {'PRESET'}
    filename_ext = ".fcseq"
    filter_glob: StringProperty(default="*.fcseq", options={'HIDDEN'})
    axis: EnumProperty(name="Field of view", items=[
        ('VERTICAL',"Vertical","Export Blender's vertical projection angle"),
        ('HORIZONTAL',"Horizontal","Use the horizontal angle if required by your camera setup")])
    mode: EnumProperty(name="Origin", items=[
        ('WORLD',"World","Map Blender world coordinates and add the origin offset"),
        ('FIRST',"First camera frame","Place the first frame at the selected Freecam position")])
    anchor: FloatVectorProperty(name="Freecam XYZ (m)", size=3, subtype='XYZ')
    scale: FloatProperty(name="Metres per Blender unit", default=1.0, min=.00001, max=10000)
    def draw(self, context):
        col = self.layout.column(align=True)
        s = context.scene
        col.label(text=f"Frames {s.frame_start} – {s.frame_end}", icon='CAMERA_DATA')
        col.label(text=f"{s.render.fps/s.render.fps_base:.3f} fps")
        col.separator()
        col.prop(self,"mode")
        col.prop(self,"anchor")
        col.prop(self,"scale")
        col.separator()
        col.prop(self,"axis")
        col.label(text="Use a new name for each take.", icon='INFO')
    def execute(self, context):
        try:
            count = write_take(context, bpy.path.abspath(self.filepath), axis=self.axis,
                               mode=self.mode, anchor=self.anchor, scale=self.scale)
        except (ValueError, OSError, RuntimeError) as exc:
            print("freecam.export source=blender outcome=rejected reason="+type(exc).__name__)
            self.report({'ERROR'}, str(exc) if isinstance(exc, ValueError) else "Cannot save camera sequence")
            return {'CANCELLED'}
        self.report({'INFO'}, f"Exported {count} camera frames")
        return {'FINISHED'}


def menu_export(self, context):
    self.layout.operator(EXPORT_SCENE_OT_freecam.bl_idname, text="Freecam Camera (.fcseq)")


def register():
    bpy.utils.register_class(EXPORT_SCENE_OT_freecam)
    bpy.types.TOPBAR_MT_file_export.append(menu_export)


def unregister():
    bpy.types.TOPBAR_MT_file_export.remove(menu_export)
    bpy.utils.unregister_class(EXPORT_SCENE_OT_freecam)


if __name__ == "__main__":
    register()
