# SPDX-FileCopyrightText: BANANAPIE LIMITED
# SPDX-License-Identifier: MIT

from __future__ import annotations

import io
import json
import os
import shutil
import stat
import sys
import tarfile
import tempfile
import unittest
import uuid
import zipfile
from pathlib import Path
from unittest import mock

from scripts import dependency_artifacts as deps
from scripts.tests.test_pull_depends import artifact_config, digest, write_config


@unittest.skipUnless(sys.platform == "win32", "Windows ACL regression tests")
class StagingPermissionsTests(unittest.TestCase):
    def setUp(self):
        # Do not hide the regression by giving the fixture a private temp ACL.
        self.root = Path(tempfile.gettempdir()) / ("cici-acl-test-" + uuid.uuid4().hex)
        self.root.mkdir()
        self.addCleanup(shutil.rmtree, self.root)

    def assert_inherited_acl(self, *paths):
        import ctypes
        from ctypes import wintypes

        security = ctypes.WinDLL("advapi32", use_last_error=True)
        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        security.GetNamedSecurityInfoW.argtypes = [
            wintypes.LPWSTR, ctypes.c_int, wintypes.DWORD,
            ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p,
            ctypes.POINTER(ctypes.c_void_p),
        ]
        security.GetSecurityDescriptorControl.argtypes = [
            ctypes.c_void_p, ctypes.POINTER(wintypes.WORD), ctypes.POINTER(wintypes.DWORD),
        ]
        kernel.LocalFree.argtypes = [ctypes.c_void_p]
        for path in paths:
            descriptor = ctypes.c_void_p()
            self.assertEqual(0, security.GetNamedSecurityInfoW(
                str(path), 1, 4, None, None, None, None, ctypes.byref(descriptor)), str(path))
            try:
                control, revision = wintypes.WORD(), wintypes.DWORD()
                self.assertTrue(security.GetSecurityDescriptorControl(
                    descriptor, ctypes.byref(control), ctypes.byref(revision)))
                self.assertFalse(control.value & 0x1000, f"Private ACL retained on {path}")
            finally:
                kernel.LocalFree(descriptor)

    def test_download_and_install_zip_and_tar_keep_inherited_acl(self):
        for archive_type in ("zip", "tar.gz"):
            with self.subTest(archive=archive_type):
                root = self.root / archive_type
                root.mkdir()
                buffer = io.BytesIO()
                if archive_type == "zip":
                    with zipfile.ZipFile(buffer, "w") as archive:
                        archive.writestr("sdk/lib/test.lib", b"library")
                else:
                    with tarfile.open(fileobj=buffer, mode="w:gz") as archive:
                        for name in ("sdk", "sdk/lib"):
                            member = tarfile.TarInfo(name)
                            member.type = tarfile.DIRTYPE
                            member.mode = 0o755
                            archive.addfile(member)
                        member = tarfile.TarInfo("sdk/lib/test.lib")
                        member.size = len(b"library")
                        archive.addfile(member, io.BytesIO(b"library"))
                content = buffer.getvalue()
                config_path = root / "config.json"
                write_config(config_path, {"sdk": artifact_config(
                    sha256=digest(content), archive=archive_type, asset="sdk." + archive_type,
                )})
                config = deps.load_dependency_config(config_path)
                artifact = config.artifacts[0]
                extractall = tarfile.TarFile.extractall

                def extract_with_legacy_defaults(archive, *args, **kwargs):
                    # Python 3.13 defaults to this policy, whose directory
                    # creation uses mode 0o700 even for ordinary TAR members.
                    if hasattr(tarfile, "fully_trusted_filter"):
                        kwargs["filter"] = "fully_trusted"
                    return extractall(archive, *args, **kwargs)

                with mock.patch.object(tarfile.TarFile, "extractall", extract_with_legacy_defaults):
                    with mock.patch.object(deps.urllib.request, "urlopen", return_value=io.BytesIO(content)):
                        deps.install_dependencies(config, project_root=root, cache_root=root / "cache")
                    # A second install also exercises backup and replacement.
                    deps.install_dependencies(config, project_root=root, cache_root=root / "cache", offline=True)
                installed = root / "depends/sdk"
                self.assertEqual(b"library", (installed / "lib/test.lib").read_bytes())
                self.assert_inherited_acl(
                    installed, installed / "lib", installed / "lib/test.lib",
                    root / "cache/sha256" / artifact.sha256 / artifact.asset,
                )
                self.assertFalse(list(root.glob(".dependency-*")))

    def test_failed_install_restores_inherited_acl(self):
        config_path = self.root / "config.json"
        item = artifact_config(sha256="0" * 64)
        item["install"] = [{"source": name, "destination": name} for name in ("one", "two")]
        write_config(config_path, {"sdk": item})
        config = deps.load_dependency_config(config_path)
        stage = self.root / "stage"
        for name in ("one", "two"):
            (stage / name).mkdir(parents=True)
            (stage / name / "new.txt").write_text("new")
            old = self.root / "depends" / name
            old.mkdir(parents=True)
            (old / "old.txt").write_text("old")
        replace = os.replace

        def fail_second(source, destination):
            if Path(source) == stage / "two":
                raise PermissionError("simulated install failure")
            return replace(source, destination)

        with mock.patch.object(deps.os, "replace", side_effect=fail_second):
            with self.assertRaisesRegex(PermissionError, "simulated"):
                deps.install_staged_artifacts(config, {"sdk": stage}, self.root / "depends")
        for name in ("one", "two"):
            old = self.root / "depends" / name
            self.assertEqual("old", (old / "old.txt").read_text())
            self.assert_inherited_acl(old, old / "old.txt")
        self.assertFalse(list(self.root.glob(".dependency-*")))

    def test_failed_staging_cleans_readonly_files(self):
        with self.assertRaisesRegex(ValueError, "simulated"):
            with deps.temporary_staging_directory(prefix="stage-", dir=self.root) as stage:
                file = stage / "readonly.lib"
                file.write_bytes(b"partial")
                file.chmod(stat.S_IREAD)
                raise ValueError("simulated failure")
        self.assertFalse(list(self.root.iterdir()))


class StagingPlatformTests(unittest.TestCase):
    def test_macos_retains_temporary_directory_behavior_and_cleanup(self):
        with tempfile.TemporaryDirectory() as parent:
            with (
                mock.patch.object(deps.sys, "platform", "darwin"),
                mock.patch.object(deps.tempfile, "TemporaryDirectory",
                                  wraps=tempfile.TemporaryDirectory) as temporary,
            ):
                with deps.temporary_staging_directory(prefix="stage-", dir=Path(parent)) as root:
                    self.assertTrue(root.is_dir())
                    self.assertEqual(Path(parent), root.parent)
                self.assertFalse(root.exists())
                temporary.assert_called_once_with(prefix="stage-", dir=Path(parent))


if __name__ == "__main__":
    unittest.main()
