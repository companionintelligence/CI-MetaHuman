import base64
import io
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest

if sys.platform.startswith('linux') or sys.platform == 'darwin':
    from feed_hair import push, serve


@unittest.skipUnless(sys.platform.startswith('linux') or sys.platform == 'darwin', 'POSIX file lock')
class FeedTests(unittest.TestCase):
    def test_survives_a_new_process_and_sequence_rollover(self):
        with TemporaryDirectory() as tmp:
            folder = Path(tmp)
            for i in range(1, 23):
                raw = bytes([i, 1, 2, 3])
                packet = {'pcm': base64.b64encode(raw).decode()}
                self.assertEqual(push(folder, packet)['id'], i)
                self.assertEqual((folder / f'{i:08}.bin').read_bytes(), raw)
            self.assertEqual((folder / 'last').read_text(), '22')
            self.assertFalse((folder / '.staging').exists())

    def test_actions_are_distinct_from_even_sized_audio(self):
        with TemporaryDirectory() as tmp:
            folder = Path(tmp)
            for i, name in enumerate(('start', 'stop', 'quit'), 1):
                self.assertTrue(push(folder, {'action': name})['ok'])
                self.assertEqual((folder / f'{i:08}.bin').read_bytes(), bytes([i]))

    def test_reject_damaged_or_large_input_without_echoing_it_or_skipping(self):
        with TemporaryDirectory() as tmp:
            folder = Path(tmp)
            data = ['{}', '[]', '???', '{"action":"wrong"}', '{"pcm":"AA=="}',
                    '{"pcm":""}', '{"pcm":"private words"}', '{"pcm":"' + 'A'*640004 + '"}',
                    '{"action":"start"}']
            out = io.StringIO()
            serve(folder, data, out)
            records = [json.loads(row) for row in out.getvalue().splitlines()]
            self.assertEqual(records[:-1], [{'ok': False}] * (len(data)-1))
            self.assertEqual(records[-1]['id'], 1)
