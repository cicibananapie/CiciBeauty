# Windows hardware-token code signing

Install the official Yubico Smart Card Minidriver x64 and reconnect the token.
The current user's Personal certificate store must contain its valid code-signing
certificate with an associated private key.

The default certificate is BANANAPIE LIMITED's SSL.com certificate with SHA1
thumbprint `60ED7C41980761BC29FCFBADB185B7D2F411E5CF`. To select another certificate
for a build, set its public thumbprint in the build environment:

```powershell
$env:CICI_SIGN_CERT_SHA1 = '<40-digit certificate thumbprint>'
```

`CICI_SIGNTOOL_PATH` can select an explicit Windows SDK SignTool. Otherwise the
script searches PATH and installed Windows SDKs. Test a copy of a DLL/EXE before
running a release build:

```powershell
py -3 scripts/windows/codesign.py '<path to the test copy>'
```

To enable unattended official builds without the Windows smart-card PIN popup
(when the token's Touch Policy is `NEVER`), store the PIN in Windows Credential
Manager (DPAPI-encrypted, keyed by the certificate's SHA1 thumbprint):

```powershell
python scripts/windows/codesign.py --set-pin
```

When a saved PIN is present for the selected certificate thumbprint, signing
uses the native Windows CNG `NCRYPT_PIN_PROPERTY` + `mssign32!SignerSignEx2`
API (never GUI keystroke injection). Set `CICI_SIGN_INTERACTIVE=1` to force the
interactive Windows smart-card dialog, or run `codesign.py --clear-pin` to
remove the saved PIN. Legacy Credential Manager entries from older tokens are
never read. The PUK is for unblocking a PIN, not signing.

Certificate selection, validity, private-key association, and code-signing usage
are checked before signing. SHA1 selects the certificate; file and RFC3161
timestamp digests remain SHA256. SSL.com's timestamp service is tried first,
with the existing alternate services retained.

All verification uses `signtool verify /pa /all /tw`. A missing timestamp
produces warning exit code 2, which fails verification just like an error.
Existing signed files without timestamps are not skipped. Final payload DLLs
and EXEs are verified before archiving; the completed setup executable is signed
and verified separately after embedding its payload.

Only an identified timestamp-service failure is retried. PIN, cancellation,
private-key and unknown errors stop immediately; failed batches do not fall back
to signing individual files. Resolve the reported failure before explicitly
rerunning a build.

This helper affects official Windows signing only; development builds continue
to skip signing. It does not change macOS signing.
