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


def client_identity(exe):
    # PID может быть переиспользован. Сверяем также путь и время создания.
    command = r"""
    $ErrorActionPreference = 'Stop'
    $clients = @(
        foreach ($p in [System.Diagnostics.Process]::GetProcessesByName('netgram')) {
            try {
                $created = $p.StartTime.ToFileTimeUtc()
                $path = $p.MainModule.FileName
                if ($p.HasExited) { continue }
                if (!$path) { throw 'Cannot determine executable path' }
                if ($path -eq $env:NETGRAM_TEST_EXE) {
                    @{ id = $p.Id; created = $created }
                }
            } catch {
                if (!$p.HasExited) { throw }
            } finally {
                $p.Dispose()
            }
        }
    )
    ConvertTo-Json -InputObject $clients -Compress
    """
    result = subprocess.run(
        ["pwsh", "-NoProfile", "-NonInteractive", "-Command", command],
        env={**os.environ, "NETGRAM_TEST_EXE": str(exe)},
        capture_output=True, timeout=15, creationflags=subprocess.CREATE_NO_WINDOW,
    )
    if result.returncode:
        raise RuntimeError(f"Process lookup failed for {exe}: pwsh returned {result.returncode}")
    try:
        clients = json.loads(result.stdout)
    except ValueError as error:
        raise RuntimeError(f"Invalid process lookup response for {exe}") from error
    if not isinstance(clients, list) or len(clients) > 1:
        raise RuntimeError(f"Ambiguous process lookup for {exe}: {clients!r}")
    if not clients:
        return None
    client = clients[0]
    if not isinstance(client, dict) or not all(
        type(client.get(key)) is int and client[key] > 0 for key in ("id", "created")
    ):
        raise RuntimeError(f"Invalid process identity for {exe}: {client!r}")
    return client["id"], client["created"]


def quit_restarted_client(exe, profile, identity):
    # Пока основной процесс не открыл сокет, --quit может вернуть 0 без доставки.
    until = time.monotonic() + 45
    attempts = 0
    while True:
        current = client_identity(exe)
        if current is None and attempts:
            return
        if current != identity:
            raise RuntimeError(f"Restarted client {identity} disappeared or changed to {current}")
        remaining = until - time.monotonic()
        if remaining <= 0:
            raise RuntimeError(f"Client {identity} still running after {attempts} quit requests: {exe}")
        run(exe, "--workdir", profile, "--quit", timeout=min(remaining, 30))
        attempts += 1
        time.sleep(2)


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
        if not ready.exists() and not (stage / "temp").exists():
            identity = client_identity(exe)
            if identity is not None:
                break
        time.sleep(1)
    else:
        raise RuntimeError(f"Restart missing for {location.name}, package remains: {ready.exists()}")
    assert digest(exe) == expected[Path("netgram.exe")]
    assert "netgram " + version + " Stable" in run(exe, "--version")
    quit_restarted_client(exe, profile, identity)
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
