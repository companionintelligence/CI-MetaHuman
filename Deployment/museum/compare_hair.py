"""Join matched museum PNG captures into a private hair comparison."""
from pathlib import Path
import argparse
import subprocess

PAIRS = (("bob", "Velvet bob"), ("pony", "High ponytail"), ("waves", "Long waves"))
COUNT = 240


def shots(physics):
    if physics:
        for number, (style, title) in enumerate(PAIRS):
            yield style, COUNT, f"{title}   /   {1960 + number * 10}s", "Rigid attachment", "Simulated strands"
        yield "contacts", COUNT // 2, "Long waves   /   1990s", "Contacts off", "Head, neck and shoulders"
        yield "probe", COUNT // 2, "Ear-level probe   /   1990s", "Marker only", "Sphere touches hair"
    else:
        for number, (style, title) in enumerate(PAIRS):
            yield style, COUNT, f"{1960 + 10 * number}s gallery", "June   /   Original hair", title


def load(folder, count):
    if sorted(p.name for p in folder.glob("frame-*.png")) != [f"frame-{i:04d}.png" for i in range(count)]:
        raise ValueError(f"Expected exactly {count} numbered frames in {folder}")
    return str(folder / "frame-%04d.png")


def edit(root, movie, physics=False):
    if movie.exists():
        raise FileExistsError(movie)
    cmd = ["ffmpeg", "-nostdin", "-n", "-loglevel", "error"]
    filters = []
    clips = list(shots(physics))
    labels = ("CONTROL", "NIAGARA") if physics else ("BEFORE", "AFTER")
    for number, (style, count, caption, left, right) in enumerate(clips):
        folders = (f"{style}-L", f"{style}-R") if physics else (f"{number}-stock", f"{number}-{style}")
        for name in folders:
            cmd.extend(["-framerate", "30", "-i", load(root / name, count)])
        graph = (f"[{number * 2}:v][{number * 2 + 1}:v]hstack=inputs=2,"
                 "pad=iw:ih+120:0:0:color=0x101b22,"
                 "drawbox=x=iw/2-1:y=0:width=2:height=ih:color=0x101b22@0.7:t=fill,"
                 "drawbox=x=0:y=ih-120:width=iw/2:height=4:color=0xe5af6a:t=fill,"
                 "drawbox=x=iw/2:y=ih-120:width=iw/2:height=4:color=0x6fe3d2:t=fill")
        for x, label, detail, accent in ((40, labels[0], left, "0xe5af6a"),
                                         (1000, labels[1], right, "0x6fe3d2")):
            graph += (f",drawtext=font=Sans:text='{label}':x={x}:y=h-90:fontsize=21:fontcolor={accent},"
                      f"drawtext=font=Sans:text='{detail}':x={x}:y=h-59:fontsize=34:fontcolor=white")
        graph += (f",drawtext=font=Sans:text='{caption}':x=920-tw:y=h-55:fontsize=24:fontcolor=0xc1d3db,"
                  f"drawtext=font=Sans:text='Unreal Engine   /   {number + 1} of {len(clips)}':x=w-tw-40:y=h-55:fontsize=24:fontcolor=0xc1d3db[p{number}]")
        filters.append(graph)
    inputs = "".join(f"[p{i}]" for i in range(len(clips)))
    filters.append(f"{inputs}concat=n={len(clips)}:v=1:a=0,format=yuv420p[out]")
    subprocess.run(cmd + ["-filter_complex", ";".join(filters), "-map", "[out]", "-an", "-c:v", "libx264",
                          "-crf", "16", "-threads", "6", "-movflags", "+faststart", str(movie)], check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("movie", type=Path)
    parser.add_argument("--physics", action="store_true", help="compare rigid, simulated and contact-control takes")
    args = parser.parse_args()
    edit(args.root, args.movie, args.physics)
