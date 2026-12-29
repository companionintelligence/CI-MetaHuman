"""Pack Companion Avatar's museum export for UE 5. Coordinates change here exactly once."""
import json
from math import isfinite
from pathlib import Path
import shutil
import struct
import sys

DECADES = ["museum-%ds" % year for year in (1960, 1970, 1980, 1990)]
VERTEX = struct.Struct("<fffBBBBff")


def unreal(x, y, z):
    # The spectator at positive Z looks along +X in Unreal, with +Y on their right.
    return [-100 * z, 100 * x, 100 * y]


def encode(mesh, stream):
    xyz, uv, rgb = mesh["positions"], mesh["uvs"], mesh["colors"]
    normal, index = mesh["normals"], mesh["indices"]
    count = len(xyz) // 3
    if (len(xyz) != 3 * count or len(normal) != len(xyz) or len(rgb) != len(xyz)
            or len(uv) not in (0, count*2) or not (0 < count <= 1_000_000)
            or not (0 < len(index) <= 3_000_000) or len(index) % 3
            or min(index) < 0 or max(index) >= count
            or not all(map(isfinite, xyz + normal + uv + rgb))):
        raise ValueError("Malformed mesh " + mesh["name"])
    stream.write(struct.pack("<ii", count, len(index)))
    pivot = unreal(*mesh["pivot"])
    for i in range(count):
        j = i * 3
        x, y, z = unreal(*xyz[j:j+3])
        a, b, c = normal[j:j+3]
        # Bake a soft ceiling and side key into linear vertex colours for the unlit display cases.
        light = 1 if mesh["unlit"] else .42 + .27*max(b, 0) + .38*max(0, -.38*a+.52*b+.76*c)
        tint = [round(255*min(1, max(0,v*light))) for v in rgb[j:j+3]]
        tex = uv[2*i:2*i+2] if uv else [0,0]
        stream.write(VERTEX.pack(x-pivot[0], y-pivot[1], z-pivot[2], *tint, 255, *tex))
    stream.write(struct.pack("<%di" % len(index), *index))


def pack(src, out, guests=None):
    src, out = Path(src), Path(out)
    out.mkdir(exist_ok=True, parents=True)
    catalogue = json.loads((src/"museum.json").read_text())
    if [r["id"] for r in catalogue["rooms"]] != DECADES:
        raise ValueError("Expected four museum decades in sequence")
    for room in catalogue["rooms"]:
        name = room["id"]
        payload = json.loads((src/(name+".json")).read_text())
        if payload["id"] != name or len(room["things"]) != 4:
            raise ValueError("Missing stations for "+name)
        display = []
        meshes = payload["meshes"]
        if guests:
            guest = json.loads((Path(guests)/(name+"-guest.json")).read_text())
            if not guest or any(m["kind"] != "guest" for m in guest):
                raise ValueError("Missing guest for " + name)
            meshes.extend(guest)
        with (out/(name+".bin")).open("wb") as stream:
            for m in meshes:
                texture = m["texture"]
                if texture:
                    if Path(texture).name != texture or not texture.startswith(name+"-") or not texture.endswith(".png"):
                        raise ValueError("Invalid local texture")
                    source = Path(guests) if guests and m["kind"] == "guest" else src
                    shutil.copyfile(source/texture, out/texture)
                encode(m, stream)
                display.append(dict(texture=texture, transparent=m["transparent"], pivot=unreal(*m["pivot"]),
                                    axis=unreal(*m["axis"]), kind=m["kind"], drive=m["drive"]))
        for thing in room["things"]:
            thing["at"] = unreal(*thing["at"])
        room["display"] = display
    (out/"museum.json").write_text(json.dumps(catalogue, ensure_ascii=False), encoding="utf-8")


if __name__ == "__main__":
    pack(*sys.argv[1:])
