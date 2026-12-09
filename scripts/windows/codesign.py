# SPDX-FileCopyrightText: BANANAPIE LIMITED
# SPDX-License-Identifier: MIT
# See LICENSES/MIT.txt for the full license text.

import argparse
import os
import re
import shutil
import subprocess
import time
from pathlib import Path

DEFAULT_CERTIFICATE_SHA1 = "60ED7C41980761BC29FCFBADB185B7D2F411E5CF"
DEFAULT_TIMESTAMP_URLS = [
    "http://ts.ssl.com",
    "http://timestamp.digicert.com",
    "http://timestamp.sectigo.com",
    "http://timestamp.globalsign.com/tsa/r6advanced1",
]
DEFAULT_SIGN_RETRIES = 2
SIGN_RETRY_DELAY_SECONDS = 3


def get_signtool_path():
    """Use an explicit tool, PATH, or an installed Windows SDK."""
    configured = os.environ.get("CICI_SIGNTOOL_PATH")
    if configured:
        if not Path(configured).is_file():
            raise FileNotFoundError(f"CICI_SIGNTOOL_PATH does not exist: {configured}")
        return configured
    discovered = shutil.which("signtool.exe") or shutil.which("signtool")
    if discovered:
        return discovered

    roots = []
    sdk_directory = os.environ.get("WindowsSdkDir")
    if sdk_directory:
        roots.append(Path(sdk_directory))
    try:
        import winreg
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE,
                            r"SOFTWARE\Microsoft\Windows Kits\Installed Roots",
                            0, winreg.KEY_READ | winreg.KEY_WOW64_32KEY) as key:
            for name in ("KitsRoot10", "KitsRoot81"):
                try:
                    roots.append(Path(winreg.QueryValueEx(key, name)[0]))
                except OSError:
                    pass
    except (ImportError, OSError):
        pass
    program_files = os.environ.get("ProgramFiles(x86)")
    if program_files:
        roots.extend(Path(program_files) / "Windows Kits" / version for version in ("10", "8.1"))
    for root in roots:
        matches = [path for path in (root / "bin").glob("*/x64/signtool.exe") if path.is_file()]
        if matches:
            return str(max(matches, key=lambda path: tuple(int(value) for value in re.findall(r"\d+", path.parent.parent.name))))
        candidate = root / "bin/x64/signtool.exe"
        if candidate.is_file():
            return str(candidate)
    return None


def is_signed(file_path):
    signtool = get_signtool_path()
    if not signtool:
        print("Error: signtool.exe not found. Please install Windows SDK.")
        return False

    # /tw returns warning status 2 for a missing timestamp. Only status 0 is
    # accepted, including when deciding whether an existing file may be skipped.
    cmd = [signtool, "verify", "/pa", "/all", "/tw", str(file_path)]
    try:
        subprocess.check_output(cmd, stderr=subprocess.STDOUT)
        return True
    except subprocess.CalledProcessError:
        return False


def resolve_timestamp_urls(timestamp_url):
    if timestamp_url is None:
        return DEFAULT_TIMESTAMP_URLS
    if isinstance(timestamp_url, (list, tuple)):
        return [url for url in timestamp_url if url]
    return [timestamp_url]


def require_signtool():
    signtool = get_signtool_path()
    if not signtool:
        raise RuntimeError("signtool.exe not found. Please install Windows SDK.")
    return signtool


def require_sign_certificate():
    """Check the current user's certificate without asking the token for its PIN."""
    thumbprint = re.sub(r"\s+", "", os.environ.get("CICI_SIGN_CERT_SHA1", DEFAULT_CERTIFICATE_SHA1)).upper()
    if re.fullmatch(r"[0-9A-F]{40}", thumbprint) is None:
        raise ValueError("CICI_SIGN_CERT_SHA1 must be a 40-digit certificate SHA1 thumbprint.")
    # Use .NET directly: a PowerShell 7 parent can leave PSModulePath without
    # the Windows PowerShell security module that provides the Cert: drive.
    script = r"""$ErrorActionPreference = 'Stop'
$store = [System.Security.Cryptography.X509Certificates.X509Store]::new('My', 'CurrentUser')
$store.Open([System.Security.Cryptography.X509Certificates.OpenFlags]::ReadOnly)
try {
    $certificates = $store.Certificates.Find([System.Security.Cryptography.X509Certificates.X509FindType]::FindByThumbprint, $env:CICI_SIGN_CERT_SHA1, $false)
    if ($certificates.Count -eq 0) { throw 'Signing certificate not found in CurrentUser\My. Install the token minidriver and reconnect the token.' }
    $certificate = $certificates[0]
    $now = [DateTime]::Now
    if ($certificate.NotBefore -gt $now -or $certificate.NotAfter -le $now) { throw 'Signing certificate is outside its validity period.' }
    if (-not $certificate.HasPrivateKey) { throw 'Signing certificate has no associated private key.' }
    $codeSigning = $false
    foreach ($extension in $certificate.Extensions) {
        if ($extension -is [System.Security.Cryptography.X509Certificates.X509EnhancedKeyUsageExtension]) {
            foreach ($usage in $extension.EnhancedKeyUsages) {
                if ($usage.Value -eq '1.3.6.1.5.5.7.3.3') { $codeSigning = $true }
            }
        }
    }
    if (-not $codeSigning) { throw 'Certificate is not enabled for code signing.' }
} finally { $store.Close() }
"""
    result = subprocess.run(
        ["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", script],
        env=dict(os.environ, CICI_SIGN_CERT_SHA1=thumbprint),
        capture_output=True, text=True, check=False,
    )
    if result.returncode:
        message = (result.stderr or result.stdout or "Certificate validation failed.").strip()
        raise RuntimeError(message)
    return thumbprint


def is_timestamp_failure(output):
    """Only timestamp-service failures may retry a private-key operation."""
    # Smart-card PIN, blocked PIN, cancelled authentication and key-access errors
    # must stop even if the diagnostic also mentions a timestamp server.
    if re.search(r"0x(?:8010006[bcdef]|800900(?:16|22))|\bPIN\b|cancel(?:led|ed)|private key|签名已取消|密码|口令", output, re.I):
        return False
    return bool(re.search(
        r"(?:time.?stamp|时间戳).*(?:could not|cannot|unable|unavailable|invalid|timed? ?out|failed|无法|无效|超时|失败)",
        output, re.I,
    ))


def require_existing_files(file_list):
    files = [str(f) for f in file_list]
    missing_files = [f for f in files if not os.path.exists(f)]
    if missing_files:
        raise FileNotFoundError("Files to sign do not exist: {}".format(", ".join(missing_files)))
    return files


def unsigned_files(file_list):
    return [f for f in file_list if not is_signed(f)]


def __sign_single_file(signtool_path, file_list, certificate_sha1, timestamp_url):
    valid_files = [str(f) for f in file_list if os.path.exists(f)]
    if not valid_files:
        return False, "Error: No valid files found to sign.", False

    cmd = [
        signtool_path,
        "sign",
        "/sha1",
        certificate_sha1,
        "/fd",
        "sha256",
        "/tr",
        timestamp_url,
        "/td",
        "sha256",
        "/v",
    ]
    cmd.extend(valid_files)

    try:
        # The smart-card provider owns the PIN dialog. Never read a saved PIN
        # or send keystrokes to authentication windows.
        subprocess.run(cmd, capture_output=True, text=True, check=True)
        return True, f"Success: Signed {len(valid_files)} files.", False
    except subprocess.CalledProcessError as e:
        output = "\n".join(x.strip() for x in (e.stdout, e.stderr) if x and x.strip())
        if not output:
            output = str(e)
        return False, f"Failed during signing. Error: {output}", is_timestamp_failure(output)


def sign_with_retries(signtool, file_list, certificate_sha1, timestamp_urls, retries_per_timestamp):
    last_message = ""
    total_attempts = len(timestamp_urls) * retries_per_timestamp
    attempt_index = 0

    for timestamp_url in timestamp_urls:
        for attempt in range(1, retries_per_timestamp + 1):
            attempt_index += 1
            print(
                "Signing attempt {}/{} with timestamp server {} ({}/{})".format(
                    attempt_index,
                    total_attempts,
                    timestamp_url,
                    attempt,
                    retries_per_timestamp,
                )
            )
            success, message, retryable = __sign_single_file(signtool, file_list, certificate_sha1, timestamp_url)
            print(message)
            if success:
                return True, message

            last_message = message
            if not retryable:
                return False, last_message
            if attempt < retries_per_timestamp:
                time.sleep(SIGN_RETRY_DELAY_SECONDS)

    return False, last_message


def verify_signed_files(file_list):
    unsigned = unsigned_files(file_list)
    if unsigned:
        raise RuntimeError("Signature or timestamp verification failed: {}".format(", ".join(map(str, unsigned))))


def sign_single_file(file, timestamp_url=None, retries_per_timestamp=DEFAULT_SIGN_RETRIES):
    print(f"Starting signature for file {file}\n" + "-" * 50)
    return batch_sign_files(
        [file],
        timestamp_url=timestamp_url,
        retries_per_timestamp=retries_per_timestamp,
    )


def batch_sign_files(file_list, timestamp_url=None, retries_per_timestamp=DEFAULT_SIGN_RETRIES):
    """
    Main entry point to sign multiple files.
    """
    signtool = require_signtool()
    timestamp_urls = resolve_timestamp_urls(timestamp_url)
    if not timestamp_urls:
        raise RuntimeError("No timestamp servers configured.")

    files = require_existing_files(file_list)
    if not files:
        print("No files need signing.")
        return True

    pending_files = unsigned_files(files)
    if not pending_files:
        print("All files are already signed.")
        return True

    certificate_sha1 = require_sign_certificate()
    print(f"Signing certificate: {certificate_sha1}")
    print("Enter the token PIN in the Windows smart-card dialog if prompted.")
    print(f"Starting batch signature for {len(pending_files)} files...\n" + "-" * 50)

    success, message = sign_with_retries(
        signtool,
        pending_files,
        certificate_sha1,
        timestamp_urls,
        retries_per_timestamp,
    )

    if not success:
        raise RuntimeError(message)

    verify_signed_files(files)
    print("-" * 50)
    print(f"Signature verification passed for {len(files)} files.")
    return True


def main(argv=None):
    parser = argparse.ArgumentParser(description="Sign the supplied Windows binaries.")
    parser.add_argument("files", nargs="+", help="binaries to sign")
    batch_sign_files(parser.parse_args(argv).files)


if __name__ == "__main__":
    main()
