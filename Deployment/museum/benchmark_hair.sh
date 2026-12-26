#!/usr/bin/env bash
# Pass a packaged Linux Development executable and an unused output folder.
set -euo pipefail
umask 077
ulimit -c 0
exe=$(realpath "${1:?path to the Development binary}")
out=$(realpath -m "${2:?unused run folder}")
style=${3:?bob, pony or waves}
mode=${4:?rigid or rods}
duration=${5:-16}
size=${6:-1280x720}
case $style in bob)room=0;;pony)room=1;;waves)room=2;;*)exit 2;;esac
case $mode in rigid)option=(-MuseumHairRigid);;rods)option=();;*)exit 2;;esac
[[ -x $exe && $duration =~ ^[0-9]+$ && $size =~ ^[0-9]+x[0-9]+$ ]] || exit 2
(( 10#$duration >= 8 && 10#$duration <= 120 )) || exit 2
duration=$((10#$duration))
if [[ -f /usr/share/vulkan/icd.d/nvidia_icd.json ]];then export VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/nvidia_icd.json;fi
export MHLLM_MUSEUM_LIVE=0 MHLLM_COMPANION=0 MHLLM_OPENING_SHOT=0
mkdir "$out"
free=$(nvidia-smi --query-gpu=memory.free --format=csv,noheader,nounits|head -1)
(( free >= 1530 )) || { echo "Insufficient spare GPU memory";exit 2; }
nvidia-smi --query-gpu=name,memory.free,memory.total,driver_version,power.limit --format=csv >"$out/hardware.csv"
nvidia-smi --query-gpu=timestamp,memory.used,utilization.gpu,power.draw,temperature.gpu,clocks.gr --format=csv,nounits -lms 200 >"$out/gpu.csv" &
monitor=$!
trap 'kill $monitor 2>/dev/null || true;wait "$monitor" 2>/dev/null || true' EXIT
timeout -k 6 "$((duration + 60))" "$exe" /Game/JuneMuseum/Gallery -JuneMuseum -MuseumHairBenchmark \
    "-MuseumHairSeconds=$duration" "-ini:Engine:[SystemSettings]:r.PSOPrecaching=0" "-ini:Engine:[/Script/Engine.Engine]:bSmoothFrameRate=False" \
    "${option[@]}" "-MuseumHair=$style" "-MuseumRoom=$room" "-UserDir=$out" -SaveToUserDir -RenderOffscreen -vulkan -sm6 -NoHMD -noxr -NoSound -NoSplash -stdout -FullStdOutLogOutput -NoSteam \
    -NoAnalytics -NoEOS -Windowed -ForceRes "-ResX=${size%x*}" "-ResY=${size#*x}" -DisableAllScreenMessages -NoVSync -unattended -NoCrashDialog \
    "-ExecCmds=r.SetRes ${size}w,r.HairStrands.LODMode 0,r.MotionBlurQuality 0,r.ScreenPercentage 100,r.Streaming.PoolSize 340,r.DepthOfFieldQuality 0,r.AntiAliasingMethod 2,r.Tonemapper.Sharpen 0.25,t.MaxFPS 0,r.VSync 0,t.MaxFPS,r.VSync,r.ScreenPercentage" >"$out/take.log" 2>&1 &
job=$!
(
while kill -0 "$job" 2>/dev/null; do
 avail=$(nvidia-smi --query-gpu=memory.free --format=csv,noheader,nounits |head -1)
 if (( avail < 325 )); then
  echo "Memory guard. Remaining $avail MiB."
  kill -TERM "$job" || true
  break
 fi
 sleep .12
done
) &
guard=$!
wait "$job"
wait "$guard" || true
grep -E 'MUSEUM_BENCH|MUSEUM_HAIR|MUSEUM_ROOM|t.MaxFPS =|r.VSync =|r.ScreenPercentage =' "$out/take.log" >"$out/run.log"
cat "$out/run.log"
grep -q "MUSEUM_BENCH start=${size} fixed=0 pictures=2" "$out/run.log"
grep -q 'disjoint=0 saved=1' "$out/run.log"
grep -q "MUSEUM_ROOM $room .*guide=1 complete=1" "$out/run.log"
if [[ $mode == rigid ]];then expected='simulation=0 spheres=0';else expected='simulation=1 spheres=7';fi
grep -q "MUSEUM_HAIR $style rods=1 $expected .*spring=0" "$out/run.log"
[[ -f "$out/Saved/Hair/warm-0.png" && -f "$out/Saved/Hair/warm-1.png" && -s "$out/Saved/Hair/frame.csv" ]]
