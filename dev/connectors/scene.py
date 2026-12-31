"""Only invoked by Blender in a disposable directory."""
import json
from pathlib import Path
import sys
import bpy

scene = bpy.context.scene
if sys.argv[-1] == "preview":
    if not scene.camera:
        raise RuntimeError("Scene requires a camera")
    scene.render.engine = "BLENDER_WORKBENCH"
    scene.render.use_compositing = False
    scene.render.use_sequencer = False
    scene.render.resolution_x = 640
    scene.render.resolution_y = 360
    scene.render.resolution_percentage = 100
    scene.render.image_settings.file_format = "PNG"
    scene.render.filepath = str(Path.cwd()/"preview.png")
    bpy.ops.render.render(write_still=True)
else:
    data = {"scene":scene.name,"count":len(scene.objects),
            "objects":[[obj.name,obj.type] for obj in list(scene.objects)[:100]]}
    Path("scene.json").write_text(json.dumps(data),encoding="utf8")
