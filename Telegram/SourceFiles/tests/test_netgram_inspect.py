"""Run the same isolated interpreter and input protocol as the Windows client."""
import hashlib
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import zipfile


WORKER = Path(__file__).resolve().parents[1] / "netgram/plugins/python/netgram_inspect.py"


class InspectionTests(unittest.TestCase):
    @staticmethod
    def archive(meta):
        stream = io.BytesIO()
        with zipfile.ZipFile(stream, "w") as archive:
            archive.writestr("refmap.json", '{"main":"main.py","metainfo":"meta.json"}')
            archive.writestr("meta.json", json.dumps(meta))
            archive.writestr("main.py", "raise RuntimeError('not executed')")
        return stream.getvalue()

    def worker(self, data, ext=".plugin", op="metadata", *, reject=False):
        with tempfile.TemporaryDirectory() as work:
            env = {k: os.environ[k] for k in ("SystemRoot", "WINDIR", "SystemDrive") if k in os.environ}
            env.update(TEMP=work, TMP=work, TMPDIR=work, PYTHONPATH=work)
            Path(work, "metadata_parser.py").write_text("raise RuntimeError('untrusted path')\n")
            result = subprocess.run([sys.executable, "-I", "-B", "-S", str(WORKER), op, ext, "7.5.4"],
                                    cwd=work, env=env, input=data, capture_output=True, timeout=20)
            self.assertEqual(result.stderr, b"")
            self.assertFalse(list(Path(work).glob("netgram-guard-*")))
            if reject:
                self.assertNotEqual(result.returncode, 0)
                self.assertEqual(result.stdout, b"")
                return
            self.assertEqual(result.returncode, 0)
            output = json.loads(result.stdout)
            if ext != ".kpm":
                self.assertEqual(output["sha256"], hashlib.sha256(data).hexdigest())
            return output

    def test_collection_format_and_legacy_links(self):
        for obj in [
            {"format": "kpm_collection_v2", "plugins": ["tg://kpm_install?plugin=test_1", "test_1",
                                                       {"plugin_id": "test_2"}, "kangel_plugins_manager"]},
            {"links": [{"id": "test_1"}, "test_2"]},
        ]:
            self.assertEqual(self.worker(json.dumps(obj).encode(), ".kpm"), {"collection": ["test_1", "test_2"]})

    def test_non_catalog_urls_and_invalid_names_rejected(self):
        for value in ("https://example.org/a.plugin", "../test_1", "tg://kpm_install?plugin=test_1&more=a",
                      "tg://another?plugin=test_1", "tg://kpm_install?plugin=%2Ffile", None):
            self.worker(json.dumps({"plugins": [value]}).encode(), ".kpm", reject=True)

    def test_no_execution_or_import_from_cwd(self):
        with tempfile.TemporaryDirectory() as tmp:
            marker = Path(tmp, "unexpected")
            source = f'__id__ = "test_one"\n__desktop__ = True\nopen({str(marker)!r}, "w").close()\n'.encode()
            self.assertEqual(self.worker(source)["compatibility"]["score"], 100)
            self.assertIn("findings", self.worker(source, op="scan"))
            self.assertFalse(marker.exists())

    def test_incompatible_versions_are_explained(self):
        result = self.worker(b'__id__="test_id"\n__app_version__=">=99"\n__sdk_version__=">100"\n'
                             b'__desktop_os__="macos"\n__requirements__=["other"]\n')
        self.assertCountEqual(result["compatibility"]["issues"], ["platform", "app", "sdk", "mobile", "deps"])
        self.assertEqual(result["compatibility"]["score"], 0)

    def test_archive_and_text_declarations_match(self):
        fields = {
            "id": "test_metadata", "desktop": True, "desktop_os": "macos",
            "permissions": ["messages.read", "files.events", "messages.read", "messages.outgoing"],
            "min_version": "7.4", "sdk_version": ">=1.5", "beta": True,
            "requirements": "first>=2,<4, second", "ported_from": "old_name",
        }
        wrapped = {f"__{name}__": value for name, value in fields.items()}
        text = "".join(f"{key} = {value!r}\n" for key, value in wrapped.items()).encode()
        for ext, raw in ((".plugin", text), (".py", text),
                         (".elyx", self.archive(fields)), (".eaf", self.archive(wrapped))):
            with self.subTest(ext=ext):
                result = self.worker(raw, ext)
                self.assertEqual(result["compatibility"], {"score": 30, "issues": ["platform", "deps"]})
                self.assertEqual(result["desktop_os"], "macos")
                self.assertTrue(result["permissions_declared"])
                self.assertEqual(result["permissions"], ["messages.read", "files.events", "messages.outgoing"])
                self.assertEqual(result["requirements"], ["first>=2,<4", "second"])
                self.assertEqual(result["app_version"], ">=7.4")
                self.assertEqual(result["sdk_version"], ">=1.5")
                self.assertEqual(result["ported_from"], "old_name")
                self.assertTrue(result["beta"])

    def test_archive_permissions_and_host_list(self):
        fields = {"id": "test_os", "desktop": True, "desktop_os": ["linux", "Windows"]}
        result = self.worker(self.archive(fields), ".eaf")
        self.assertEqual(result["compatibility"], {"score": 100, "issues": []})
        self.assertFalse(result["permissions_declared"])
        self.assertEqual(result["permissions"], [])
        fields.update(permissions=["messages.read", "not.a.permission"], requires={"other_plugin": "1.0"})
        result = self.worker(self.archive(fields), ".elyx")
        self.assertTrue(result["permissions_declared"])
        self.assertEqual(result["permissions"], [])
        self.assertEqual(result["compatibility"], {"score": 90, "issues": ["deps"]})

    def test_archive_and_path_limits(self):
        for unsafe in (False, True):
            stream = io.BytesIO()
            with zipfile.ZipFile(stream, "w") as archive:
                archive.writestr("refmap.json", '{"main":"main.py","metainfo":"meta.json"}')
                archive.writestr("meta.json", '{"id":"elyx_test","name":"Archive"}')
                archive.writestr("main.py", "raise RuntimeError('not executed')")
                if unsafe:
                    archive.writestr("../outside", "bad")
            result = self.worker(stream.getvalue(), ".elyx", reject=unsafe)
            if not unsafe:
                self.assertEqual(result["id"], "elyx_test")

    def test_invalid_input_returns_no_report(self):
        self.worker(b"{}", ".kpm", reject=True)
        self.worker(b"x" * (256 * 1024 + 1), ".kpm", reject=True)
        self.worker(b'__id__ = "../escape"', reject=True)
        self.worker(b'__id__ = "test_1"', ".dll", reject=True)


if __name__ == "__main__":
    unittest.main()
