# SPDX-FileCopyrightText: BANANAPIE LIMITED
# SPDX-License-Identifier: MIT
# See LICENSES/MIT.txt for the full license text.

from __future__ import annotations

import sys
import json
import tempfile
import unittest
import urllib.request  # Load native proxy support before tests override sys.platform.
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import cici


class BuildWorkflowTests(unittest.TestCase):
    def setUp(self):
        platform = mock.patch("cici.sys.platform", "darwin")
        platform.start()
        self.addCleanup(platform.stop)
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.runtime = Path(temporary.name)
        (self.runtime / "runtime-manifest.json").write_text(json.dumps({
            "schema_version": 1, "platform": "macos", "architecture": "arm64",
            "version": "1.2.3", "configuration": "Release", "official_build": True,
        }))
        contents = self.runtime / "ciciinstaller.app/Contents"
        for name in ("MacOS/ciciinstaller", "Helpers/ciciluma", "Helpers/ciciupdater",
                     "Helpers/cicifeedback", "Helpers/cicicrashreporter", "Helpers/cicicrashhandler",
                     "Helpers/cicirelay.app/Contents/MacOS/cicirelay", "Resources/defaultsetting.json",
                     "Resources/effects/1.cici", "Resources/models/model.bin"):
            path = contents / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b"runtime")
        patcher = mock.patch("package.prepare_runtime", return_value=self.runtime)
        self.prepare = patcher.start()
        self.addCleanup(patcher.stop)

    def test_development_build_assembles_before_deployment(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory).resolve()
            operations = []

            def assemble(args, binaries):
                operations.append("assemble")
                self.assertEqual(root / "build/artifacts/bin/Debug", args.stage_dir)
                self.assertFalse(args.official)

            with mock.patch("cici.sys.platform", "darwin"), mock.patch(
                "pull_depends.process_deps", side_effect=lambda _: operations.append("dependencies")
            ), mock.patch(
                "cici.build", side_effect=lambda _: operations.append("plugin") or root / "binaries"
            ), mock.patch("package.assemble", side_effect=assemble), mock.patch(
                "cici.deploy_local", side_effect=lambda _: operations.append("deploy")
            ):
                cici.main(["dev", "--pull-deps",
                           "--build-dir", str(root / "build"), "--output-dir", str(root / "output")])
            self.assertEqual(["dependencies", "plugin", "assemble", "deploy"], operations)

    def test_binary_runtime_builds_and_assembles_without_deployment(self):
        with mock.patch("cici.sys.platform", "darwin"), mock.patch("cici.build") as build, mock.patch(
            "package.assemble"
        ) as assemble, mock.patch("cici.deploy_local") as deploy:
            cici.main(["package"])
        build.assert_called_once()
        assemble.assert_called_once()
        deploy.assert_not_called()
        self.assertEqual("1.2.3", build.call_args.args[0].version)
        self.assertEqual(self.runtime, assemble.call_args.args[0].runtime_root)
        self.prepare.assert_called_once()

    def test_explicit_development_version_and_plugin_channel_are_preserved(self):
        with mock.patch("cici.build") as build, mock.patch("package.assemble"):
            cici.main(["package", "--version", "9.8.7", "--channel-id", "custom"])
        args = build.call_args.args[0]
        self.assertEqual("9.8.7", args.version)
        self.assertEqual("custom", args.channel_id)

    def test_official_version_mismatch_fails_before_plugin_compilation(self):
        with mock.patch("cici.build") as build:
            with self.assertRaisesRegex(ValueError, "Runtime version mismatch"):
                cici.main(["package", "--version", "9.8.7", "--official"])
        build.assert_not_called()

    def test_invalid_runtime_fails_before_plugin_compilation(self):
        (self.runtime / "ciciinstaller.app/Contents/Helpers/ciciluma").unlink()
        with mock.patch("cici.build") as build:
            with self.assertRaises(FileNotFoundError):
                cici.main(["package"])
        build.assert_not_called()

    def test_official_source_requires_matching_tag_and_clean_worktree(self):
        for head, status, succeeds in (("commit", "", True), ("other", "", False),
                                       ("commit", " M source.cpp", False)):
            with self.subTest(head=head, status=status), mock.patch(
                "cici.subprocess.run",
                side_effect=[mock.Mock(stdout=head), mock.Mock(stdout="commit"), mock.Mock(stdout=status)],
            ) as git:
                if succeeds:
                    cici.validate_official_source("1.2.3")
                else:
                    with self.assertRaises(ValueError):
                        cici.validate_official_source("1.2.3")
                self.assertIn("refs/tags/macos_1.2.3^{commit}", git.call_args_list[1].args[0])

    def test_missing_official_tag_is_rejected(self):
        import subprocess
        with mock.patch("cici.subprocess.run", side_effect=[
            mock.Mock(stdout="commit"), subprocess.CalledProcessError(1, "git")
        ]):
            with self.assertRaisesRegex(ValueError, "does not exist"):
                cici.validate_official_source("1.2.3")

    def test_local_runtime_flags_are_not_public(self):
        with mock.patch("sys.stderr"):
            for flag in ("--runtime-package", "--runtime-source"):
                with self.subTest(flag=flag), self.assertRaises(SystemExit):
                    cici.create_parser().parse_args(["package", flag, "runtime"])

    def test_platform_release_config_is_selected_by_default(self):
        for platform, filename in (("darwin", "runtime_mac.json"), ("win32", "runtime_win.json")):
            with self.subTest(platform=platform), mock.patch("cici.sys.platform", platform):
                args = cici.create_parser().parse_args(["dev"])
                self.assertEqual(cici.ROOT / "config" / filename, args.runtime_config)
                self.assertIsNone(args.runtime_package)

    def test_plugin_build_selects_only_public_targets(self):
        args = cici.create_parser().parse_args(["build", "--build-dir", "build-test"])
        with mock.patch("cici.subprocess.run") as run:
            cici.build(args)
        command = run.call_args.args[0]
        self.assertEqual(["cicibeauty", "cicibeautyStub"], command[command.index("--target") + 1:])

    def test_public_build_clears_local_bundle_output_for_every_mode(self):
        for mode in ("build", "dev", "package"):
            with self.subTest(mode=mode):
                args = cici.create_parser().parse_args([mode, "--version", "1.2.3"])
                with mock.patch("cici.subprocess.run") as run:
                    cici.build(args)
                self.assertIn("-DCICI_LOCAL_BUNDLE_ROOT=", run.call_args_list[0].args[0])

    def test_local_development_passes_bundle_root_and_deploys_the_same_app(self):
        args = cici.create_parser().parse_args(["dev", "--version", "1.2.3"])
        args.local_bundle_root = (self.runtime / "private build/artifacts/bin").resolve()
        with mock.patch("cici.subprocess.run") as run:
            cici.build(args)
        self.assertIn(f"-DCICI_LOCAL_BUNDLE_ROOT={args.local_bundle_root.as_posix()}",
                      run.call_args_list[0].args[0])
        with mock.patch("cici.build"), mock.patch("package.assemble"), mock.patch("cici.deploy_local") as deploy:
            cici.run(args)
        deploy.assert_called_once_with(args.local_bundle_root / "Debug")

    def test_local_bundle_output_is_rejected_outside_macos_development(self):
        for mode, platform, official in (("package", "darwin", False), ("dev", "win32", False),
                                         ("dev", "darwin", True)):
            with self.subTest(mode=mode, platform=platform, official=official):
                args = cici.create_parser().parse_args([mode, "--version", "1.2.3"])
                args.local_bundle_root = self.runtime
                args.official = official
                with mock.patch("cici.sys.platform", platform), mock.patch("cici.subprocess.run") as run:
                    with self.assertRaisesRegex(ValueError, "only supported for macOS development"):
                        cici.build(args)
                run.assert_not_called()

    def test_official_build_preserves_existing_build_tree(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            marker = root / "existing-build"
            marker.write_text("keep")
            with mock.patch("cici.sys.platform", "darwin"), mock.patch("cici.build") as build:
                with self.assertRaisesRegex(ValueError, "empty --build-dir"):
                    cici.main(["build", "--official", "--build-dir", str(root)])
            build.assert_not_called()
            self.assertEqual("keep", marker.read_text())

    def test_ide_opens_plugin_project_after_build_assembly_and_deployment(self):
        operations = []
        with mock.patch("cici.build", side_effect=lambda _: operations.append("build") or self.runtime), mock.patch(
            "package.assemble", side_effect=lambda *_: operations.append("assemble")
        ) as assemble, mock.patch("cici.deploy_local", side_effect=lambda _: operations.append("deploy")), mock.patch(
            "cici.subprocess.run", side_effect=lambda *_, **__: operations.append("open")
        ) as run:
            cici.main(["dev", "--ide"])
        self.assertEqual(["build", "assemble", "deploy", "open"], operations)
        run.assert_called_once_with(["open", str(cici.ROOT / "build/cicibeauty.xcodeproj")], check=True)
        self.prepare.assert_called_once()
        self.assertEqual("1.2.3", assemble.call_args.args[0].version)

    def test_internal_ide_build_can_skip_opening_without_skipping_deployment(self):
        args = cici.create_parser().parse_args(["dev", "--ide"])
        with mock.patch("cici.build") as build, mock.patch("cici.subprocess.run") as run, mock.patch(
            "package.assemble"
        ) as assemble, mock.patch("cici.deploy_local") as deploy:
            cici.run(args, open_ide=False)
        build.assert_called_once()
        run.assert_not_called()
        assemble.assert_called_once()
        deploy.assert_called_once()

    def test_windows_ide_uses_shared_solution_open_check_after_deployment(self):
        with mock.patch("cici.sys.platform", "win32"):
            args = cici.create_parser().parse_args(["dev", "--ide", "--version", "1.2.3"])
            operations = []
            with mock.patch("cici.build", side_effect=lambda _: operations.append("build") or self.runtime), mock.patch(
                "package.assemble", side_effect=lambda *_: operations.append("assemble")
            ), mock.patch("cici.deploy_local", side_effect=lambda _: operations.append("deploy")), mock.patch(
                "windows.visual_studio.open_solution", side_effect=lambda _: operations.append("open-check")
            ) as open_solution:
                cici.run_prepared(args)
            self.assertEqual(["build", "assemble", "deploy", "open-check"], operations)
            open_solution.assert_called_once_with(cici.ROOT / "build/cicibeauty.sln")

    def test_ide_compiles_both_plugin_targets(self):
        args = cici.create_parser().parse_args(["dev", "--ide", "--version", "1.2.3"])
        with mock.patch("cici.subprocess.run") as run:
            cici.build(args)
        self.assertEqual(2, run.call_count)
        command = run.call_args.args[0]
        self.assertIn("--build", command)
        self.assertEqual(["cicibeauty", "cicibeautyStub"], command[command.index("--target") + 1:])

    def test_ide_does_not_open_or_deploy_after_build_failure(self):
        import subprocess
        with mock.patch("cici.build", side_effect=subprocess.CalledProcessError(1, "build")), mock.patch(
            "cici.subprocess.run"
        ) as run, mock.patch("package.assemble") as assemble, mock.patch("cici.deploy_local") as deploy:
            with self.assertRaises(subprocess.CalledProcessError):
                cici.main(["dev", "--ide"])
        run.assert_not_called()
        assemble.assert_not_called()
        deploy.assert_not_called()

    def test_windows_build_uses_selected_visual_studio_environment(self):
        args = cici.create_parser().parse_args(["build"])
        with mock.patch("cici.sys.platform", "win32"), mock.patch(
            "cici.find_vs_environment", return_value=Path("custom/VsDevCmd.bat")
        ), mock.patch("cici.run_streaming_shell") as run:
            cici.build(args)
        command = run.call_args.args[0]
        self.assertIn(f'"{Path("custom/VsDevCmd.bat")}" && ', command)
        self.assertIn("--target cicibeauty cicibeautyStub", command)


if __name__ == "__main__":
    unittest.main()
