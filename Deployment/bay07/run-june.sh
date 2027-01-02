#!/usr/bin/env bash
# Run a June-authored package against a local Companion Avatar loopback session.
set -eu
if [ "$#" -lt 1 ]; then
    echo "Usage: run-june.sh path/to/MetaHumanLocalLLM.sh [game flags...]" >&2
    exit 2
fi
export MHLLM_RESIDENT=june MHLLM_BACKEND=ollama
export OLLAMA_BASE_URL="${OLLAMA_BASE_URL:-http://127.0.0.1:5387/pool}"
export OLLAMA_MODEL="${OLLAMA_MODEL:-qwen4:35b-a3b}"
export MHLLM_MEMORY="${MHLLM_MEMORY:-0}"
export MHLLM_OPENING_LINE="${MHLLM_OPENING_LINE:-Welcome to Bay Seven. I am June, your guide on the night shift.}"
export MHLLM_SYSTEM_PROMPT="${MHLLM_SYSTEM_PROMPT:-You are June, the AI guide in a fictional 1970s computer room. Give one short, warm answer. The tape drives store records sequentially on magnetic tape. Avoid inventing names and model numbers. Never claim access to real records or hardware.}"
export KOKORO_VOICE="${KOKORO_VOICE:-bf_emma}"
export MHLLM_FACE_PROFILE="${MHLLM_FACE_PROFILE:-June}"
export MHLLM_FACE_GAIN="${MHLLM_FACE_GAIN:-1.1}"
export MHLLM_FACE_POSE_CAP="${MHLLM_FACE_POSE_CAP:-1.0}"
export MHLLM_EMOTION="${MHLLM_EMOTION:-1}" MHLLM_GAZE="${MHLLM_GAZE:-1}"
if [ -n "${JUNE_VOICE_URL:-}" ]; then
    export KOKORO_SERVER_URL="$JUNE_VOICE_URL" KOKORO_ALIGNER_URL="$JUNE_VOICE_URL"
fi
exec "$@"
