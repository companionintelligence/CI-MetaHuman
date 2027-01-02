"""Paired Unreal voice requests. No model download or accelerator needed."""
import base64
from concurrent.futures import ThreadPoolExecutor
import unittest
from unittest.mock import patch, Mock

import numpy as np

import app


class Alignment(unittest.TestCase):
    def synthesize(self, raw, count):
        sess = Mock()
        sess.run.return_value = [np.zeros((1, count), dtype=np.float32),
                                 np.array([raw], dtype=np.float32)]
        with patch.object(app, "_load", return_value=(sess, {"a": 1, "b": 2})), \
             patch.object(app, "_phonemizer", return_value=lambda text: ("ab", None)), \
             patch.object(app, "_voice", return_value=np.zeros((8, 1, 256))):
            return app._synthesize(app.SpeakRequest(text="ab", voice="bf_emma", speed=1.08))[1]

    def test_frame_predictions_match_rendered_wav(self):
        # One frame is 600 samples. Independent rounding and a one-frame floor
        # change internal boundaries as well as the total length.
        timing = self.synthesize([1.6, 0.2, 3.7, 0.7], 8 * 600)
        events = timing["spans"]
        self.assertEqual([e["frames"] for e in events], [2, 1, 4, 1])
        self.assertEqual([e["symbol"] for e in events], ["", "a", "b", ""])
        self.assertEqual([e["start"] for e in events], [0, .05, .075, .175])
        self.assertAlmostEqual(events[-1]["start"] + events[-1]["duration"], timing["audio_seconds"])

    def test_preserve_other_model_timing_when_waveform_disagrees(self):
        timing = self.synthesize([1.25, 1.25, 1.25, 1.25], 5 * 600)
        self.assertEqual([e["frames"] for e in timing["spans"]], [1.25] * 4)


class SpeechPair(unittest.TestCase):
    def setUp(self):
        app._pending.clear()
        self.addCleanup(app._pending.clear)
        synth = patch.object(app, "_synthesize", return_value=(b"RIFF-june", {"infer_ms": 0.5}))
        self.synth = synth.start()
        self.addCleanup(synth.stop)
        self.wav = app.WavRequest(input="Good evening", voice="bf_emma")
        self.spans = app.SpeakRequest(text=self.wav.input, voice=self.wav.voice)

    def test_both_orders_and_one_use(self):
        for reverse in [False, True]:
            if reverse:
                timing = app.speak(self.spans)
                audio = app.audio(self.wav)
            else:
                audio = app.audio(self.wav)
                timing = app.speak(self.spans)
            self.assertEqual(base64.b64decode(timing["audio_wav_b64"]), audio.body)
            self.assertEqual(audio.headers["cache-control"], "no-store")
            self.assertFalse(app._pending)
        self.assertEqual(self.synth.call_count, 2)

    def test_concurrent_pair(self):
        with ThreadPoolExecutor(2) as workers:
            wav = workers.submit(app.audio, self.wav)
            spans = workers.submit(app.speak, self.spans)
            self.assertEqual(wav.result().body, base64.b64decode(spans.result()["audio_wav_b64"]))
        self.synth.assert_called_once()

    def test_repeat_and_different_settings_do_not_hit(self):
        app.audio(self.wav)
        app.audio(self.wav)
        for change in [dict(voice="af_sky"), dict(speed=1.2), dict(text="Good morning")]:
            req = dict(text=self.spans.text, voice=self.spans.voice)
            app.speak(app.SpeakRequest(**{**req, **change}))
        self.assertEqual(self.synth.call_count, 5)
        self.assertLessEqual(len(app._pending), 4)

    def test_expiration_and_size(self):
        with patch.object(app.time, "monotonic", return_value=0):
            app.audio(self.wav)
        with patch.object(app.time, "monotonic", return_value=3):
            app.speak(self.spans)
        self.assertEqual(self.synth.call_count, 2)
        for n in range(6):
            app.audio(app.WavRequest(input=str(n)))
        self.assertEqual(len(app._pending), 4)

    def test_bad_requests_do_not_reach_model(self):
        for change in [dict(voice="../voice"), dict(input=" "), dict(speed=0),
                       dict(input="A"*2049), dict(response_format="mp3")]:
            with self.assertRaises(app.HTTPException) as error:
                app.audio(app.WavRequest(**{"input": "Good evening", **change}))
            self.assertEqual(error.exception.status_code, 422)
        self.synth.assert_not_called()


if __name__ == "__main__":
    unittest.main()
