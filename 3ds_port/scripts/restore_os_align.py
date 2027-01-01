import json, subprocess
from pathlib import Path
table = json.loads(Path(__file__).with_name("os_align.json").read_text())
OBJCOPY = "/opt/devkitpro/devkitARM/bin/arm-none-eabi-objcopy"
OBJDUMP = "/opt/devkitpro/devkitARM/bin/arm-none-eabi-objdump"

def secs(p):
    out = subprocess.check_output([OBJDUMP, "-h", p], text=True)
    d = {}
    for l in out.splitlines():
        parts = l.split()
        if len(parts) > 2 and parts[0].isdigit():
            d[parts[1]] = 1 << int(parts[-1].split("**")[1])
    return d

for o, want in table.items():
    cur = f"build/root/src/{o}.o"
    have = secs(cur)
    args = []
    for k, align in want.items():
        if k in have and have[k] != align:
            args += ["--set-section-alignment", f"{k}={align}"]
    if args:
        subprocess.check_call([OBJCOPY, *args, cur])

mesh = json.loads(Path(__file__).with_name("mesh_align.json").read_text())
cur = "build/voxel/voxel_mesh_builder.o"
have = secs(cur)
args = []
for k, align in mesh.items():
    if k in have and have[k] != align:
        args += ["--set-section-alignment", f"{k}={align}"]
if args:
    subprocess.check_call([OBJCOPY, *args, cur])
