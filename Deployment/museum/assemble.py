"""Mux one -MuseumWalkthrough capture using game-clock times from the Unreal client."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import wave


def takes(folder):
    frames, voices = {}, {}
    for f in folder.iterdir():
        frame = re.fullmatch(r"gallery-(\d+)\.png", f.name)
        sound = re.fullmatch(r"voice-(\d+)-([0-3])\.wav", f.name)
        if frame:
            frames[int(frame[1])] = f
        if sound:
            if sound[2] in voices:
                raise ValueError("Mixed takes. Capture in an empty directory.")
            with wave.open(str(f), "rb") as wav:
                length = round(wav.getnframes()*1000/wav.getframerate())
            voices[sound[2]] = (int(sound[1]), length, f)
    if len(voices) != 4 or not frames:
        raise ValueError("Expected all four live WAVs and Unreal's PNG frames.")
    previous = min(frames)
    for key in "0123":
        start, length, _ = voices[key]
        if length <= 0 or start < previous or start+length > max(frames):
            raise ValueError("Incomplete or overlapping take for room " + key)
        previous = start+length
    return frames, [voices[key] for key in "0123"]


def assemble(source, output):
    source, output = Path(source).resolve(), Path(output).resolve()
    frames, voices = takes(source)
    times = sorted(frames)
    with tempfile.NamedTemporaryFile("w", dir=source, suffix=".ffconcat") as playlist:
        for n, t in enumerate(times):
            duration = times[n+1]-t if n+1 < len(times) else 200
            playlist.write(f"file '{frames[t].name}'\noption framerate 1000\nduration {duration/1000:.3f}\n")
        playlist.write(f"file '{frames[times[-1]].name}'\noption framerate 1000\n")
        playlist.flush()
        command = ["ffmpeg", "-nostdin", "-n", "-loglevel", "error", "-f", "concat", "-safe", "0",
                   "-i", playlist.name]
        graph = []
        for i, (t, _, f) in enumerate(voices):
            command.extend(["-i", str(f)])
            graph.append(f"[{i+1}:a]aresample=48000,adelay={t-times[0]}:all=1[a{i}]")
        graph.append("[a0][a1][a2][a3]amix=inputs=4:normalize=0,apad[mix]")
        command.extend(["-filter_complex", ";".join(graph), "-map", "0:v", "-map", "[mix]",
                        "-vf", "fps=24", "-c:v", "libx264", "-preset", "veryfast", "-crf", "17",
                        "-pix_fmt", "yuv420p", "-c:a", "aac", "-b:a", "160k", "-shortest",
                        "-movflags", "+faststart", str(output)])
        subprocess.run(command, check=True)


if __name__ == "__main__":
    assemble(*sys.argv[1:])
