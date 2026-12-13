# SPDX-FileCopyrightText: BANANAPIE LIMITED
# SPDX-License-Identifier: MIT
# See LICENSES/MIT.txt for the full license text.

import argparse
import ctypes
from ctypes import wintypes
import getpass
import os
import re
import shutil
import subprocess
import time
from pathlib import Path

DEFAULT_CERTIFICATE_SHA1 = "60ED7C41980761BC29FCFBADB185B7D2F411E5CF"
KEYRING_SERVICE_NAME = "CiciCodeSign"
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
    if re.search(r"0x(?:8010006[bcdef]|800900(?:16|22)|800704c7)|\bPIN\b|cancel(?:led|ed)|private key|签名已取消|密码|口令", output, re.I):
        return False
    return bool(re.search(
        r"0x(?:80096005|80072e(?:e2|e7|fd))|(?:time.?stamp|时间戳).*(?:could not|cannot|unable|unavailable|invalid|timed? ?out|failed|无法|无效|超时|失败)",
        output, re.I,
    ))


def get_saved_token_pin(certificate_sha1):
    """Read the DPAPI-encrypted token PIN for this certificate from Windows Credential Manager."""
    if os.environ.get("CICI_SIGN_INTERACTIVE", "").strip().lower() in ("1", "true", "yes"):
        return None
    try:
        import keyring
    except ImportError:
        return None
    try:
        pin = keyring.get_password(KEYRING_SERVICE_NAME, certificate_sha1.upper())
    except Exception:
        return None
    return pin if pin else None


def save_token_pin(certificate_sha1, pin):
    """Store the token PIN in Windows Credential Manager (DPAPI-encrypted per certificate)."""
    if not pin:
        raise ValueError("Token PIN must not be empty.")
    import keyring
    keyring.set_password(KEYRING_SERVICE_NAME, certificate_sha1.upper(), pin)


def delete_token_pin(certificate_sha1):
    """Remove any saved token PIN for this certificate from Windows Credential Manager."""
    import keyring
    try:
        keyring.delete_password(KEYRING_SERVICE_NAME, certificate_sha1.upper())
    except keyring.errors.PasswordDeleteError:
        pass


def sign_files_with_cng_pin(file_list, certificate_sha1, timestamp_url, pin):
    """Sign files via Win32 CNG NCRYPT_PIN_PROPERTY + mssign32!SignerSignEx2 (no UI prompt)."""
    crypt32 = ctypes.WinDLL("crypt32.dll", use_last_error=True)
    ncrypt = ctypes.WinDLL("ncrypt.dll")
    mssign32 = ctypes.WinDLL("mssign32.dll")

    CERT_STORE_PROV_SYSTEM_W = ctypes.c_void_p(10)
    CERT_SYSTEM_STORE_CURRENT_USER = 0x00010000
    CERT_STORE_READONLY_FLAG = 0x00008000
    CERT_FIND_SHA1_HASH = 0x00010000
    CERT_NCRYPT_KEY_HANDLE_PROP_ID = 78
    CRYPT_ACQUIRE_ONLY_NCRYPT_KEY_FLAG = 0x00040000
    CRYPT_ACQUIRE_SILENT_FLAG = 0x00000040
    SIGNER_SUBJECT_FILE = 1
    SIGNER_CERT_STORE = 2
    SIGNER_CERT_POLICY_CHAIN = 2
    CALG_SHA_256 = 0x0000800C
    SIGNER_NO_ATTR = 0
    SIGNER_TIMESTAMP_RFC3161 = 2
    OID_SHA256 = b"2.16.840.1.101.3.4.2.1"

    class CRYPT_HASH_BLOB(ctypes.Structure):
        _fields_ = [("cbData", wintypes.DWORD), ("pbData", ctypes.c_void_p)]

    class SIGNER_FILE_INFO(ctypes.Structure):
        _fields_ = [
            ("cbSize", wintypes.DWORD),
            ("pwszFileName", wintypes.LPCWSTR),
            ("hFile", wintypes.HANDLE),
        ]

    class SIGNER_SUBJECT_INFO(ctypes.Structure):
        _fields_ = [
            ("cbSize", wintypes.DWORD),
            ("pdwIndex", ctypes.POINTER(wintypes.DWORD)),
            ("dwSubjectChoice", wintypes.DWORD),
            ("pSignerFileInfo", ctypes.POINTER(SIGNER_FILE_INFO)),
        ]

    class SIGNER_CERT_STORE_INFO(ctypes.Structure):
        _fields_ = [
            ("cbSize", wintypes.DWORD),
            ("pSigningCert", ctypes.c_void_p),
            ("dwCertPolicy", wintypes.DWORD),
            ("hCertStore", wintypes.HANDLE),
        ]

    class SIGNER_CERT(ctypes.Structure):
        _fields_ = [
            ("cbSize", wintypes.DWORD),
            ("dwCertChoice", wintypes.DWORD),
            ("pCertStoreInfo", ctypes.POINTER(SIGNER_CERT_STORE_INFO)),
            ("hwnd", wintypes.HWND),
        ]

    class SIGNER_SIGNATURE_INFO(ctypes.Structure):
        _fields_ = [
            ("cbSize", wintypes.DWORD),
            ("algidHash", wintypes.DWORD),
            ("dwAttrChoice", wintypes.DWORD),
            ("pAttrAuthcode", ctypes.c_void_p),
            ("psAuthenticated", ctypes.c_void_p),
            ("psUnauthenticated", ctypes.c_void_p),
        ]

    crypt32.CertOpenStore.restype = ctypes.c_void_p
    crypt32.CertOpenStore.argtypes = [ctypes.c_void_p, wintypes.DWORD, ctypes.c_void_p, wintypes.DWORD, wintypes.LPCWSTR]
    crypt32.CertFindCertificateInStore.restype = ctypes.c_void_p
    crypt32.CertFindCertificateInStore.argtypes = [ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p, ctypes.c_void_p]
    crypt32.CryptAcquireCertificatePrivateKey.restype = wintypes.BOOL
    crypt32.CryptAcquireCertificatePrivateKey.argtypes = [ctypes.c_void_p, wintypes.DWORD, ctypes.c_void_p, ctypes.POINTER(ctypes.c_void_p), ctypes.POINTER(wintypes.DWORD), ctypes.POINTER(wintypes.BOOL)]
    crypt32.CertSetCertificateContextProperty.restype = wintypes.BOOL
    crypt32.CertSetCertificateContextProperty.argtypes = [ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p]
    crypt32.CertFreeCertificateContext.argtypes = [ctypes.c_void_p]
    crypt32.CertCloseStore.argtypes = [ctypes.c_void_p, wintypes.DWORD]
    ncrypt.NCryptSetProperty.restype = ctypes.c_long
    ncrypt.NCryptSetProperty.argtypes = [ctypes.c_void_p, wintypes.LPCWSTR, ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD]
    ncrypt.NCryptFreeObject.argtypes = [ctypes.c_void_p]
    mssign32.SignerSignEx2.restype = ctypes.c_long
    mssign32.SignerSignEx2.argtypes = [
        wintypes.DWORD,
        ctypes.POINTER(SIGNER_SUBJECT_INFO),
        ctypes.POINTER(SIGNER_CERT),
        ctypes.POINTER(SIGNER_SIGNATURE_INFO),
        ctypes.c_void_p,
        wintypes.DWORD,
        ctypes.c_char_p,
        wintypes.LPCWSTR,
        ctypes.c_void_p,
        ctypes.c_void_p,
        ctypes.c_void_p,
        ctypes.c_void_p,
        ctypes.c_void_p,
    ]

    store = crypt32.CertOpenStore(
        CERT_STORE_PROV_SYSTEM_W, 0, None,
        CERT_SYSTEM_STORE_CURRENT_USER | CERT_STORE_READONLY_FLAG, "MY",
    )
    if not store:
        return False, f"Failed to open CurrentUser\\My certificate store (0x{ctypes.get_last_error():08X}).", False

    cert_ctx = None
    hkey = ctypes.c_void_p()
    caller_free = wintypes.BOOL(False)
    attached_key = False
    try:
        sha1_bytes = bytes.fromhex(certificate_sha1)
        buf = ctypes.create_string_buffer(sha1_bytes, len(sha1_bytes))
        blob = CRYPT_HASH_BLOB(len(sha1_bytes), ctypes.addressof(buf))
        cert_ctx = crypt32.CertFindCertificateInStore(store, 0x00010001, 0, CERT_FIND_SHA1_HASH, ctypes.byref(blob), None)
        if not cert_ctx:
            return False, f"Signing certificate {certificate_sha1} not found in CurrentUser\\My.", False

        key_spec = wintypes.DWORD(0)
        if not crypt32.CryptAcquireCertificatePrivateKey(
            cert_ctx, CRYPT_ACQUIRE_ONLY_NCRYPT_KEY_FLAG | CRYPT_ACQUIRE_SILENT_FLAG,
            None, ctypes.byref(hkey), ctypes.byref(key_spec), ctypes.byref(caller_free),
        ):
            err = ctypes.get_last_error() & 0xFFFFFFFF
            return False, f"Failed to acquire CNG private key (0x{err:08X}).", False

        pin_buf = ctypes.create_unicode_buffer(pin)
        pin_bytes = ctypes.sizeof(pin_buf)
        status = ncrypt.NCryptSetProperty(hkey, "SmartCardPin", ctypes.byref(pin_buf), pin_bytes, 0) & 0xFFFFFFFF
        if status != 0:
            return False, f"Failed to set smart-card PIN via CNG (0x{status:08X}).", False

        if caller_free.value:
            if not crypt32.CertSetCertificateContextProperty(cert_ctx, CERT_NCRYPT_KEY_HANDLE_PROP_ID, 0, hkey):
                err = ctypes.get_last_error() & 0xFFFFFFFF
                return False, f"Failed to bind authenticated CNG key to certificate context (0x{err:08X}).", False
            attached_key = True

        store_info = SIGNER_CERT_STORE_INFO(
            ctypes.sizeof(SIGNER_CERT_STORE_INFO), cert_ctx, SIGNER_CERT_POLICY_CHAIN, None
        )
        signer_cert = SIGNER_CERT(
            ctypes.sizeof(SIGNER_CERT), SIGNER_CERT_STORE, ctypes.pointer(store_info), None
        )
        sig_info = SIGNER_SIGNATURE_INFO(
            ctypes.sizeof(SIGNER_SIGNATURE_INFO), CALG_SHA_256, SIGNER_NO_ATTR, None, None, None
        )

        signed_count = 0
        for index, file_path in enumerate(list(file_list)):
            index_dword = wintypes.DWORD(0)
            file_info = SIGNER_FILE_INFO(ctypes.sizeof(SIGNER_FILE_INFO), str(file_path), None)
            subject_info = SIGNER_SUBJECT_INFO(
                ctypes.sizeof(SIGNER_SUBJECT_INFO), ctypes.pointer(index_dword),
                SIGNER_SUBJECT_FILE, ctypes.pointer(file_info),
            )
            hr = mssign32.SignerSignEx2(
                0,
                ctypes.byref(subject_info),
                ctypes.byref(signer_cert),
                ctypes.byref(sig_info),
                None,
                SIGNER_TIMESTAMP_RFC3161,
                OID_SHA256,
                timestamp_url,
                None, None, None, None, None,
            ) & 0xFFFFFFFF
            if hr != 0:
                if isinstance(file_list, list):
                    file_list[:] = list(file_list)[index:]
                msg = f"Failed during CNG signing of {file_path} with timestamp {timestamp_url}. HRESULT: 0x{hr:08X}"
                return False, msg, is_timestamp_failure(msg)
            signed_count += 1

        if isinstance(file_list, list):
            file_list.clear()
        return True, f"Success: Signed {signed_count} files (CNG Credential Manager PIN).", False
    finally:
        if cert_ctx and attached_key:
            crypt32.CertSetCertificateContextProperty(cert_ctx, CERT_NCRYPT_KEY_HANDLE_PROP_ID, 0, None)
        if hkey.value and caller_free.value:
            ncrypt.NCryptFreeObject(hkey)
        if cert_ctx:
            crypt32.CertFreeCertificateContext(cert_ctx)
        crypt32.CertCloseStore(store, 0)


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

    saved_pin = get_saved_token_pin(certificate_sha1)
    if saved_pin is not None:
        ok, message, retryable = sign_files_with_cng_pin(valid_files, certificate_sha1, timestamp_url, saved_pin)
        if not ok and isinstance(file_list, list):
            file_list[:] = valid_files
        return ok, message, retryable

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
        subprocess.run(cmd, capture_output=True, text=True, check=True)
        return True, f"Success: Signed {len(valid_files)} files.", False
    except subprocess.CalledProcessError as e:
        output = "\n".join(x.strip() for x in (e.stdout, e.stderr) if x and x.strip())
        if not output:
            output = str(e)
        return False, f"Failed during signing. Error: {output}", is_timestamp_failure(output)


def sign_with_retries(signtool, file_list, certificate_sha1, timestamp_urls, retries_per_timestamp):
    pending_files = list(file_list)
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
            success, message, retryable = __sign_single_file(signtool, pending_files, certificate_sha1, timestamp_url)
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
    if get_saved_token_pin(certificate_sha1) is not None:
        print("Using saved token PIN from Windows Credential Manager (CNG, no dialog).")
    else:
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
    parser.add_argument("--set-pin", action="store_true", help="Save the hardware token PIN into Windows Credential Manager")
    parser.add_argument("--clear-pin", action="store_true", help="Remove the saved hardware token PIN from Windows Credential Manager")
    parser.add_argument("files", nargs="*", help="binaries to sign")
    args = parser.parse_args(argv)
    if args.set_pin:
        cert = require_sign_certificate()
        pin = getpass.getpass(f"Enter token PIN for certificate {cert}: ")
        save_token_pin(cert, pin)
        print(f"Saved token PIN in Windows Credential Manager (service={KEYRING_SERVICE_NAME}, cert={cert}).")
        return
    if args.clear_pin:
        cert = require_sign_certificate()
        delete_token_pin(cert)
        print(f"Cleared saved token PIN for certificate {cert}.")
        return
    if not args.files:
        parser.error("the following arguments are required: files")
    batch_sign_files(args.files)


if __name__ == "__main__":
    main()
