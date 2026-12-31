"""Install the optional worker outside the editable project."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import venv

src = Path(__file__).resolve().parent
dest = Path(os.environ["LOCALAPPDATA"]) / "HelixUI" / "connectors"
dest.mkdir(parents=True,exist_ok=True)
venv.create(dest/"venv", with_pip=True)
subprocess.run([dest/"venv/Scripts/python.exe","-I","-m","pip","install","-r",src/"requirements.txt"],check=True)
for name in ("worker.py","scene.py"):
    shutil.copyfile(src/name,dest/name)
config = dest/"profiles.json"
if not config.exists():
    profiles = {}
    blender = Path(os.environ["ProgramFiles"]) / "Blender Foundation"
    installed = sorted(blender.glob("Blender */blender.exe"))
    if installed:
        profiles["blender"] = dict(type="blender",executable=str(installed[-1]),
                                   allow=["version","inspect","preview"])
    with config.open("x", encoding="utf8") as f:
        json.dump(profiles,f,indent=2)
print(config)
