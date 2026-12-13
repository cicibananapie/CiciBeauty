# SPDX-FileCopyrightText: BANANAPIE LIMITED
# SPDX-License-Identifier: MIT
# See LICENSES/MIT.txt for the full license text.

import importlib.util
import os
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest import mock


class WindowsCodeSigningTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        source = Path(__file__).resolve().parents[1] / "windows/codesign.py"
        spec = importlib.util.spec_from_file_location("windows_codesign_token_test", source)
        cls.signing = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(cls.signing)

    def test_default_certificate_and_normalized_override(self):
        for override in (None, " ab " * 20):
            with self.subTest(override=override), mock.patch.dict(os.environ, {}, clear=True):
                if override is not None:
                    os.environ["CICI_SIGN_CERT_SHA1"] = override
                with mock.patch.object(self.signing.subprocess, "run", return_value=subprocess.CompletedProcess([], 0, "", "")) as run:
                    actual = self.signing.require_sign_certificate()
                self.assertEqual(self.signing.DEFAULT_CERTIFICATE_SHA1 if override is None else "AB" * 20, actual)
                self.assertEqual(actual, run.call_args.kwargs["env"]["CICI_SIGN_CERT_SHA1"])
                script = run.call_args.args[0][-1]
                for check in ("HasPrivateKey", "NotAfter", "1.3.6.1.5.5.7.3.3"):
                    self.assertIn(check, script)

    def test_verification_requires_all_signatures_and_timestamps(self):
        with mock.patch.object(self.signing, "get_signtool_path", return_value="signtool"), mock.patch.object(self.signing.subprocess, "check_output") as verify:
            self.assertTrue(self.signing.is_signed("valid.dll"))
        command = verify.call_args.args[0]
        for flag in ("/pa", "/all", "/tw"):
            self.assertIn(flag, command)

    def test_timestamp_warning_prevents_existing_file_from_being_skipped(self):
        def verify(command, **kwargs):
            if command[-1] == "without-timestamp.dll":
                raise subprocess.CalledProcessError(2, command)
            return b"verified"
        with mock.patch.object(self.signing, "get_signtool_path", return_value="signtool"), mock.patch.object(self.signing.subprocess, "check_output", side_effect=verify):
            self.assertEqual(["without-timestamp.dll"], self.signing.unsigned_files(["valid.dll", "without-timestamp.dll"]))
            with self.assertRaisesRegex(RuntimeError, "timestamp"):
                self.signing.verify_signed_files([Path("without-timestamp.dll")])

    def test_successful_sign_command_still_requires_final_timestamp_verification(self):
        with tempfile.TemporaryDirectory() as directory:
            target = Path(directory) / "sample.dll"
            target.touch()
            with mock.patch.object(self.signing, "require_signtool", return_value="signtool"), mock.patch.object(self.signing, "require_sign_certificate", return_value="AB" * 20), mock.patch.object(self.signing, "unsigned_files", side_effect=[[str(target)], [str(target)]]), mock.patch.object(self.signing, "sign_with_retries", return_value=(True, "signed")):
                with self.assertRaisesRegex(RuntimeError, "timestamp"):
                    self.signing.batch_sign_files([target])

    def test_invalid_thumbprint_does_not_invoke_provider(self):
        for value in ("", "1234", "ZZ" * 20):
            with self.subTest(value=value), mock.patch.dict(os.environ, {"CICI_SIGN_CERT_SHA1": value}), mock.patch.object(self.signing.subprocess, "run") as run:
                with self.assertRaises(ValueError):
                    self.signing.require_sign_certificate()
                run.assert_not_called()

    def test_certificate_failure_stops_before_signing(self):
        with mock.patch.dict(os.environ, {}, clear=True), mock.patch.object(self.signing.subprocess, "run", return_value=subprocess.CompletedProcess([], 1, "", "Signing certificate is outside its validity period.")):
            with self.assertRaisesRegex(RuntimeError, "validity period"):
                self.signing.require_sign_certificate()

    def test_sign_command_selects_certificate_without_pin_argument(self):
        with tempfile.TemporaryDirectory() as directory:
            target = Path(directory) / "sample.dll"
            target.touch()
            with mock.patch.object(self.signing.subprocess, "run") as run:
                ok, _, retryable = getattr(self.signing, "__sign_single_file")("signtool.exe", [target], "AB" * 20, "http://ts.ssl.com")
            self.assertTrue(ok)
            self.assertFalse(retryable)
            command = run.call_args.args[0]
            for option, value in (("/sha1", "AB" * 20), ("/fd", "sha256"), ("/td", "sha256"), ("/tr", "http://ts.ssl.com")):
                self.assertEqual(value, command[command.index(option) + 1])
            self.assertNotIn("/p", command)

    def test_timestamp_failures_retry_and_fall_back(self):
        fail = (False, "timestamp server could not be reached", True)
        with mock.patch.object(self.signing, "__sign_single_file", side_effect=[fail, fail, (True, "signed", False)]) as sign, mock.patch.object(self.signing.time, "sleep"):
            self.assertTrue(self.signing.sign_with_retries("signtool", ["test.dll"], "AB" * 20, ["first", "second"], 2)[0])
        self.assertEqual(["first", "first", "second"], [c.args[3] for c in sign.call_args_list])

    def test_pin_cancel_and_unknown_errors_never_retry(self):
        for message in ("Wrong PIN 0x8010006B", "PIN blocked 0x8010006C", "Operation cancelled by the user", "Private key unavailable", "Unknown signing failure"):
            with self.subTest(message=message), mock.patch.object(self.signing, "__sign_single_file", return_value=(False, message, False)) as sign, mock.patch.object(self.signing.time, "sleep") as sleep:
                self.assertFalse(self.signing.sign_with_retries("signtool", ["test.dll"], "AB" * 20, ["first", "second"], 2)[0])
                self.assertEqual(1, sign.call_count)
                sleep.assert_not_called()

    def test_error_classification(self):
        self.assertTrue(self.signing.is_timestamp_failure("SignTool Error: The specified timestamp server either could not be reached or returned an invalid response."))
        for message in ("0x8010006B; timestamp server could not be reached", "PIN incorrect", "SignTool Error: No certificates were found that met all the given criteria.", "0x80090016", "An unknown error occurred"):
            with self.subTest(message=message):
                self.assertFalse(self.signing.is_timestamp_failure(message))

    def test_process_failure_classification(self):
        with tempfile.TemporaryDirectory() as directory:
            target = Path(directory) / "sample.dll"
            target.touch()
            failure = subprocess.CalledProcessError(1, ["signtool"], output="Smart card PIN incorrect 0x8010006B", stderr="")
            with mock.patch.object(self.signing.subprocess, "run", side_effect=failure) as run:
                ok, message, retryable = getattr(self.signing, "__sign_single_file")("signtool", [target], "AB" * 20, "http://ts.ssl.com")
            self.assertFalse(ok)
            self.assertFalse(retryable)
            self.assertIn("0x8010006B", message)
            self.assertEqual(1, run.call_count)

    def test_batch_error_does_not_repeat_individual_pin_attempts(self):
        with tempfile.TemporaryDirectory() as directory:
            targets = [Path(directory) / name for name in ("one.dll", "two.dll")]
            for p in targets:
                p.touch()
            with mock.patch.object(self.signing, "require_signtool", return_value="signtool"), mock.patch.object(self.signing, "require_sign_certificate", return_value="AB" * 20), mock.patch.object(self.signing, "unsigned_files", return_value=targets), mock.patch.object(self.signing, "sign_with_retries", return_value=(False, "PIN incorrect")) as sign:
                with self.assertRaisesRegex(RuntimeError, "PIN incorrect"):
                    self.signing.batch_sign_files(targets)
                self.assertEqual(1, sign.call_count)

    def test_already_signed_files_do_not_require_token(self):
        with tempfile.TemporaryDirectory() as directory:
            target = Path(directory) / "signed.dll"
            target.touch()
            with mock.patch.object(self.signing, "require_signtool", return_value="signtool"), mock.patch.object(self.signing, "unsigned_files", return_value=[]), mock.patch.object(self.signing, "require_sign_certificate") as certificate:
                self.assertTrue(self.signing.batch_sign_files([target]))
                certificate.assert_not_called()

    def test_saved_pin_uses_native_cng_signer_without_signtool_subprocess(self):
        with tempfile.TemporaryDirectory() as directory:
            target = Path(directory) / "sample.dll"
            target.touch()
            with mock.patch.object(self.signing, "get_saved_token_pin", return_value="123456"), mock.patch.object(self.signing, "sign_files_with_cng_pin", return_value=(True, "ok", False)) as cng_sign, mock.patch.object(self.signing.subprocess, "run") as run:
                ok, _, retryable = getattr(self.signing, "__sign_single_file")("signtool.exe", [target], "AB" * 20, "http://ts.ssl.com")
            self.assertTrue(ok)
            self.assertFalse(retryable)
            cng_sign.assert_called_once_with([str(target)], "AB" * 20, "http://ts.ssl.com", "123456")
            run.assert_not_called()

    def test_interactive_env_bypasses_saved_pin(self):
        with mock.patch.dict(os.environ, {"CICI_SIGN_INTERACTIVE": "1"}):
            self.assertIsNone(self.signing.get_saved_token_pin("AB" * 20))

    def test_cng_hresult_error_classification(self):
        self.assertTrue(self.signing.is_timestamp_failure("HRESULT: 0x80096005"))
        self.assertTrue(self.signing.is_timestamp_failure("HRESULT: 0x80072EE2"))
        for msg in ("HRESULT: 0x8010006B", "HRESULT: 0x8010006C", "HRESULT: 0x800704C7"):
            with self.subTest(msg=msg):
                self.assertFalse(self.signing.is_timestamp_failure(msg))

    def test_cng_retry_skips_already_signed_files(self):
        with tempfile.TemporaryDirectory() as directory:
            files = [Path(directory) / name for name in ("a.dll", "b.dll", "c.dll")]
            for p in files:
                p.touch()
            seen_batches = []

            def fake_cng_sign(batch, sha1, ts_url, pin):
                seen_batches.append(list(batch))
                if len(seen_batches) == 1:
                    batch[:] = batch[1:]
                    return False, "HRESULT: 0x80096005", True
                batch.clear()
                return True, "ok", False

            with mock.patch.object(self.signing, "get_saved_token_pin", return_value="123456"), mock.patch.object(self.signing, "sign_files_with_cng_pin", side_effect=fake_cng_sign), mock.patch.object(self.signing.time, "sleep"):
                ok, _ = self.signing.sign_with_retries("signtool", files, "AB" * 20, ["http://ts1", "http://ts2"], 2)

            self.assertTrue(ok)
            self.assertEqual([[str(f) for f in files], [str(f) for f in files[1:]]], seen_batches)


if __name__ == "__main__":
    unittest.main()
