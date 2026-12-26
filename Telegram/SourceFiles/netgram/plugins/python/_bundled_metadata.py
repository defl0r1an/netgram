"""Retire redundant package metadata left by the Windows overlay updater."""

import hashlib
import importlib
import os
from pathlib import Path
import stat
import sys


# Sorted relative paths and file hashes from the verified 7.5.3 Windows archive.
_PREVIOUS = "821755b8665e8cf94a57b34b5c602fc564cedb6605eca1db510a6939c5e03044"
_FILES = ("INSTALLER", "METADATA", "RECORD", "WHEEL", "licenses/LICENSE.md")


def _ordinary(path, folder=False):
    mode = path.lstat()
    kind = stat.S_ISDIR if folder else stat.S_ISREG
    return (kind(mode.st_mode)
            and not getattr(mode, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT)


def _fingerprint(folder):
    digest = hashlib.sha256()
    for name in _FILES:
        file = folder / name
        if not _ordinary(file) or file.stat().st_size > 16384:
            return None
        digest.update(name.encode("ascii") + b"\0" + hashlib.sha256(file.read_bytes()).digest())
    return digest.hexdigest()


def retire_previous():
    if os.name != "nt" or not sys.flags.isolated:
        return False
    root = Path(sys.base_prefix)
    if Path(__file__).parent != root / "netgram":
        return False
    site = root / "Lib" / "site-packages"
    old = site / "soupsieve-4.1.5.dist-info"
    current = site / "soupsieve-4.1.6.dist-info"
    backup = old.with_suffix(".dist-info.netgram-old")
    try:
        if not old.exists() or backup.exists():
            return False
        for path in (root, root / "Lib", site, current, old, old / "licenses"):
            if not _ordinary(path, folder=True):
                return False
        if (set(p.name for p in old.iterdir()) != {*_FILES[:4], "licenses"}
                or list((old / "licenses").iterdir()) != [old / _FILES[4]]
                or _fingerprint(old) != _PREVIOUS):
            return False
        meta = current / "METADATA"
        if not _ordinary(meta) or meta.stat().st_size > 16384:
            return False
        lines = meta.read_bytes().splitlines()
        if b"Name: soupsieve" not in lines or b"Version: 4.1.6" not in lines:
            return False
        # A same-directory rename preserves the original license and never
        # overwrites an existing backup on Windows.
        old.rename(backup)
        importlib.invalidate_caches()
        return True
    except OSError:
        return False
