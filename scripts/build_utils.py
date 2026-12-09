# SPDX-FileCopyrightText: BANANAPIE LIMITED
# SPDX-License-Identifier: MIT
# See LICENSES/MIT.txt for the full license text.

"""Shared build primitives for the public plugin and private runtime tools."""
from __future__ import annotations

from contextlib import contextmanager
import ctypes
import hashlib
import os
from pathlib import Path
import shutil
import stat
import string
import subprocess
import sys
import tempfile
import uuid
from typing import Iterator


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with Path(path).open("rb") as source:
        for block in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def remove_readonly(func, path, _error) -> None:
    os.chmod(path, stat.S_IREAD | stat.S_IWRITE)
    func(path)


def remove_tree(path: Path) -> None:
    path = Path(path)
    if path.exists():
        shutil.rmtree(path, onerror=remove_readonly)


@contextmanager
def temporary_staging_directory(*, prefix: str, dir: Path) -> Iterator[Path]:
    """Preserve inherited Windows ACLs when staging becomes persistent output."""
    if sys.platform != "win32":
        with tempfile.TemporaryDirectory(prefix=prefix, dir=dir) as directory:
            yield Path(directory)
        return
    # Python 3.13+ TemporaryDirectory ACLs would survive promotion into outputs.
    for _ in range(100):
        directory = Path(dir) / (prefix + uuid.uuid4().hex)
        try:
            directory.mkdir()
        except FileExistsError:
            continue
        break
    else:
        raise FileExistsError(f"Could not create a staging directory in {dir}")
    try:
        yield directory
    finally:
        remove_tree(directory)


def windows_fixed_drives() -> list[Path]:
    get_drive_type = ctypes.windll.kernel32.GetDriveTypeW
    get_drive_type.argtypes = [ctypes.c_wchar_p]
    get_drive_type.restype = ctypes.c_uint
    return [Path(f"{letter}:/") for letter in string.ascii_uppercase
            if get_drive_type(f"{letter}:\\") == 3]


def windows_symbol_storage_root(drives=None) -> Path:
    candidates = []
    for drive in windows_fixed_drives() if drives is None else drives:
        try:
            candidates.append((shutil.disk_usage(drive).free, drive))
        except OSError:
            continue
    for _, drive in sorted(candidates, key=lambda item: item[0], reverse=True):
        root = drive / "CiciSymbols"
        try:
            root.mkdir(exist_ok=True)
            with tempfile.TemporaryFile(dir=root) as probe:
                probe.write(b"\0")
                probe.flush()
        except OSError:
            continue
        return root
    raise OSError("No writable fixed drive is available for CiciSymbols. "
                  "Set CICI_SYMBOL_ROOT to a writable symbol storage directory.")


def git_value(repo: Path, *arguments: str) -> str:
    return subprocess.run(["git", "-C", str(repo), *arguments], check=True,
                          capture_output=True, text=True).stdout.strip()


def require_git_tag(repo: Path, tag: str, label: str, *, git=git_value) -> None:
    head = git(repo, "rev-parse", "HEAD")
    try:
        tagged = git(repo, "rev-parse", f"refs/tags/{tag}^{{commit}}")
    except subprocess.CalledProcessError as error:
        raise ValueError(f"{label} tag {tag!r} does not exist") from error
    if head != tagged:
        raise ValueError(f"{label} HEAD {head} does not match required tag {tag!r} ({tagged})")


def require_clean_worktree(repo: Path, label: str, *, git=git_value) -> None:
    status = git(repo, "status", "--porcelain", "--untracked-files=all")
    if status:
        lines = status.splitlines()
        sample = "\n".join(f"  {line}" for line in lines[:20])
        if len(lines) > 20:
            sample += "\n  ..."
        raise ValueError(f"{label} worktree is not clean:\n{sample}")
