"""Kokoro TTS that also returns the alignment the model already computed.

WHY THIS EXISTS
    Kokoro is StyleTTS2: a duration predictor decides how many frames each phoneme occupies,
    and the length regulator expands the phoneme encodings by exactly those durations before
    the vocoder runs. So the model KNOWS where every phoneme lands in the waveform it just
    produced. That is ground truth for lip-sync, not an estimate.

    We were throwing it away. OpenAI's /v1/audio/speech schema returns audio bytes and nothing
    else, so serving Kokoro through an OpenAI-compatible endpoint (AMD Lemonade, in our case)
    structurally discards the durations at the HTTP boundary. Verified against our own box:
    Content-Type: audio/wav, no timing headers, /audio/speech/timestamps -> 404.

    The consequence downstream was that FVisemePlanner had to GUESS timing from an assumed
    165wpm and then uniformly rescale to the clip length -- which fixes total drift but not
    the distribution, so every phoneme got time proportional to its spelling rather than to
    how long it was actually voiced.

    Point both speech URLs here to share a waveform and phoneme clock. Existing clients
    may also use /speak independently while another provider serves plain audio.

MEASURED (beta-1, CPU only, no ROCm needed for an 82M model):
    "Welcome to Companion Intelligence." -> 34 phonemes, 499ms inference for 3.02s of audio
    (6.1x realtime); durations summed to 3.05s against 3.02s of emitted audio, a 1% match.
"""
import base64, hmac, io, os, struct, time
import numpy as np
import onnxruntime as ort
from fastapi import Depends, FastAPI, HTTPException, Request, Response
from threading import Lock
from collections import OrderedDict
from functools import lru_cache
import re
from pydantic import BaseModel
from huggingface_hub import hf_hub_download
import json

REPO = os.environ.get("KOKORO_REPO", "onnx-community/Kokoro-82M-v1.0-ONNX-timestamped")
# model.onnx, NOT model_q8f16.onnx: the q8f16 quantization SEGFAULTS the CPU execution
# provider on load (exit 139, no Python traceback). Full precision is 6x realtime here, so
# the quantized variants buy nothing and cost stability.
MODEL_FILE = os.environ.get("KOKORO_MODEL_FILE", "onnx/model.onnx")
SAMPLE_RATE = 24000
# Kokoro emits 24kHz audio at 40 duration-frames per second, so seconds = frames / 40.
# The timestamped model returns continuous predictions, before frame quantization.
FRAME_RATE = 40.0

# Optional shared token. Blank (the default) leaves speech routes open, which is only acceptable because
# the compose stack keeps this service off the host network with no published port. When set,
# Each speech route requires `Authorization: Bearer <token>`; HTTP Basic with the token as the password is
# accepted too, for clients that can only put credentials in a URL. /health stays open so the
# container healthcheck and a bare status probe need no secret -- it reveals nothing but the model
# file name.
_TOKEN = os.environ.get("KOKORO_ALIGN_TOKEN", "").strip()


def _require_token(request: Request) -> None:
    if not _TOKEN:
        return
    scheme, _, value = request.headers.get("authorization", "").partition(" ")
    supplied = ""
    if scheme.lower() == "bearer":
        supplied = value.strip()
    elif scheme.lower() == "basic":
        try:
            supplied = base64.b64decode(value.strip(), validate=True).decode("utf-8").partition(":")[2]
        except ValueError:  # bad base64, non-ASCII header, or undecodable bytes
            supplied = ""
    # Constant-time comparison, so response timing does not leak how much of a guess was right.
    if not supplied or not hmac.compare_digest(supplied.encode("utf-8"), _TOKEN.encode("utf-8")):
        raise HTTPException(status_code=401, detail="missing or invalid token",
                            headers={"WWW-Authenticate": "Bearer"})


app = FastAPI(title="kokoro-align")
_sess = None
_vocab = None
_voices = {}


def _load():
    global _sess, _vocab
    if _sess is None:
        options = ort.SessionOptions()
        options.intra_op_num_threads = max(1, int(os.getenv("KOKORO_THREADS", "6")))
        options.inter_op_num_threads = 1
        options.add_session_config_entry("session.intra_op.allow_spinning", "0")
        session = ort.InferenceSession(hf_hub_download(REPO, MODEL_FILE), sess_options=options,
                                     providers=["CPUExecutionProvider"])
        with open(hf_hub_download(REPO, "tokenizer.json")) as tokenizer:
            _vocab = json.load(tokenizer)["model"]["vocab"]
        _sess = session
    return _sess, _vocab


@lru_cache(maxsize=2)
def _phonemizer(british):
    from misaki import en, espeak
    # misaki is Kokoro's OWN phonemizer, so its IPA symbol set matches the model vocab
    # exactly. A generic G2P would emit symbols the vocab lacks, and those tokens would
    # be dropped silently -- shortening the audio with no error anywhere.
    #
    # The espeak fallback is NOT optional. misaki's dictionary is closed-vocabulary, and
    # without a fallback an out-of-vocabulary word is not flagged -- it is mangled or
    # dropped. Caught on our own opening line: "Welcome to Companion Intelligence, I am
    # Eliza. How can I help you?" phonemized to "...ɪntˈɛləʤᵊns, ˌI æm . hˌW kæn..." --
    # the brand name ELIZA vanished entirely, replaced by a bare full stop. Since phonemes
    # drive both the waveform and the alignment, the character silently failed to say her
    # own name and nothing anywhere reported an error. With the fallback: ɪlˈIzə.
    #
    # Note for anyone reading that phoneme string and reaching for a bug report, as I did:
    # misaki writes DIPHTHONGS as capitals, so hˌW is /haʊ/ ("how") and ˌI is /aɪ/ ("I").
    # Those are correct output, not mangled letters.
    try:
        _g2p = en.G2P(trf=False, british=british, fallback=espeak.EspeakFallback(british=british))
    except Exception as exc:  # espeak-ng missing: degrade loudly rather than silently
        print(f"WARNING: espeak fallback unavailable ({exc}); OOV words will be mangled")
        _g2p = en.G2P(trf=False, british=british)
    return _g2p


def _voice(name: str) -> np.ndarray:
    if name not in _voices:
        # Voice packs are indexed BY TOKEN COUNT -- style is length-dependent in StyleTTS2,
        # so the row must be chosen per utterance, not once at load.
        _voices[name] = np.fromfile(hf_hub_download(REPO, f"voices/{name}.bin"),
                                    dtype=np.float32).reshape(-1, 1, 256)
    return _voices[name]


def _wav_bytes(samples: np.ndarray) -> bytes:
    pcm = np.clip(samples, -1.0, 1.0)
    pcm = (pcm * 32767.0).astype("<i2").tobytes()
    hdr = b"RIFF" + struct.pack("<I", 36 + len(pcm)) + b"WAVEfmt " + struct.pack(
        "<IHHIIHH", 16, 1, 1, SAMPLE_RATE, SAMPLE_RATE * 2, 2, 16) + b"data" + struct.pack("<I", len(pcm))
    return hdr + pcm


class SpeakRequest(BaseModel):
    text: str
    voice: str = "af_sky"
    speed: float = 1.0


@app.get("/health")
def health():
    return {"ok": True, "model": MODEL_FILE, "frame_rate": FRAME_RATE}


def _synthesize(req: SpeakRequest):
    sess, vocab = _load()
    g2p = _phonemizer(req.voice.startswith("b"))
    t0 = time.time()

    phonemes, _ = g2p(req.text)
    ids = [vocab[c] for c in phonemes if c in vocab]
    kept = [c for c in phonemes if c in vocab]
    if not ids:
        raise HTTPException(422, "no pronounceable tokens")
    if len(ids) > 510:
        raise HTTPException(422, "split this utterance into shorter sentences")

    pack = _voice(req.voice)
    # Pad token at both ends, mirroring Kokoro's own pipeline.
    inp = np.array([[0, *ids, 0]], dtype=np.int64)
    style = pack[min(inp.shape[1] - 1, pack.shape[0] - 1)]
    wav, dur = sess.run(None, {
        "input_ids": inp,
        "style": style,
        "speed": np.array([req.speed], dtype=np.float32),
    })
    wav = wav.squeeze()
    dur = np.asarray(dur).squeeze().astype(float)
    # Kokoro renders each phoneme for a whole number of 40 Hz frames, with
    # a one-frame minimum. Preserve the predictions for a different model
    # unless this rule exactly accounts for every sample of this waveform.
    rendered_frames = np.maximum(1, np.rint(dur))
    if rendered_frames.sum() * SAMPLE_RATE == len(wav) * FRAME_RATE:
        dur = rendered_frames

    # Align the duration vector back onto the symbols. inp carries a pad at each end, so the
    # interior maps 1:1 onto the kept phonemes; anything left over is trailing silence, which
    # the client wants explicitly so it can close the mouth at the right moment.
    spans, t = [], 0.0
    for i, frames in enumerate(dur):
        seconds = float(frames) / FRAME_RATE
        sym = kept[i - 1] if 1 <= i <= len(kept) else ""
        spans.append({"symbol": sym, "start": round(t, 4),
                      "duration": round(seconds, 4), "frames": float(frames)})
        t += seconds

    return _wav_bytes(wav), {
        "sample_rate": SAMPLE_RATE,
        "audio_seconds": round(len(wav) / SAMPLE_RATE, 4),
        "phonemes": "".join(kept),
        "frame_rate": FRAME_RATE,
        "spans": spans,
        "infer_ms": round((time.time() - t0) * 1000, 1),
    }

# Unreal asks for alignment and audio concurrently. A bounded, one-use
# rendezvous keeps them on exactly the same sample clock. No text or voice
# data is written to disk or shared across distinct utterances.
_pending = OrderedDict()
_lock = Lock()


def _pair(req: SpeakRequest, endpoint: str):
    if not re.fullmatch(r"[a-z]{2}_[a-z0-9_]{1,48}", req.voice):
        raise HTTPException(422, "invalid voice")
    if not req.text.strip() or len(req.text) > 2048 or not .5 <= req.speed <= 2:
        raise HTTPException(422, "invalid utterance or speed")
    key = (req.voice, req.speed, req.text)
    with _lock:
        now = time.monotonic()
        while _pending and next(iter(_pending.values()))[0] <= now:
            _pending.popitem(last=False)
        previous = _pending.pop(key, None)
        if previous and previous[1] != endpoint:
            return previous[2]
        result = _synthesize(req)
        _pending[key] = (time.monotonic() + 3, endpoint, result)
        if len(_pending) > 4:
            _pending.popitem(last=False)
        return result


@app.post("/speak", dependencies=[Depends(_require_token)])
def speak(req: SpeakRequest):
    wav, timing = _pair(req, "spans")
    return {**timing, "audio_wav_b64": base64.b64encode(wav).decode("ascii")}


class WavRequest(BaseModel):
    input: str
    voice: str = "af_sky"
    speed: float = 1.0
    response_format: str = "wav"


@app.post("/api/v1/audio/speech", dependencies=[Depends(_require_token)])
@app.post("/v1/audio/speech", dependencies=[Depends(_require_token)])
def audio(req: WavRequest):
    if req.response_format != "wav":
        raise HTTPException(422, "only wav is supported")
    wav, timing = _pair(SpeakRequest(text=req.input, voice=req.voice, speed=req.speed), "wav")
    return Response(wav, media_type="audio/wav", headers={"Cache-Control": "no-store",
                    "Server-Timing": "kokoro;dur=" + str(timing["infer_ms"])})
