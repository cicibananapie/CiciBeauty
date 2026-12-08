"""Verify exact solution matching and conservative handling of busy IDEs."""

from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from windows import visual_studio


class VisualStudioTests(unittest.TestCase):
    def test_same_solution_with_normalized_path_is_not_opened_again(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "build").mkdir()
            project = root / "build" / "CiciDevelopment.sln"
            project.touch()
            opened = str(root / "build" / ".." / "build" / project.name)
            if sys.platform == "win32":
                opened = opened.upper()
            with mock.patch.object(visual_studio, "inspect_solutions", return_value={
                "solutions": [opened], "uninspected": []
            }), mock.patch.object(visual_studio.os, "startfile", create=True) as launch:
                self.assertFalse(visual_studio.open_solution(project))
            launch.assert_not_called()

    def test_same_name_in_different_directory_does_not_block_opening(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            project = root / "one" / "CiciDevelopment.sln"
            with mock.patch.object(visual_studio, "inspect_solutions", return_value={
                "solutions": [str(root / "two" / project.name)], "uninspected": []
            }), mock.patch.object(visual_studio.os, "startfile", create=True) as launch:
                self.assertTrue(visual_studio.open_solution(project))
            launch.assert_called_once_with(project.resolve())

    def test_no_running_ide_opens_solution(self):
        project = Path("build/cicibeauty.sln")
        with mock.patch.object(visual_studio, "inspect_solutions", return_value={
            "solutions": [], "uninspected": []
        }), mock.patch.object(visual_studio.os, "startfile", create=True) as launch:
            self.assertTrue(visual_studio.open_solution(project))
        launch.assert_called_once_with(project.resolve())

    def test_uninspectable_ide_does_not_cause_a_duplicate_launch(self):
        with mock.patch.object(visual_studio, "inspect_solutions", return_value={
            "solutions": [], "uninspected": [123]
        }), mock.patch.object(visual_studio.os, "startfile", create=True) as launch:
            self.assertFalse(visual_studio.open_solution(Path("build/CiciDevelopment.sln")))
        launch.assert_not_called()

    def test_inspection_failure_does_not_fail_build_or_launch_another_ide(self):
        for error in [OSError("PowerShell unavailable"), ValueError("Invalid response"),
                      subprocess.TimeoutExpired("inspect", 15)]:
            with self.subTest(error=error), mock.patch.object(
                visual_studio, "inspect_solutions", side_effect=error
            ), mock.patch.object(visual_studio.os, "startfile", create=True) as launch:
                self.assertFalse(visual_studio.open_solution(Path("build/CiciDevelopment.sln")))
            launch.assert_not_called()


if __name__ == "__main__":
    unittest.main()
