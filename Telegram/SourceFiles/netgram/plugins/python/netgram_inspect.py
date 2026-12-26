"""Read-only plugin inspection. Run in isolated mode with bytes on stdin."""
import hashlib
import json
from pathlib import Path, PurePosixPath
import re
import sys
import tempfile
from urllib.parse import parse_qsl, urlsplit
import zipfile

LIMIT = 16 * 1024 * 1024
SDK = Path(__file__).resolve().parent
if __name__ == "__main__":
    if not sys.flags.isolated or not sys.flags.no_site:
        raise SystemExit(2)
    sys.path.extend((str(SDK), str(Path(sys.base_prefix) / "Lib" / "site-packages")))


def collection(data):
    if len(data) > 256 * 1024:
        raise ValueError("collection size")
    obj = json.loads(data.decode("utf-8-sig"))
    if not isinstance(obj, dict) or obj.get("format") not in (None, "kpm_collection_v2", "kpm_collection_v1"):
        raise ValueError("collection format")
    items = obj.get("plugins") or obj.get("links")
    if not isinstance(items, list) or not 1 <= len(items) <= 500:
        raise ValueError("collection length")
    ids = {}
    for value in items:
        if isinstance(value, dict):
            value = value.get("id") or value.get("plugin_id")
        if not isinstance(value, str):
            raise ValueError("invalid entry")
        value = value.strip()
        if value.startswith("tg://"):
            url = urlsplit(value)
            query = parse_qsl(url.query, strict_parsing=True, max_num_fields=1)
            if (url.netloc != "kpm_install" or url.path or url.fragment
                    or len(query) != 1 or query[0][0] != "plugin"):
                raise ValueError("invalid link")
            value = query[0][1]
        if not re.fullmatch(r"[a-zA-Z][a-zA-Z0-9_-]{1,31}", value):
            raise ValueError("invalid id")
        if value != "kangel_plugins_manager":
            ids[value] = True
    if not ids:
        raise ValueError("empty")
    return {"collection": list(ids)}


def validate_archive(path):
    names, total = set(), 0
    with zipfile.ZipFile(path) as archive:
        if not 1 <= len(archive.infolist()) <= 1024:
            raise ValueError("entry count")
        for entry in archive.infolist():
            name = entry.filename.replace("\\", "/").rstrip("/")
            key = name.casefold()
            total += entry.file_size
            if (not name or name.startswith("/") or ":" in name or ".." in PurePosixPath(name).parts
                    or key in names or entry.flag_bits & 1 or entry.file_size > LIMIT
                    or total > LIMIT * 2 or (entry.external_attr >> 16) & 0o170000 == 0o120000):
                raise ValueError("archive limits")
            names.add(key)
        if archive.testzip() is not None:
            raise ValueError("archive CRC")


def compatible(requirement, current):
    if not requirement:
        return True
    from packaging.specifiers import InvalidSpecifier, SpecifierSet
    from packaging.version import InvalidVersion
    value = str(requirement).strip()
    if value.startswith("v"):
        value = value[1:]
    if value and value[0].isdigit():
        value = ">=" + value
    try:
        return bool(value) and SpecifierSet(value).contains(current, prereleases=True)
    except (InvalidSpecifier, InvalidVersion, TypeError):
        return False


def compatibility(meta, app_version):
    import _sdk_version
    score, issues = 100, []
    platforms = set(re.split(r"[\s,;/|]+", str(meta.get("desktop_os") or "").lower())) - {""}
    if platforms and platforms.isdisjoint({"*", "all", "any", "win", "win64", "win32", "windows"}):
        issues.append("platform")
        score -= 60
    if not compatible(meta.get("sdk_version"), _sdk_version.__version__):
        issues.append("sdk")
        score -= 35
    if not compatible(meta.get("app_version"), app_version):
        issues.append("app")
        score -= 25
    if not meta.get("desktop"):
        issues.append("mobile")
        score -= 20
    if meta.get("requirements") or meta.get("requires"):
        issues.append("deps")
        score -= 10
    return {"score": max(0, score), "issues": issues}


def inspect(data, op, extension, version):
    if not data or len(data) > LIMIT:
        raise ValueError("size")
    if extension == ".kpm" and op == "metadata":
        return collection(data)
    if extension not in {".plugin", ".elyx", ".eaf", ".py"} or op not in {"metadata", "scan"}:
        raise ValueError("unsupported")
    import capability_scan
    import exd_elyx
    import metadata_parser
    with tempfile.TemporaryDirectory(prefix="netgram-guard-") as directory:
        path = str(Path(directory, "input" + extension))
        Path(path).write_bytes(data)
        archived = exd_elyx.is_elyx(path)
        if archived:
            validate_archive(path)
        elif zipfile.is_zipfile(path):
            raise ValueError("archive extension")
        if op == "scan":
            import plugin_guard
            result = plugin_guard.scan(path)
        else:
            result = exd_elyx.read_meta(path) if archived else metadata_parser.read_metadata(path)
            result.pop("elyx", None)
            result["capabilities"] = capability_scan.scan(path)
            result["compatibility"] = compatibility(result, version)
    result["sha256"] = hashlib.sha256(data).hexdigest()
    return result


if __name__ == "__main__":
    try:
        result = inspect(sys.stdin.buffer.read(LIMIT + 1), *sys.argv[1:])
        output = json.dumps(result, ensure_ascii=True, allow_nan=False, separators=(",", ":")).encode("ascii")
        if len(output) > 8 * 1024 * 1024:
            raise ValueError("output size")
    except Exception:
        raise SystemExit(1)
    sys.stdout.buffer.write(output)
