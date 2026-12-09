# SPDX-FileCopyrightText: BANANAPIE LIMITED
# SPDX-License-Identifier: MIT

import hashlib
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest import mock

from scripts import build_utils


class CommonBuildUtilitiesTests(unittest.TestCase):
    def test_streaming_hash_handles_multiple_blocks(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "artifact"
            data = b"resource" * 300000
            path.write_bytes(data)
            self.assertEqual(hashlib.sha256(data).hexdigest(), build_utils.sha256_file(path))

    def test_git_checks_matching_missing_and_mismatched_tags(self):
        git = mock.Mock(side_effect=["same", "same"])
        build_utils.require_git_tag(Path("repo"), "windows_1.2.3", "Plugin", git=git)
        self.assertEqual("refs/tags/windows_1.2.3^{commit}", git.call_args.args[-1])
        for value, message in (("different", "does not match"),
                               (subprocess.CalledProcessError(1, "git"), "does not exist")):
            with self.subTest(value=value), self.assertRaisesRegex(ValueError, message):
                build_utils.require_git_tag(Path("repo"), "macos_1.2.3", "Runtime",
                                            git=mock.Mock(side_effect=["head", value]))

    def test_dirty_worktree_message_is_bounded(self):
        build_utils.require_clean_worktree(Path("repo"), "Plugin", git=mock.Mock(return_value=""))
        git = mock.Mock(return_value="\n".join(f" M file{i}" for i in range(30)))
        with self.assertRaisesRegex(ValueError, "not clean") as error:
            build_utils.require_clean_worktree(Path("repo"), "Runtime", git=git)
        self.assertIn("file19", str(error.exception))
        self.assertNotIn("file20", str(error.exception))
        self.assertTrue(str(error.exception).endswith("..."))

    def test_symbol_drive_falls_back_when_largest_is_not_writable(self):
        with tempfile.TemporaryDirectory() as directory:
            large, small = (Path(directory) / name for name in ("large", "small"))
            large.mkdir()
            small.mkdir()
            (large / "CiciSymbols").touch()
            with mock.patch.object(build_utils.shutil, "disk_usage", side_effect=[
                mock.Mock(free=100), mock.Mock(free=50)
            ]):
                self.assertEqual(small / "CiciSymbols",
                                 build_utils.windows_symbol_storage_root([large, small]))

    def test_no_writable_drive_reports_override(self):
        with self.assertRaisesRegex(OSError, "CICI_SYMBOL_ROOT"):
            build_utils.windows_symbol_storage_root([])


if __name__ == "__main__":
    unittest.main()
