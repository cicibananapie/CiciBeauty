# SPDX-FileCopyrightText: BANANAPIE LIMITED
# SPDX-License-Identifier: MIT
# See LICENSES/MIT.txt for the full license text.

from __future__ import annotations

import io
import json
import struct
import sys
import tarfile
import tempfile
import unittest
import zipfile
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from package import assemble, write_windows_setup
from runtime_package import validate_runtime


class RuntimePackageTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="cici-package-test-")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.runtime = self.root / "runtime"
        self.runtime.mkdir()
        self.manifest = {"schema_version": 1, "platform": "windows", "architecture": "x64",
                         "version": "1.2.3", "configuration": "Debug",
                         "official_build": False}
        (self.runtime / "runtime-manifest.json").write_text(json.dumps(self.manifest))
        for name in ("installer/ciciinstaller.exe", "root/cicirunner.exe", "root/uninstall.exe",
                     "slot/ciciluma.dll", "slot/ciciupdater.dll",
                     "slot/cicifeedback.dll", "slot/cicirelay.dll", "slot/cicicrashreporter.dll",
                     "slot/cicicrashhandler.dll",
                     "slot/avutil-59.dll", "slot/swresample-5.dll", "slot/swscale-8.dll",
                     "slot/avcodec-61.dll", "slot/avformat-61.dll", "slot/avfilter-10.dll",
                     "slot/Resources/defaultsetting.json",
                     "slot/Resources/effects/1.cici", "slot/Resources/models/model.bin"):
            file = self.runtime / name
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_bytes(b"private-runtime")
        self.lens_icons = {f"{effect_id}.png": f"runtime-lens-icon-{effect_id}".encode("ascii")
                           for effect_id in (1011, 1012, 1013, 1014)}
        icons = self.runtime / "slot/Resources/effecticons"
        icons.mkdir()
        for name, content in self.lens_icons.items():
            (icons / name).write_bytes(content)

    def validate(self, **kwargs):
        return validate_runtime(self.runtime, **dict(
            {"platform": "windows", "version": "1.2.3"}, **kwargs))

    def test_matching_runtime_and_missing_helper(self):
        self.assertEqual(self.validate(), self.manifest)
        (self.runtime / "slot/ciciluma.dll").unlink()
        with self.assertRaises(FileNotFoundError):
            self.validate()

    def test_mismatch_and_bundled_plugin_are_rejected(self):
        for field, value in (("version", "1.2.4"), ("platform", "macos")):
            with self.subTest(field=field), self.assertRaises(ValueError):
                self.validate(official=True, **{field: value})
        (self.runtime / "slot/cicibeauty.dll").write_bytes(b"stale-plugin")
        with self.assertRaises(ValueError):
            self.validate()

    def test_release_official_runtime_accepts_debug_nonofficial_plugin(self):
        self.manifest.update(configuration="Release", official_build=True)
        (self.runtime / "runtime-manifest.json").write_text(json.dumps(self.manifest))
        self.assertEqual(self.manifest, self.validate(official=False))

    def test_development_plugin_version_can_differ_from_runtime(self):
        self.assertEqual(self.manifest, self.validate(version="9.8.7", official=False))

    def test_malformed_runtime_metadata_is_rejected(self):
        for field, value in (("configuration", "invalid"), ("official_build", "false"),
                             ("architecture", "arm64"), ("version", "latest")):
            with self.subTest(field=field):
                manifest = dict(self.manifest, **{field: value})
                (self.runtime / "runtime-manifest.json").write_text(json.dumps(manifest))
                with self.assertRaises(ValueError):
                    self.validate()

    def test_setup_trailer_matches_existing_installer(self):
        stub, payload, result = (self.root / name for name in ("stub.exe", "payload.zip", "setup.exe"))
        stub.write_bytes(b"installer-stub")
        payload.write_bytes(b"zip-payload")
        write_windows_setup(stub, payload, result)
        data = result.read_bytes()
        magic, version, offset, size = struct.unpack("<24sIQQ", data[-44:])
        self.assertEqual((magic.rstrip(b"\0"), version), (b"CICI_SETUP_PAYLOAD_V1", 1))
        self.assertEqual(data[offset:offset + size], payload.read_bytes())
        self.assertEqual(data[:offset], stub.read_bytes())

    def test_unconfigured_release_fails_before_download(self):
        import package
        config = self.root / "runtime.json"
        config.write_text(json.dumps({"artifacts": {"runtime": {"repository": ""}}}))
        args = SimpleNamespace(output_dir=self.root / "output", runtime_package=None,
                               runtime_config=config, version="1.2.3", channel_id="test")
        with mock.patch.object(package, "install_dependencies") as install:
            with self.assertRaisesRegex(ValueError, "Runtime Release is not configured"):
                assemble(args, self.root / "binaries")
        install.assert_not_called()

    def test_release_assembly_uses_rebuilt_plugin_without_private_checks(self):
        self.manifest["configuration"] = "Release"
        (self.runtime / "runtime-manifest.json").write_text(json.dumps(self.manifest))
        archive = self.root / "runtime.tar.gz"
        with tarfile.open(archive, "w:gz") as tar:
            tar.add(self.runtime, arcname="runtime")
        binaries = self.root / "binaries"
        binaries.mkdir()
        for name in ("cicibeauty.dll", "cicibeautyStub.dll"):
            (binaries / name).write_bytes(b"rebuilt-public-plugin")
        args = SimpleNamespace(output_dir=self.root / "output", runtime_package=archive,
                               version="1.2.3", config="Release", channel_id="test", official=False,
                               build_dir=self.root / "build", stage_dir=None, build_id="test-build")
        dependencies = self.root / "dependencies"
        (dependencies / "vcrt").mkdir(parents=True)
        (dependencies / "vcrt/VC_redist.x64.exe").write_bytes(b"public-vcrt")
        (dependencies / "obsQT/plugins/platforms").mkdir(parents=True)
        (dependencies / "obsQT/plugins/platforms/qwindows.dll").write_bytes(b"public-qt")
        args.build_dir.mkdir()
        (args.build_dir / "CMakeCache.txt").write_text(f"CICI_DEPENDENCIES_DIR:PATH={dependencies}\n")
        signing = SimpleNamespace(is_signed=lambda _: False, require_signtool=mock.Mock())
        with mock.patch("package.sys.platform", "win32"), mock.patch("package.package_symbols_sidecar"), \
                mock.patch.dict(sys.modules, {"codesign": signing}):
            products = assemble(args, binaries)
        with zipfile.ZipFile(products[0]) as update:
            self.assertEqual(update.read("cicibeauty.dll"), b"rebuilt-public-plugin")
            self.assertEqual(update.read("ciciluma.dll"), b"private-runtime")
            self.assertEqual(update.read("platforms/qwindows.dll"), b"public-qt")
            self.assertNotIn("slot/cicibeauty.dll", update.namelist())
            self.assertIn("Resources/LICENSES/GPL-2.0-or-later.txt", update.namelist())
            for name, content in self.lens_icons.items():
                self.assertEqual(update.read(f"Resources/effecticons/{name}"), content)
        setup = products[1].read_bytes()
        _, _, offset, size = struct.unpack("<24sIQQ", setup[-44:])
        with zipfile.ZipFile(io.BytesIO(setup[offset:offset + size])) as payload:
            for file in ("slot/cicibeauty.dll", "root/cicirunner.exe", "root/uninstall.exe", "redist/VC_redist.x64.exe"):
                self.assertIn(file, payload.namelist())
            self.assertEqual(payload.read("redist/VC_redist.x64.exe"), b"public-vcrt")

    def test_runtime_requires_all_declared_helpers(self):
        self.manifest["helpers"] = ["cicillm"]
        (self.runtime / "runtime-manifest.json").write_text(json.dumps(self.manifest))
        with self.assertRaisesRegex(FileNotFoundError, "cicillm.dll"):
            self.validate()
        (self.runtime / "slot/cicillm.dll").touch()
        self.validate()

    def test_local_macos_assembly_replaces_stale_app_from_flat_binaries(self):
        app = self.root / "development/ciciinstaller.app"
        app.mkdir(parents=True)
        (app / "stale").touch()
        contents = self.runtime / app.name / "Contents"
        binaries = self.root / "flat-binaries"
        for name in ("cicibeauty.so", "cicibeautyStub.plugin/Contents/MacOS/cicibeautyStub"):
            file = binaries / name
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_bytes(b"current-local-build")
        library = contents / "Frameworks/libcrypto.3.dylib"
        library.parent.mkdir(parents=True)
        library.write_bytes(b"runtime-library")
        library.chmod(0o444)
        icons = contents / "Resources/effecticons"
        icons.mkdir(parents=True)
        for name, content in self.lens_icons.items():
            (icons / name).write_bytes(content)
        args = SimpleNamespace(output_dir=self.root / "output", runtime_root=self.runtime,
                               version="1.2.3", config="Debug",
                               channel_id="test", official=False, build_dir=self.root / "build",
                               stage_dir=app.parent, build_id="local-test", sign_identity="")

        def collect_symbols(_build, _config, _archive, **options):
            self.assertEqual(b"current-local-build", options["binary_files"][0].read_bytes())

        sign = mock.Mock()
        modules = {
            "mac.codesign": SimpleNamespace(codesign_bundle=sign, codesign_file=mock.Mock(),
                                        verify_codesign=lambda _: True),
            "dittozip": SimpleNamespace(create_update_zip=lambda *_: True),
            "dmg": SimpleNamespace(create_direct_run_dmg=mock.Mock()),
        }
        with mock.patch("package.sys.platform", "darwin"), mock.patch(
            "package.validate_runtime", return_value=self.manifest
        ), mock.patch("package.package_symbols_sidecar", side_effect=collect_symbols), mock.patch.dict(
            sys.modules, modules
        ):
            products = assemble(args, binaries)
        sign.assert_called_once_with(mock.ANY, "-", hardened_runtime=False, timestamp=False)
        self.assertFalse((app / "stale").exists())
        contents = app / "Contents"
        library = contents / "Frameworks/libcrypto.3.dylib"
        icons = contents / "Resources/effecticons"
        self.assertEqual(b"current-local-build", (contents / "Frameworks/cicibeauty.so").read_bytes())
        self.assertEqual(2, len(products))
        self.assertEqual(b"runtime-library", library.read_bytes())
        self.assertEqual(0o444, library.stat().st_mode & 0o777)
        self.assertTrue((contents / "Resources/cicilogo.png").is_file())
        for name, content in self.lens_icons.items():
            self.assertEqual((icons / name).read_bytes(), content)

    def _official_windows_inputs(self):
        self.manifest.update(configuration="Release", official_build=True)
        (self.runtime / "runtime-manifest.json").write_text(json.dumps(self.manifest))
        binaries = self.root / "official-binaries"
        binaries.mkdir()
        for name in ("cicibeauty.dll", "cicibeautyStub.dll"):
            (binaries / name).write_bytes(b"rebuilt-plugin")
        dependencies = self.root / "official-dependencies"
        (dependencies / "vcrt").mkdir(parents=True)
        (dependencies / "vcrt/VC_redist.x64.exe").write_bytes(b"redist")
        (dependencies / "obsQT/plugins/platforms").mkdir(parents=True)
        (dependencies / "obsQT/plugins/platforms/qwindows.dll").write_bytes(b"qt-platform")
        build = self.root / "official-build"
        build.mkdir()
        (build / "CMakeCache.txt").write_text(f"CICI_DEPENDENCIES_DIR:PATH={dependencies}\n")
        args = SimpleNamespace(output_dir=self.root / "official-output", runtime_root=self.runtime,
                               version="1.2.3", config="Release", channel_id="test", official=True,
                               build_dir=build, stage_dir=None, build_id="test-build")
        return args, binaries

    def test_official_windows_checks_payload_before_archiving_and_setup_after_signing(self):
        args, binaries = self._official_windows_inputs()
        events = []
        signing = SimpleNamespace(
            batch_sign_files=lambda files: events.append(("sign-payload", [Path(f).name for f in files])),
            sign_single_file=lambda file: events.append(("sign-setup", Path(file).name)),
            verify_signed_files=lambda files: events.append(("verify", [Path(f).name for f in files])),
            is_signed=lambda path: False,
            require_signtool=lambda: "signtool.exe",
        )
        import package
        original_zip = package.zip_tree
        def zip_and_record(source, target):
            events.append(("zip", target.name))
            original_zip(source, target)
        with mock.patch("package.sys.platform", "win32"), mock.patch("package.package_symbols_sidecar"), mock.patch.dict(sys.modules, {"codesign": signing}), mock.patch("package.zip_tree", side_effect=zip_and_record):
            assemble(args, binaries)
        self.assertEqual(["sign-payload", "verify", "zip", "zip", "sign-setup", "verify"], [x[0] for x in events])
        for name in ("cicibeauty.dll", "cicibeautyStub.dll", "ciciluma.dll",
                     "avutil-59.dll", "swresample-5.dll", "swscale-8.dll",
                     "avcodec-61.dll", "avformat-61.dll", "avfilter-10.dll",
                     "cicirunner.exe", "uninstall.exe", "qwindows.dll", "VC_redist.x64.exe"):
            self.assertIn(name, events[1][1])
        self.assertEqual([events[4][1]], events[5][1])

    def test_missing_payload_timestamp_blocks_archives_and_setup(self):
        args, binaries = self._official_windows_inputs()
        signing = SimpleNamespace(batch_sign_files=mock.Mock(), sign_single_file=mock.Mock(),
                                  verify_signed_files=mock.Mock(side_effect=RuntimeError("missing timestamp")))
        with mock.patch("package.sys.platform", "win32"), mock.patch("package.package_symbols_sidecar"), mock.patch.dict(sys.modules, {"codesign": signing}), mock.patch("package.zip_tree") as archive:
            with self.assertRaisesRegex(RuntimeError, "missing timestamp"):
                assemble(args, binaries)
        archive.assert_not_called()
        signing.sign_single_file.assert_not_called()

    def test_missing_setup_timestamp_blocks_package_success(self):
        args, binaries = self._official_windows_inputs()
        signing = SimpleNamespace(batch_sign_files=mock.Mock(), sign_single_file=mock.Mock(),
                                  verify_signed_files=mock.Mock(side_effect=[None, RuntimeError("setup missing timestamp")]),
                                  is_signed=lambda path: False, require_signtool=lambda: "signtool.exe")
        with mock.patch("package.sys.platform", "win32"), mock.patch("package.package_symbols_sidecar"), mock.patch.dict(sys.modules, {"codesign": signing}):
            with self.assertRaisesRegex(RuntimeError, "setup missing timestamp"):
                assemble(args, binaries)
        signing.sign_single_file.assert_called_once()


if __name__ == "__main__":
    unittest.main()
