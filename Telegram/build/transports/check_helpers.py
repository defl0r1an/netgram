"""Offline Windows helper smoke tests and bundled third-party notices."""
import json
from pathlib import Path
import socket
import subprocess
import time
import zipfile


def read_exact(connection, count):
    data = bytearray()
    while len(data) < count:
        part = connection.recv(count - len(data))
        if not part:
            raise RuntimeError("Unexpected EOF")
        data.extend(part)
    return bytes(data)


def check_helpers():
    for name, args in (("naive", ["--netgram-stdin"]), ("warp", [])):
        result = subprocess.run([Path("helpers", name + ".exe").resolve(), *args],
                                input=b"{}", timeout=15, capture_output=True)
        if result.returncode == 0:
            raise RuntimeError(f"{name} accepted an empty request")
    with socket.socket() as reserve:
        reserve.bind(("127.0.0.1", 0))
        port = reserve.getsockname()[1]
    config = {"listen": f"socks://test-user:test-password@127.0.0.1:{port}",
              "proxy": "https://127.0.0.1:1"}
    process = subprocess.Popen([Path("helpers/naive.exe").resolve(), "--netgram-stdin"],
                               stdin=subprocess.PIPE)
    try:
        process.stdin.write(json.dumps(config).encode())
        process.stdin.close()
        deadline = time.monotonic() + 15
        while True:
            try:
                connection = socket.create_connection(("127.0.0.1", port), timeout=1)
                break
            except OSError:
                if process.poll() is not None or time.monotonic() > deadline:
                    raise
                time.sleep(0.1)
        with connection:
            connection.sendall(bytes.fromhex("05 01 02"))
            assert read_exact(connection, 2) == bytes.fromhex("05 02")
            connection.sendall(b"\x01\x09test-user\x0dtest-password")
            assert read_exact(connection, 2) == b"\x01\x00"
    finally:
        process.kill()
        process.wait(timeout=10)


def collect_notices():
    roots = {"naiveproxy": Path("naiveproxy"), "usque": Path("usque")}
    for line in Path("go-modules.txt").read_text().splitlines():
        if line.strip():
            module, directory = line.split("|", 1)
            root = Path(directory).resolve()
            if root != roots["usque"].resolve():
                roots["go/" + module] = root
    with zipfile.ZipFile("helpers/third-party-notices.zip", "w", zipfile.ZIP_DEFLATED) as archive:
        goroot = Path(subprocess.check_output(["go", "env", "GOROOT"], text=True).strip())
        archive.write(goroot / "LICENSE", "go-runtime/LICENSE")
        for name, root in roots.items():
            for path in root.rglob("*"):
                filename = path.name.upper()
                if path.is_file() and filename.startswith(("LICENSE", "LICENCE", "COPYING", "NOTICE", "COPYRIGHT")):
                    archive.write(path, name + "/" + path.relative_to(root).as_posix())


if __name__ == "__main__":
    check_helpers()
    collect_notices()
