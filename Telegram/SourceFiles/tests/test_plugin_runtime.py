"""Exercise the plugin host with temporary plugins and a fake native boundary."""
import json
from pathlib import Path
import sys
import tempfile
import types
import unittest
from unittest import mock
import zipfile

RUNTIME = Path(__file__).resolve().parents[1] / 'netgram/plugins/python'
sys.dont_write_bytecode = True
sys.path.insert(0, str(RUNTIME))
native = types.ModuleType('_extera')
native.log = lambda *args: None
native.settings_changed = lambda *args: None
native.get_selected_account = lambda: 0
native.self_id = lambda: 123
native.current_peer = lambda: 123
native.scope_allowed = lambda key: key == "outgoing_filter"
sys.modules['_extera'] = native
import extera_host as host

PLUGIN = '''
__id__ = "test_echo"
__name__ = "Temporary test plugin"
__version__ = "1.0"
from base_plugin import BasePlugin, HookResult, HookStrategy, MenuItemData

class Echo(BasePlugin):
    def on_plugin_load(self):
        self.add_on_send_message_hook()
        self.add_menu_item(MenuItemData("MESSAGE_CONTEXT_MENU", "Test action", lambda context: None))
    def on_send_message_hook(self, account, params):
        if params.message == "cancel":
            return HookResult(HookStrategy.CANCEL)
        params.message = params.message.upper()
        return HookResult(HookStrategy.MODIFY, params=params)
'''

class BundledMetadataTests(unittest.TestCase):
    def setUp(self):
        import _bundled_metadata as migration
        self.module = migration
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        package = root / "netgram"
        package.mkdir()
        site = root / "Lib" / "site-packages"
        self.old = site / "soupsieve-4.1.5.dist-info"
        self.saved = self.old.with_suffix(".dist-info.netgram-old")
        self.current = site / "soupsieve-4.1.6.dist-info"
        (self.old / "licenses").mkdir(parents=True)
        for name in migration._FILES:
            (self.old / name).write_bytes(name.encode())
        self.current.mkdir()
        (self.current / "METADATA").write_bytes(b"Name: soupsieve\nVersion: 4.1.6\n")
        self.enterContext(mock.patch.object(migration, "__file__", str(package / "_bundled_metadata.py")))
        fake_sys = types.SimpleNamespace(base_prefix=str(root), flags=types.SimpleNamespace(isolated=True))
        self.enterContext(mock.patch.object(migration, "sys", fake_sys))
        self.enterContext(mock.patch.object(migration, "os", types.SimpleNamespace(name="nt")))
        self.enterContext(mock.patch.object(migration, "_PREVIOUS", migration._fingerprint(self.old)))

    def test_move_preserves_files_and_is_one_time(self):
        self.assertTrue(self.module.retire_previous())
        self.assertFalse(self.module.retire_previous())
        self.assertFalse(self.old.exists())
        self.assertTrue((self.current / "METADATA").is_file())
        for name in self.module._FILES:
            self.assertEqual((self.saved / name).read_bytes(), name.encode())

    def test_changed_files_and_unrelated_paths_untouched(self):
        extra = self.old / "custom.txt"
        extra.write_text("user", encoding="utf-8")
        self.assertFalse(self.module.retire_previous())
        extra.unlink()
        (self.old / "INSTALLER").write_bytes(b"manual")
        self.assertFalse(self.module.retire_previous())
        self.assertEqual((self.old / "INSTALLER").read_bytes(), b"manual")
        self.assertFalse(self.saved.exists())

    def test_requires_embedded_runtime_and_successor(self):
        with mock.patch.object(self.module.sys.flags, "isolated", False):
            self.assertFalse(self.module.retire_previous())
        with mock.patch.object(self.module, "__file__", "outside.py"):
            self.assertFalse(self.module.retire_previous())
        (self.current / "METADATA").write_bytes(b"Name: unrelated\nVersion: 4.1.6\n")
        self.assertFalse(self.module.retire_previous())
        (self.current / "METADATA").unlink()
        self.assertFalse(self.module.retire_previous())
        self.assertTrue(self.old.is_dir())

    def test_existing_backup_never_overwritten(self):
        self.saved.mkdir()
        self.assertFalse(self.module.retire_previous())
        self.assertTrue(self.old.is_dir())
        self.assertFalse(list(self.saved.iterdir()))


class RuntimeTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        # These tests mock the native boundary. The production C++ audit hook
        # and the separate sandbox tests exercise access control instead.
        self.call('init', plugins=str(self.root/'plugins'), settings=str(self.root/'settings'),
                  safe_mode=False, unknown_sources=True, sandbox_off=True)
        self.path = self.root/'input.plugin'
        self.path.write_text(PLUGIN, encoding='utf-8')

    def tearDown(self):
        self.call('shutdown')
        host._records.clear()
        host._trusted_cache = None
        self.tmp.cleanup()

    def call(self, method, **args):
        response = json.loads(host.dispatch(method, json.dumps(args)))
        self.assertTrue(response['ok'], response)
        return response.get('result')

    def test_install_modify_cancel_and_disable(self):
        self.call('install', path=str(self.path))
        self.assertEqual(self.call('send_hook', peer=123, text='hello')['text'], 'HELLO')
        self.assertEqual(self.call('send_hook', peer=123, text='cancel')['strategy'], 'cancel')
        self.assertFalse(self.call("menu_list", type="message_context_menu"))
        with mock.patch.object(native, "scope_allowed", side_effect=lambda key: key == "history_read"):
            self.assertTrue(self.call("menu_list", type="message_context_menu"))
        self.assertFalse(self.call("menu_list", type="message_context_menu"))
        self.call('set_enabled', id='test_echo', enabled=False)
        self.assertEqual(self.call('send_hook', peer=123, text='hello')['strategy'], 'default')

    def test_bom_plugin_installs_and_update_keeps_it_disabled(self):
        self.path.write_text(PLUGIN, encoding='utf-8-sig')
        self.call('install', path=str(self.path))
        self.assertEqual(self.call('send_hook', peer=123, text='hello')['text'], 'HELLO')
        self.call('set_enabled', id='test_echo', enabled=False)
        self.path.write_text(PLUGIN.replace('"1.0"', '"2.0"'), encoding='utf-8-sig')
        info = self.call('install', path=str(self.path))
        self.assertEqual(info['version'], '2.0')
        self.assertFalse(info['enabled'])
        self.assertEqual(self.call('send_hook', peer=123, text='hello')['strategy'], 'default')

    def test_install_failure_keeps_running_plugin_and_file(self):
        self.call('install', path=str(self.path))
        target = self.root/'plugins'/'test_echo.plugin'
        original = target.read_bytes()
        self.path.write_text(PLUGIN.replace('"1.0"', '"2.0"'), encoding='utf-8')
        with mock.patch.object(host.os, 'replace', side_effect=OSError('test write failure')):
            response = json.loads(host.dispatch('install', json.dumps({'path': str(self.path)})))
        self.assertFalse(response['ok'])
        self.assertEqual(target.read_bytes(), original)
        self.assertFalse(list(target.parent.glob('*.tmp')))
        self.assertEqual(self.call('send_hook', peer=123, text='hello')['text'], 'HELLO')

    def test_install_bound_to_inspected_bytes_and_id(self):
        digest = host.file_sha256(str(self.path))
        with self.subTest("unexpected id"):
            response = json.loads(host.dispatch("install", json.dumps({
                "path": str(self.path), "expected_id": "unrelated", "expected_sha256": digest})))
            self.assertFalse(response["ok"])
        self.path.write_text(PLUGIN + "\n# change", encoding="utf-8")
        response = json.loads(host.dispatch("install", json.dumps({
            "path": str(self.path), "expected_id": "test_echo", "expected_sha256": digest})))
        self.assertFalse(response["ok"])
        self.assertFalse(list((self.root / "plugins").glob("*")))
        self.assertNotIn("test_echo", host._records)

    def test_consent_is_bound_to_installed_file_without_global_switch(self):
        self.call("unknown_sources", enabled=False)
        self.call("safe_mode", enabled=True)
        digest = host.file_sha256(self.path)
        args = dict(path=str(self.path), consent_for_file=True,
                    expected_id="test_echo", expected_sha256=digest)
        rejected = json.loads(host.dispatch("install", json.dumps(dict(args, expected_id="other"))))
        self.assertFalse(rejected["ok"])
        self.assertFalse(self.call("is_trusted", hash=digest))
        info = self.call("install", **args)
        self.assertTrue(info["trusted"])
        self.assertFalse(host._unknown_allowed)
        self.assertFalse(info["loaded"])
        self.path.write_text(PLUGIN + "\n# new version", encoding="utf-8")
        self.assertFalse(self.call("is_trusted", path=str(self.path)))
        self.assertFalse(json.loads(host.dispatch("install", json.dumps(args)))["ok"])
        self.assertFalse(self.call("is_trusted", hash=host.file_sha256(self.path)))
        self.assertFalse(host._unknown_allowed)

    def test_activation_rechecks_content_even_if_file_stats_are_unchanged(self):
        import os
        self.call("unknown_sources", enabled=False)
        self.call("safe_mode", enabled=True)
        digest = host.file_sha256(self.path)
        result = self.call("install", path=str(self.path), consent_for_file=True,
                           expected_id="test_echo", expected_sha256=digest)
        path = Path(result["path"])
        self.assertTrue(host.is_trusted_file(str(path)))
        original = path.stat()
        path.write_bytes(path.read_bytes().replace(b"Temporary", b"Different"))
        os.utime(path, ns=(original.st_atime_ns, original.st_mtime_ns))
        self.assertEqual(path.stat().st_size, original.st_size)
        self.assertEqual(path.stat().st_mtime_ns, original.st_mtime_ns)
        self.call("safe_mode", enabled=False)
        self.assertIsNone(host._records["test_echo"].instance)
        self.assertFalse(self.call("is_trusted", path=str(path)))
        with self.assertRaises(PermissionError):
            host._InstalledSource("test_echo", str(path)).get_code("test_echo")

    def test_archive_uses_the_same_bytes_as_approval(self):
        import exd_elyx
        archive = self.root / "approved.elyx"
        with zipfile.ZipFile(archive, "w") as stream:
            stream.writestr("asset.txt", b"original")
        digest = host.file_sha256(archive)
        self.call("unknown_sources", enabled=False)
        with self.assertRaises(PermissionError):
            exd_elyx.extract(str(archive), "test_original", check_bytes=host._check_installed_bytes)
        def confirm(data):
            with zipfile.ZipFile(archive, "w") as stream:
                stream.writestr("asset.txt", b"different")
            self.assertEqual(host._check_installed_bytes(data), digest)
            return digest
        self.call("trust", hash=digest)
        directory = exd_elyx.extract(str(archive), "test_original", check_bytes=confirm)
        self.assertEqual((Path(directory) / "asset.txt").read_bytes(), b"original")

    def test_desktop_filter_needs_permission_and_honors_revocation(self):
        self.call("install", path=str(self.path))
        plugin = host._records["test_echo"].instance
        calls = []
        def change(text, context):
            calls.append(context["field"])
            return "visible"
        plugin.add_display_filter("dialog_preview", change)
        plugin.add_display_filter("media", lambda kind, context: kind != "photo")
        granted = set()
        with mock.patch.object(native, "scope_allowed", side_effect=lambda k: k in granted, create=True):
            def render(kind, text):
                return self.call("ui_hook", kind=kind, text=text, dialog_id=1)
            self.assertIsNone(render("dialog_preview", "text"))
            granted.add("ui_filter")
            self.assertIsNone(render("dialog_preview", "text"))
            self.assertEqual(calls, [])
            granted.add("history_read")
            self.assertEqual(render("dialog_preview", "text"), "visible")
            self.assertIsNone(render("media", "photo"))
            granted.add("media_filter")
            self.assertEqual(render("media", "photo"), "hide")
            self.assertIsNone(render("media", "webpage"))
            granted.clear()
            self.assertIsNone(render("dialog_preview", "text"))
            self.assertIsNone(render("media", "photo"))
            self.assertEqual(calls, ["dialog_preview"])
            plugin.remove_display_filter("dialog_preview")
            with self.assertRaises(ValueError):
                plugin.add_display_filter("unsupported_field", change)

    def test_desktop_api_never_infers_permission_from_other_scopes(self):
        import netgram_api as api
        granted = {"player_read", "compose_read"}
        with mock.patch.object(native, "scope_allowed", side_effect=lambda k: k in granted, create=True), \
                mock.patch.object(native, "compose_get", return_value="draft", create=True), \
                mock.patch.object(native, "player_state", return_value='{"title":"t"}', create=True), \
                mock.patch.object(native, "player_action", create=True) as action, \
                mock.patch.object(native, "compose_set", create=True) as write:
            self.assertEqual(api.draft(), "draft")
            self.assertEqual(api.player(), {"title": "t"})
            self.assertEqual(api.folders(), [])
            self.assertFalse(api.set_draft("new"))
            self.assertFalse(api.playback("next"))
            action.assert_not_called()
            write.assert_not_called()
            granted.clear()
            granted.update(["compose_write", "player_control"])
            self.assertIsNone(api.draft())
            self.assertEqual(api.player(), {})
            self.assertTrue(api.set_draft("new", append=True))
            self.assertTrue(api.playback("seek", 0.4))
            write.assert_called_once_with("new", 1)
            action.assert_called_once_with("seek", 0.4)
            with self.assertRaises(ValueError):
                api.playback("seek", float("inf"))

    def test_legacy_message_and_player_hooks_follow_permissions(self):
        import exd_xposed
        self.call("install", path=str(self.path))
        plugin = host._records["test_echo"].instance
        grants = set()
        with mock.patch.object(native, "scope_allowed", side_effect=lambda key: key in grants), \
                mock.patch.object(exd_xposed, "run") as handler:
            for kind, scopes in host._EVENT_SCOPES.items():
                with self.subTest(kind=kind):
                    plugin.__dict__["_exd_virtual_" + kind] = [object()]
                    grants.clear()
                    for scope in scopes:
                        handler.reset_mock()
                        host._run_virtual(kind, None, "test")
                        handler.assert_not_called()
                        grants.add(__import__("netgram_api")._SCOPES[scope])
                    host._run_virtual(kind, None, "test")
                    handler.assert_called_once()
                    grants.clear()
                    handler.reset_mock()
                    host._run_virtual(kind, None, "test")
                    handler.assert_not_called()

    def test_outgoing_filter_is_separate_from_draft_and_history(self):
        self.call("install", path=str(self.path))
        grants = {"compose_read", "compose_write", "history_read"}
        with mock.patch.object(native, "scope_allowed", side_effect=lambda key: key in grants):
            self.assertEqual(self.call("send_hook", peer=123, text="hello")["strategy"], "default")
            grants.add("outgoing_filter")
            self.assertEqual(self.call("send_hook", peer=123, text="hello")["text"], "HELLO")
            grants.clear()
            self.assertEqual(self.call("send_hook", peer=123, text="cancel")["strategy"], "default")

    def test_open_attachment_and_message_menu_recheck_rights_on_click(self):
        from file_utils import FilesController
        self.call("install", path=str(self.path))
        plugin = host._records["test_echo"].instance
        handler = mock.Mock()
        info = types.SimpleNamespace(whitelist_places=[], blacklist_places=[], on_click=handler)
        entry = {"plugin": "test_echo", "info": info}
        grants = {"file_events"}
        with mock.patch.object(native, "scope_allowed", side_effect=lambda key: key in grants), \
                mock.patch.dict(FilesController._registrations, {"example": entry}), \
                mock.patch.dict(host._menu_items, {"menu": ("test_echo", object())}), \
                mock.patch.object(plugin, "_extera_dispatch_menu_click") as clicked:
            self.assertFalse(FilesController.dispatch("test.example"))
            grants.add("history_read")
            self.assertTrue(FilesController.dispatch("test.example"))
            handler.assert_called_once()
            grants.clear()
            self.assertFalse(FilesController.dispatch("test.example"))
            handler.assert_called_once()
            self.assertFalse(host._menu_click({"id": "menu", "context": {"message_id": 1}}))
            clicked.assert_not_called()

    def test_rejected_plugin_requests_release_callbacks(self):
        import client_utils as bridge
        import tl_runtime
        callbacks = (bridge._callbacks, bridge._callback_owners, bridge._raw_types, bridge._raw_names)
        initial = [dict(values) for values in callbacks]
        with mock.patch.object(native, "send_request", create=True, return_value=0):
            self.assertEqual(bridge.send_request({"request": "unknown"}), 0)
        with mock.patch.object(native, "send_raw_request", create=True, side_effect=PermissionError), \
                mock.patch.object(tl_runtime, "serialize", return_value=b"test"), \
                mock.patch.object(tl_runtime, "result_type", return_value="Bool"):
            with self.assertRaises(PermissionError):
                bridge._send_raw(object(), bridge.RequestCallback(lambda *_: None))
        self.assertEqual([dict(values) for values in callbacks], initial)

    def test_scheduled_plugin_request_dispatches_once(self):
        import client_utils as bridge
        handles, results = [], []

        def enqueue(payload, handle):
            handles.append(handle)
            return -1

        with mock.patch.object(native, "send_request", create=True, side_effect=enqueue):
            request_id = bridge.send_request({"request": "setTyping"}, lambda r, e: results.append((r, e)))
        self.assertEqual(request_id, -1)
        self.assertIn(handles[0], bridge._callbacks)
        bridge.extera_host_dispatch_callback(handles[0], None, "SESSION_CHANGED")
        bridge.extera_host_dispatch_callback(handles[0], None, "duplicate")
        self.assertEqual(len(results), 1)
        self.assertNotIn(handles[0], bridge._callbacks)
        self.assertNotIn(handles[0], bridge._callback_owners)

    def test_slow_warning_is_bounded_and_resets(self):
        self.call("install", path=str(self.path))
        with mock.patch.object(native, "slow_plugin", create=True) as warning:
            for now in (1, 2, 70, 71):
                host._record_latency("test_echo", 0.2, now)
            warning.assert_not_called()
            host._record_latency("test_echo", 0.25, 72)
            host._record_latency("test_echo", 1.25, 73)
            warning.assert_called_once_with("test_echo", 250)
            self.assertEqual(host._records["test_echo"].info()["slow_ms"], 1250)

    def test_import_settings_balances_context(self):
        self.call("install", path=str(self.path))
        record = host._records["test_echo"]
        with mock.patch.object(record.instance, "import_settings", side_effect=ValueError("test")):
            host.import_settings("test_echo", {})
        self.assertEqual(host._plugin_stack, [])

    def test_safe_mode_prevents_execution_and_reenable(self):
        self.call('safe_mode', enabled=True)
        self.call('install', path=str(self.path))
        self.assertEqual(self.call('send_hook', peer=123, text='hello')['strategy'], 'default')
        self.assertTrue(self.call('set_enabled', id='test_echo', enabled=True)['blocked'])

    def test_metadata_does_not_execute_code_and_rejects_path_traversal(self):
        marker = self.root/'executed.txt'
        self.path.write_text(PLUGIN + f'\nopen({str(marker)!r}, "w").write("bad")\n', encoding='utf-8')
        self.call('metadata', path=str(self.path))
        self.assertFalse(marker.exists())
        self.path.write_text(PLUGIN.replace('"test_echo"', '"../escape"'), encoding='utf-8')
        response = json.loads(host.dispatch('install', json.dumps({'path': str(self.path)})))
        self.assertFalse(response['ok'])
        self.assertFalse((self.root/'escape.plugin').exists())

    def test_unknown_source_block_is_enforced_by_host(self):
        self.call('unknown_sources', enabled=False)
        self.call('install', path=str(self.path))
        self.assertEqual(self.call('send_hook', peer=123, text='hello')['strategy'], 'default')

    def test_bundled_api_schema_serializes_and_reads_peer(self):
        import tl_runtime
        peer = tl_runtime.TLRPC.TL_peerUser(user_id=123456789)
        restored = tl_runtime.deserialize(tl_runtime.serialize(peer))
        self.assertEqual(restored.user_id, 123456789)
        request = tl_runtime.TLRPC.TL_account_updateStatus(offline=True)
        self.assertTrue(tl_runtime.is_request(request))
        self.assertTrue(tl_runtime.serialize(request))

    def test_java_collections_and_android_send_hook(self):
        from hook_utils import find_class
        collection = find_class('java.util.ArrayList')()
        collection.add('one')
        collection.add('two')
        self.assertEqual(collection.size(), 2)
        self.assertEqual(collection.get(1), 'two')
        plugin = '''
__id__ = "test_virtual"
__name__ = "Android hook test"
__version__ = "1.0"
from base_plugin import BasePlugin
from hook_utils import find_class
class Virtual(BasePlugin):
    def on_plugin_load(self):
        self.hook_all_methods(find_class("org.telegram.messenger.SendMessagesHelper"),
                              "sendMessage", before=self.modify)
    def modify(self, param):
        param.args[0].message = "android:" + param.args[0].message
'''
        self.path.write_text(plugin, encoding='utf-8')
        self.call('install', path=str(self.path))
        self.assertEqual(self.call('send_hook', peer=123, text='hello')['text'], 'android:hello')
        self.call('set_enabled', id='test_virtual', enabled=False)
        self.assertEqual(self.call('send_hook', peer=123, text='hello')['strategy'], 'default')

    def test_xposed_priority_and_reverse_after_order(self):
        import exd_xposed
        events = []

        def hook(label):
            return types.SimpleNamespace(
                before_hooked_method=lambda param: events.append(label + ':before'),
                after_hooked_method=lambda param: events.append(label + ':after'))

        entries = [
            {'handler': hook('low'), 'priority': 10},
            {'handler': hook('high'), 'priority': 100}]

        def original(param):
            events.append('original')
            return 42

        self.assertEqual(exd_xposed.run(entries, exd_xposed.MethodHookParam(), original), 42)
        self.assertEqual(events, ['high:before', 'low:before', 'original', 'low:after', 'high:after'])

    def test_xposed_early_result_cancels_original_and_lower_hooks(self):
        import exd_xposed
        events = []

        def cancel(param):
            events.append('cancel')
            param.setResult(7)

        entries = [
            {'handler': types.SimpleNamespace(
                before_hooked_method=lambda param: events.append('lower')), 'priority': 10},
            {'handler': types.SimpleNamespace(
                before_hooked_method=cancel,
                after_hooked_method=lambda param: events.append('after')), 'priority': 100}]
        value = exd_xposed.run(entries, exd_xposed.MethodHookParam(),
                               lambda param: events.append('original'))
        self.assertEqual(value, 7)
        self.assertEqual(events, ['cancel', 'after'])

    def test_elyx_metadata_and_archive_path_traversal(self):
        import exd_elyx
        path = self.root/'test.elyx'
        with zipfile.ZipFile(path, 'w') as archive:
            archive.writestr('refmap.json', json.dumps({'main': 'main.py', 'metainfo': 'meta.json'}))
            archive.writestr('meta.json', json.dumps({'id': 'test_elyx', 'name': 'Elyx test', 'version': '1.0'}))
            archive.writestr('main.py', PLUGIN)
            archive.writestr('../escape.txt', 'must stay inside')
        self.assertEqual(exd_elyx.read_meta(str(path))['id'], 'test_elyx')
        with self.assertRaises(exd_elyx.ElyxError):
            exd_elyx.extract(str(path), 'test_elyx')
        self.assertFalse((Path(exd_elyx.plugins_root())/'escape.txt').exists())
        self.assertFalse((self.root/'escape.txt').exists())

    def test_guard_detects_code_that_tries_to_disable_protection(self):
        import plugin_guard
        self.path.write_text(PLUGIN + '\nimport ctypes\nctypes.CDLL("payload.dll")\n', encoding='utf-8')
        report = plugin_guard.scan(str(self.path))
        self.assertTrue(report['findings'])
        self.assertTrue(any('NATIVE' in entry['rule'] or 'CTYPES' in entry['rule']
                            for entry in report['findings']))

if __name__ == '__main__':
    unittest.main()
