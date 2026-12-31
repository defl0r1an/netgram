"""Проверка двух копий netgram на одноразовой виртуальной машине GitHub."""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def read_setup(folder):
    files = list(Path(folder).glob("netgram-*-win64-setup.exe"))
    assert len(files) == 1
    match = re.fullmatch(r"netgram-(\d+\.\d+\.\d+)-win64-setup\.exe", files[0].name)
    assert match
    return files[0].resolve(), match[1]


def registration():
    import winreg
    key = (r"Software\Microsoft\Windows\CurrentVersion\Uninstall"
           r"\{AB8971FC-807B-4A9C-B914-53D1B54461E8}_is1")
    with winreg.OpenKey(winreg.HKEY_CURRENT_USER, key) as entry:
        path = Path(winreg.QueryValueEx(entry, "InstallLocation")[0])
        return path.resolve(), winreg.QueryValueEx(entry, "DisplayVersion")[0]


def run(exe, *args, timeout=90):
    result = subprocess.run(
        [str(exe), *map(str, args)], cwd=exe.parent, capture_output=True,
        stdin=subprocess.DEVNULL, timeout=timeout, creationflags=subprocess.CREATE_NO_WINDOW,
    )
    if result.returncode:
        raise RuntimeError(f"{exe.name} returned {result.returncode}")
    return result.stdout.decode("utf-8", "replace")


def install(setup, location, version):
    assert not location.exists()
    run(setup, "/VERYSILENT", "/NORESTART", "/SUPPRESSMSGBOXES", "/NOICONS",
        "/TASKS=", "/DIR=" + str(location), timeout=150)
    assert registration() == (location.resolve(), version), registration()
    assert (location / "netgram.exe").is_file() and (location / "Updater.exe").is_file()
    print("PASS setup", version, location.name, flush=True)


def check_files(directory, expected):
    for relative, checksum in expected.items():
        path = directory / relative
        assert path.is_file() and digest(path) == checksum, str(relative)
    assert not any((directory / key).exists() for key in ("Packer.exe", "packer_private.h"))
    print("PASS files", directory.name, len(expected), flush=True)


def running(exe):
    # Учитываем только запущенную копию из текущего тестового каталога.
    command = ("Get-Process -Name netgram -ErrorAction SilentlyContinue "
               "| Where-Object { $_.Path -eq $env:NETGRAM_TEST_EXE } "
               "| Select-Object -ExpandProperty Id")
    result = subprocess.run(
        ["pwsh", "-NoProfile", "-NonInteractive", "-Command", command],
        env={**os.environ, "NETGRAM_TEST_EXE": str(exe)},
        capture_output=True, timeout=15, creationflags=subprocess.CREATE_NO_WINDOW,
    )
    return result.stdout.strip().isdigit()


def upgrade(location, package, profile, expected, version):
    assert not profile.exists()
    settings = profile / "tdata"
    settings.mkdir(parents=True)
    marker = settings / "netgram-test-marker"
    data = os.urandom(64)
    marker.write_bytes(data)
    stage = profile / "tupdates"
    stage.mkdir()
    ready = stage / "ready-package"
    shutil.copyfile(package, ready)
    exe = location / "netgram.exe"
    assert digest(exe) != expected[Path("netgram.exe")]
    # В 7.5.4 проверка готового пакета идёт до обработки -quit.
    # Клиент сам проверяет подпись, распаковывает файлы и запускает Updater.
    run(exe, "-workdir", profile, "-quit", timeout=150)
    until = time.monotonic() + 120
    while time.monotonic() < until:
        if not ready.exists() and not (stage / "temp").exists() and running(exe):
            break
        time.sleep(1)
    else:
        raise RuntimeError(f"Restart missing for {location.name}, package remains: {ready.exists()}")
    assert digest(exe) == expected[Path("netgram.exe")]
    assert "netgram " + version + " Stable" in run(exe, "--version")
    run(exe, "--workdir", profile, "--quit", timeout=45)
    until = time.monotonic() + 40
    while running(exe) and time.monotonic() < until:
        time.sleep(1)
    assert not running(exe)
    assert marker.read_bytes() == data
    check_files(location, expected)
    print("PASS signed package and restart", location.name, flush=True)


def main():
    if (not __debug__ or sys.platform != "win32" or os.getenv("GITHUB_ACTIONS") != "true"
            or os.getenv("RUNNER_ENVIRONMENT") != "github-hosted"
            or os.getenv("GITHUB_EVENT_NAME") != "workflow_dispatch"
            or os.getenv("GITHUB_REF") != "refs/heads/main"):
        raise SystemExit("Только для одноразового Windows runner на GitHub")
    if os.getenv("GH_TOKEN") or os.getenv("GITHUB_TOKEN"):
        raise SystemExit("Уберите токен из окружения теста")
    old_setup, old_version = read_setup("previous")
    new_setup, new_version = read_setup("packages")
    parts = tuple(map(int, new_version.split(".")))
    assert tuple(map(int, old_version.split("."))) < parts
    version_code = str(parts[0] * 1000000 + parts[1] * 1000 + parts[2])
    current = json.loads(Path("packages/current6").read_bytes())["win64"]["stable"]
    assert current == {"released": version_code, "link": "/tx64upd{version}"}
    package = Path("packages", "tx64upd" + version_code).resolve()
    assert package.is_file()
    candidate = Path("candidate")
    expected = {p.relative_to(candidate): digest(p) for p in candidate.rglob("*") if p.is_file()}
    assert Path("python/python311.dll") in expected and Path("Updater.exe") in expected
    assert not any(p.name.lower() in ("packer.exe", "packer_private.h")
                   or p.name.lower().endswith("_private.pem") for p in expected)
    base = Path(tempfile.mkdtemp(dir=os.environ["RUNNER_TEMP"], prefix="netgram-")).resolve()
    installed, portable, fresh = (base / name for name in ("installed", "portable", "fresh"))
    install(old_setup, installed, old_version)
    shutil.copytree(installed, portable, ignore=shutil.ignore_patterns("unins*"))
    upgrade(portable, package, base / "portable-data", expected, new_version)
    assert registration() == (installed, old_version), registration()
    print("PASS portable left installed version unchanged", old_version, flush=True)
    upgrade(installed, package, base / "installed-data", expected, new_version)
    assert registration() == (installed, new_version), registration()
    print("PASS installed version updated", new_version, flush=True)
    install(new_setup, fresh, new_version)
    check_files(fresh, expected)
    assert "netgram " + new_version + " Stable" in run(fresh / "netgram.exe", "--version")
    print("PASS clean install and both updates", old_version, new_version, flush=True)


if __name__ == "__main__":
    main()
