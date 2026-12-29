"""Exercise discovery and the explicit editor entry point with a fake Unreal module."""
from pathlib import Path
import runpy
import sys
import unittest
from unittest.mock import MagicMock, patch


PROBE = Path(__file__).with_name("test_import.py")


class TestImportProbe(unittest.TestCase):
    def test_discovery_neither_loads_unreal_nor_imports_an_asset(self):
        with patch.dict(sys.modules, {"unreal": None}):
            runpy.run_path(str(PROBE), run_name="test_import")

        editor = MagicMock()
        with patch.dict(sys.modules, {"unreal": editor}):
            runpy.run_path(str(PROBE), run_name="test_import")
        self.assertEqual(editor.mock_calls, [])

    def test_explicit_editor_invocation_still_runs_the_probe(self):
        editor = MagicMock()
        with patch.dict(sys.modules, {"unreal": editor}):
            runpy.run_path(str(PROBE), run_name="__main__")
        task = editor.AssetImportTask.return_value
        tools = editor.AssetToolsHelpers.get_asset_tools.return_value
        tools.import_asset_tasks.assert_called_once_with([task])
        task.set_editor_property.assert_any_call("destination_path", "/Game/Diorama")
