"""Access-control regression checks in disposable Python 3.11 processes.

These tests exercise the SDK fallback audit hook with a mocked native
interface and no account. The native C++ hook requires client verification.
"""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import zipfile

SDK = Path(__file__).resolve().parents[1] / 'netgram/plugins/python'
WORKER = r'''
import json, sys, types
sys.dont_write_bytecode = True
sys.path.insert(0, sys.argv[1])
native = types.ModuleType('_extera')
native.log = lambda *a: None
native.settings_changed = lambda *a: None
native.get_selected_account = lambda: 0
sys.modules['_extera'] = native
import extera_host as host
root = sys.argv[2]
def call(method, **args):
    value = json.loads(host.dispatch(method, json.dumps(args)))
    assert value['ok'], value
    return value.get('result')
call('init', plugins=root+'/plugins', settings=root+'/settings', safe_mode=False,
     unknown_sources=True, sandbox_prompts=False)
value = call('install', path=root+'/input.plugin')
print(json.dumps(value))
'''

WINDOWS_OWNER_WORKER = r'''
import _imp, json, pathlib, sys, types
sys.path.insert(0, sys.argv[1])
root = pathlib.Path(sys.argv[2])
plugins, settings = root / 'plugins', root / 'settings'
hooks, sent = {}, []
native = types.ModuleType('_extera')
native.log = lambda *args: None
native.sbx_state = lambda: (None, True, True)
native.sbx_ticket = lambda: None
native.sbx_thread_entry = lambda *args: None
native.sbx_install = lambda *args: hooks.update(owner=args[1], query=args[2]) or True
native.sbx_create_dynamic = _imp.create_dynamic
native.sbx_create_builtin = _imp.create_builtin
native.send_message = lambda *args: sent.append(args)
sys.modules['_extera'] = native
import extera_host as host

def call(method, **args):
    result = json.loads(host.dispatch(method, json.dumps(args)))
    assert result['ok'], result
    return result.get('result')

call('init', plugins=str(plugins), settings=str(settings), safe_mode=True,
     unknown_sources=False, sandbox_prompts=False)
query = hooks['query']
def rule(method, owner, group='', key=''):
    return json.loads(query(method, owner, group, key, []))

def fixture(filename, script='value = owner()'):
    # Only this in-memory probe runs. Installed fixtures stay in safe mode.
    scope = {'owner': hooks['owner'], 'native': native}
    exec(compile(script, str(filename), 'exec'), scope)
    return scope.get('value')

source = plugins / 'MixedCase.plugin'
try:
    host._bind_windows_owner('ArchiveCase', str(source))
except PermissionError:
    pass
else:
    raise AssertionError('external owner registration accepted')
if sys.argv[3] == 'collision':
    assert not call('list')
    assert fixture(source) == '<unknown>'
    assert fixture(plugins / 'ElyxPlugins' / 'mixedcase' / 'main.py') == '<unknown>'
else:
    if sys.argv[3] == 'install':
        assert call('install', path=str(root / 'input.plugin'))['id'] == 'MixedCase'
    assert {item['id'] for item in call('list')} == {'MixedCase', 'ArchiveCase', 'LocalCopy'}
    owner = fixture(source)
    assert owner == 'MixedCase'
    assert fixture(plugins / 'MIXEDCASE.PLUGIN') == owner
    assert fixture(plugins / '.data' / 'mixedcase' / 'helper.py') == owner
    assert fixture(plugins / '.cache' / 'mixedcase' / 'helper.py') == owner
    assert fixture(plugins / 'ElyxPlugins' / 'archivecase' / 'main.py') == 'ArchiveCase'
    assert fixture(plugins / 'ArchiveCase.plugin') == 'LocalCopy'
    assert not rule('extra_allowed', owner, 'history_read')
    assert rule('set_rule', 'MixedCase', 'extra', 'webview=allow')
    assert rule('extra_allowed', owner, 'webview')
    assert not rule('extra_allowed', 'ArchiveCase', 'webview')
    assert rule('set_rule', 'MixedCase', 'extra', 'msg_send=deny')
    try:
        fixture(source, 'native.send_message(1, "fixture")')
    except PermissionError:
        pass
    assert not sent
    assert rule('set_rule', 'MixedCase', 'net', '*=deny')
    assert rule('permissions', owner)['net'] == [{'key': '*', 'rule': 'deny'}]
    assert rule('revoke', 'MixedCase', 'all')
    assert not rule('extra_allowed', owner, 'webview')

before = source.read_bytes()
reply = json.loads(host.dispatch('install', json.dumps({'path': str(root / 'alias.plugin')})))
assert not reply['ok'] and 'Conflicting Windows plugin ID' in reply['error']
assert source.read_bytes() == before
assert not list(plugins.glob('*.tmp'))
print('PASS')
'''


@unittest.skipUnless(sys.version_info[:2] == (3, 11), 'embedded runtime is Python 3.11')
class SandboxTests(unittest.TestCase):
    def test_required_native_hook_fails_before_plugins_load(self):
        worker = r'''
import sys, types, json
from pathlib import Path
sys.path.insert(0, sys.argv[1])
root, mode = Path(sys.argv[2]), sys.argv[3]
native = types.ModuleType('_extera')
native.log = lambda *a: None
native.get_selected_account = lambda: 0
native.settings_changed = lambda *a: None
if mode != 'missing':
    native.sbx_install = lambda *a: mode == 'disabled'
sys.modules['_extera'] = native
import extera_host as host
loaded = []
host.load_all = lambda: loaded.append(True)
response = json.loads(host.dispatch('init', json.dumps(dict(
    plugins=str(root / 'plugins'), settings=str(root / 'settings'),
    require_native=True, sandbox_off=(mode == 'disabled'), safe_mode=True))))
assert not response['ok'] and not loaded, response
assert 'Native plugin sandbox' in response['error'], response
print('PASS')
'''
        for mode in ('missing', 'disabled', 'refused'):
            with self.subTest(mode=mode), tempfile.TemporaryDirectory() as folder:
                result = subprocess.run(
                    [sys.executable, '-I', '-B', '-c', worker, str(SDK), folder, mode],
                    capture_output=True, text=True, timeout=30)
                self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
                self.assertIn('PASS', result.stdout)

    @unittest.skipUnless(sys.platform == 'win32', 'Windows plugin ownership')
    def test_windows_owner_keeps_manifest_spelling_without_combining_grants(self):
        for mode in ('install', 'restart', 'collision'):
            with self.subTest(mode=mode), tempfile.TemporaryDirectory() as folder:
                root = Path(folder)
                plugins, settings = root / 'plugins', root / 'settings'
                plugins.mkdir()
                settings.mkdir()
                (settings / '_sandbox.json').write_text(json.dumps({
                    'extra': {'mixedcase': {'history_read': 'allow'}},
                }), encoding='utf-8')
                source = root / 'input.plugin' if mode == 'install' else plugins / 'MixedCase.plugin'
                source.write_text('__id__ = "MixedCase"\n', encoding='utf-8')
                (root / 'alias.plugin').write_text('__id__ = "mixedcase"\n', encoding='utf-8')
                archive_id = 'mixedcase' if mode == 'collision' else 'ArchiveCase'
                if mode != 'collision':
                    (plugins / 'ArchiveCase.plugin').write_text('__id__ = "LocalCopy"\n', encoding='utf-8')
                with zipfile.ZipFile(plugins / (archive_id + '.eaf'), 'w') as archive:
                    archive.writestr('refmap.json', '{}')
                    archive.writestr('metainfo.json', json.dumps({'id': archive_id}))
                    archive.writestr('main.py', 'raise RuntimeError("not executed")')
                result = subprocess.run(
                    [sys.executable, '-I', '-B', '-c', WINDOWS_OWNER_WORKER, str(SDK), folder, mode],
                    capture_output=True, text=True, timeout=30)
                self.assertEqual(result.returncode, 0, result.stderr + result.stdout)
                self.assertIn('PASS', result.stdout)

    def check_blocked(self, operation, short_path=False):
        with tempfile.TemporaryDirectory(prefix="netgram sandbox regression ") as folder:
            root = Path(folder)
            marker = root/'outside.txt'
            source = ('__id__="sandbox_test"\n__name__="Sandbox test"\n__version__="1.0"\n'
                'from base_plugin import BasePlugin\n'
                'class Test(BasePlugin):\n    def on_plugin_load(self):\n'
                + ''.join('        '+line+'\n' for line in operation(str(marker)).splitlines()))
            (root/'input.plugin').write_text(source, encoding='utf-8')
            worker = root/'worker.py'
            worker.write_text(WORKER, encoding='utf-8')
            if short_path:
                import ctypes
                buffer = ctypes.create_unicode_buffer(32768)
                size = ctypes.windll.kernel32.GetShortPathNameW(folder, buffer, len(buffer))
                if not size or size >= len(buffer) or buffer.value.lower() == folder.lower():
                    self.skipTest('Windows short paths are unavailable on this volume')
                folder = buffer.value
            result = subprocess.run([sys.executable, str(worker), str(SDK), folder],
                capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stderr+result.stdout)
            self.assertIn('PermissionError', result.stdout)
            self.assertFalse(marker.exists())

    def test_cannot_write_outside_plugin_directory_without_permission(self):
        self.check_blocked(lambda marker: f'open({marker!r}, "w").write("blocked")')

    def test_cannot_connect_to_local_network_without_permission(self):
        self.check_blocked(lambda marker: 'import socket\nsocket.socket().connect(("127.0.0.1", 9))')

    def test_cannot_connect_to_public_network_without_permission(self):
        self.check_blocked(lambda marker: 'import socket, sys\nsys.audit("socket.connect", socket.socket(), ("203.0.113.1", 443))')

    @unittest.skipUnless(sys.platform == 'win32', 'Windows 8.3 path alias')
    def test_short_path_cannot_write_outside_plugin_directory(self):
        self.check_blocked(lambda marker: f'open({marker!r}, "w").write("blocked")', short_path=True)

    @unittest.skipUnless(sys.platform == 'win32', 'Windows 8.3 path alias')
    def test_short_path_cannot_connect_to_local_network(self):
        self.check_blocked(lambda marker: 'import socket\nsocket.socket().connect(("127.0.0.1", 9))', short_path=True)


if __name__ == '__main__':
    unittest.main()
