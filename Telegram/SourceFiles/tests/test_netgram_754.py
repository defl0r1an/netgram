"""Cross-check the release surfaces without running third-party plugin code."""
import ast
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
PLUGINS = SRC / "netgram/plugins"
PYTHON = PLUGINS / "python"


def source(path):
    return path.read_text(encoding="utf-8")


def assignment(path, name):
    tree = ast.parse(source(path))
    for node in tree.body:
        if isinstance(node, ast.Assign) and getattr(node.targets[0], "id", "") == name:
            if isinstance(node.value, ast.Tuple):
                return tuple(assignment(path, entry.id) if isinstance(entry, ast.Name)
                             else ast.literal_eval(entry) for entry in node.value.elts)
            return ast.literal_eval(node.value)
    raise AssertionError(name)


def test_plugin_permissions():
    mapping = assignment(PYTHON / "netgram_api.py", "_SCOPES")
    permissions = assignment(PYTHON / "metadata_parser.py", "KNOWN_PERMISSIONS")
    assert set(mapping).issubset(permissions)
    assert len(mapping) == len(set(mapping.values()))
    events = assignment(PYTHON / "extera_host.py", "_EVENT_SCOPES")
    for event in ("reply", "file_open", "incoming", "notification", "player_playlist",
                  "play_message", "message_menu", "transcribe", "select_message", "send_reaction"):
        assert "messages.read" in events[event], event
    for event in ("player_next", "player_prev", "player_stop", "player_playlist", "play_message"):
        assert "player.control" in events[event], event
    assert "files.events" in events["send_media"]
    assert "composer.read" in events["send_media"]
    assert all(scope in mapping for scopes in events.values() for scope in scopes)
    ui = source(PLUGINS / "plugins_ui.cpp")
    sandbox = source(PYTHON / "exd_sandbox.py")
    extra = sandbox.split("extra_keys = (", 1)[1].split(")", 1)[0]
    for key in mapping.values():
        assert f'"{key}"' in extra, key
        assert any("addOptIn(" in line and f'"{key}"' in line for line in ui.splitlines()), key
    assert 'setBool(u"plugins_unknown_sources"_q, true)' not in ui
    assert "sourceTrusted" not in ui
    assert 'Call(u"trust"_q, QJsonObject{ { u"path"_q, target } });' not in ui
    native = source(PLUGINS / "plugins.cpp")
    for entry in ("OnSendMessage", "NotifyNewMessage", "InterceptFileOpen", "InterceptClientEvent", "UiHookText"):
        section = native.split(entry + "(", 1)[1].split("\n}", 1)[0]
        assert "IsLoginCodeChat" in section, entry


def test_python_delayed_imports():
    assert "/DELAYLOAD:python311.dll" in source(SRC.parent / "CMakeLists.txt")
    native = source(PLUGINS / "plugins.cpp")
    data_use = r"\b(?:PyExc_\w+|Py_RETURN_(?:TRUE|FALSE|NONE)|Py_(?:True|False|None)|PyBool_Check|Py\w+_CheckExact)\b"
    assert not re.findall(data_use, native)
    assert 'PyErr_SetString(permission, "Plugin audit hook unavailable")' in native
    assert "PermissionError, ImportError)" in source(PYTHON / "exd_sandbox.py")
    assert "return PyBool_FromLong(1);" in native


def test_754_source_interfaces():
    rounding = source(SRC / "ayu/ui/ayu_userpic.cpp")
    assert "Ui::CachedCornersMasks(r)" in rounding
    for name in ("history/view/media/history_view_photo.cpp", "ui/peer/video_userpic_player.cpp",
                 "ui/controls/userpic_button.cpp"):
        caller = source(SRC / name)
        args = caller.split("AyuUserpic::ApplyFrameRounding(", 1)[1].split(");", 1)[0]
        assert len(args.split(",")) == 3 and "roundingCorners" not in caller, name
    tabs = source(SRC / "ui/widgets/chat_filters_tabs_strip.cpp")
    assert "const Data::ChatFilters::Tabs &list" in tabs
    seams = source(SRC / "test/test_l10n_seams.cpp")
    for path in re.findall(r'#include "(mtproto/[^"]+)"', seams):
        assert (SRC / path).is_file(), path
    sending = source(SRC / "mtproto/session/private/send.cpp").split("void SessionPrivate::tryToSend()", 1)[1]
    assert sending.index("Test::SendingScope(_instance)") < sending.index("sending.held()") < sending.index("_transport.connection()")


def test_runtime_requires_sandbox():
    native = source(PLUGINS / "plugins.cpp")
    start = native.split("void Start() {", 1)[1].split("void Shutdown()", 1)[0]
    assert start.index("state.interpreterAttempted = true;") < start.index("InitInterpreter(")
    assert 'u"require_native"_q, true' in start
    failure = start.index("if (!initialized.isArray() || !SandboxQueryFn)")
    assert failure < start.index("state.started = false;") < start.index("secretsTimer")
    assert failure < start.index("app_start") < start.index("StartWatchdog()")
    assert "if (PySys_AddAuditHook(SandboxAudit, nullptr) < 0)" in native
    assert "VerifyInstalledPlugins" not in native
    preflight = source(SRC / "tests/netgram_release_preflight.cpp")
    assert preflight.index("RuntimeError().isEmpty()") < preflight.index("KPM fixture initially absent")


def test_request_boundaries():
    native = source(PLUGINS / "plugins.cpp")
    guard = source(PLUGINS / "plugin_guard.cpp")
    assert "_running < 2" in guard and "_pending.size() >= 16" in guard
    assert "tryAcquire()" not in guard
    assert "QProcessEnvironment::systemEnvironment()" in guard
    assert "child.setProcessEnvironment(clean);" in guard
    posting = native.split("PyObject *DispatchPluginRequest(", 1)[1].split("PyObject *NativeSendRawRequest(", 1)[0]
    assert "if (OnGuiThread())" in posting and "crl::on_main" in posting
    assert posting.index("epoch != ActiveAccountEpoch.load()") < posting.index("ActiveController()")
    assert native.count("return DispatchPluginRequest(callback,") == 2
    raw = native.split("PyObject *NativeSendRawRequest(", 1)[1].split("PyObject *NativeSendRequest(", 1)[0]
    for guard_name in ("!SandboxRequestAllowed(primes)", "!ActivityRequestAllowed(session, primes)"):
        assert raw.index(guard_name) < raw.index("session->api().request(")
    assert "CheckActivityForPreflight" not in native


def test_privacy():
    interactions = source(SRC / "chat_helpers/emoji_interactions.cpp")
    assert ".localOnly = !Netgram::Privacy::SendActivity" in interactions
    empty = interactions.split("if (bunch.interactions.empty()) {", 1)[1].split("}", 1)[0]
    assert "animations.erase(from, till)" in empty
    privacy = source(SRC / "netgram/chat_privacy.cpp")
    ttl = privacy.split("bool UseGlobalMediaRetention", 1)[1].split("}", 1)[0]
    assert "saveDeletedMessages()" in ttl and "&& !RetentionBlocked(peer)" in ttl
    for name in ("apiwrap.cpp", "history/history_item.cpp",
                 "media/view/media_view_overlay_widget.cpp", "chat_helpers/ttl_media_layer_widget.cpp",
                 "history/view/media/history_view_document.cpp"):
        assert "Privacy::UseGlobalMediaRetention(" in source(SRC / name), name


def test_counter_and_playback_regressions():
    count = source(SRC / "history/view/controls/history_view_characters_limit.cpp")
    assert "field->getTextWithAppliedMarkdown().text" in count and "tag.closed" in count
    for name in ("boxes/edit_caption_box.cpp", "history/history_widget.cpp",
                 "history/view/controls/history_view_compose_controls.cpp",
                 "boxes/create_poll_box.cpp", "boxes/peers/edit_contact_box.cpp"):
        assert "CountMessageCharacters(" in source(SRC / name), name
    for name in ("boxes/peers/edit_contact_box.cpp", "settings/sections/settings_information.cpp"):
        text = source(SRC / name)
        assert "showCharacterCounterValue()" in text and "AmPremiumValue(" in text, name
    widget = source(SRC / "media/player/media_player_widget.cpp")
    assert widget.count("if (discardStaleSeek()") == 2
    assert "_seekTrack != instance()->current(_type)" in widget
    assert "QEvent::UngrabMouse" in widget and "cancelSeekGesture(track)" in widget
    player = source(SRC / "media/player/media_player_instance.cpp")
    cancel = player.split("void Instance::cancelSeekGesture(", 1)[1].split("\n}", 1)[0]
    assert "data->seeking != track" in cancel and "data->current == track" in cancel


def test_explicit_chat_read():
    menu = source(SRC / "window/window_main_menu.cpp")
    server = menu.split("if (settings.showSReadToggleInDrawer())", 1)[1].split("close();", 1)[0]
    assert "MarkAsReadChatList(" in server and "setSendReadMessages(" not in server
    helpers = source(SRC / "ayu/utils/telegram_helpers.cpp")
    single = helpers.split("void MarkAsReadThread(", 1)[1].split("void readHistory(", 1)[0]
    assert single.index("Privacy::SendRead(thread->peer(), true)") < single.index("readInbox(")
    assert "ReadMode::ExplicitServer" in single and "readTillOnServer(" in single
    assert "Privacy::SendRead(migrated->peer, true)" in single
    context = source(SRC / "ayu/ui/context_menu/context_menu.cpp")
    for action in ("AddReadUntilAction", "AddBurnAction"):
        body = context.split(f"void {action}(", 1)[1].split("\n}", 1)[0]
        assert body.count("!Netgram::Privacy::SendRead(peer, true)") == 2, action
        assert "session->data().message(id)" in body
    activity = source(PLUGINS / "plugins.cpp").split("bool ActivityRequestAllowed(", 1)[1].split("\n}", 1)[0]
    assert "mtpc_messages_getMessagesViews" in activity
    assert "increment == mtpc_boolFalse" in activity
    assert "increment == mtpc_boolTrue && Netgram::Privacy::SendRead(peer)" in activity


def test_local_read():
    menu = source(SRC / "window/window_main_menu.cpp")
    click = menu.split("if (settings.showLReadToggleInDrawer())", 1)[1].split(
        "if (settings.showSReadToggleInDrawer())", 1)[0]
    assert "MarkAsReadChatListLocally(" in click
    helpers = source(SRC / "ayu/utils/telegram_helpers.cpp")
    local = helpers.split("void MarkAsReadChatListLocally(", 1)[1].split(
        "void readMentions(", 1)[0]
    for token in ("setSendReadMessages(", "MarkAsReadChatList(", "MarkAsReadThread(",
                  "readInbox(", "readTillEnd(", "readMentions(", "readReactions(",
                  "markAsOnline(", ".request(", ".send(", "Privacy::SendRead("):
        assert token not in click + local, token
    for token in ("clearUnreadMentionsFor(", "clearUnreadReactionsFor(",
                  "setInboxReadTill(", "readTillLocally(", "readTillEndLocally("):
        assert token in local, token
    for path, method in (("data/data_replies_list.cpp", "RepliesList::readTillLocally"),
                         ("data/data_saved_sublist.cpp", "SavedSublist::readTillEndLocally")):
        body = source(SRC / path).split("void " + method + "(", 1)[1].split("\n}", 1)[0]
        assert body.index("_readRequestTimer.cancel();") < body.index("setInboxReadTill(")
        assert ".callOnce(" not in body and ".request(" not in body and ".send(" not in body
    sublist = source(SRC / "data/data_saved_sublist.cpp").split(
        "void SavedSublist::sendReadTillRequest()", 1)[1].split("\n}", 1)[0]
    assert sublist.index("!Netgram::Privacy::SendRead(parentChat)") < sublist.index(
        "MTPmessages_ReadSavedHistory(")


def test_caption_limits():
    files = source(SRC / "boxes/send_files_box.cpp")
    assert "const auto length = int(currentCaption.text.size());" in files
    assert "field->setMaxLength(std::max(2 * maxCaptionLength, length));" in files
    assert "const auto length = int(_prefilledCaptionText.text.size());" in files
    assert "_caption->setMaxLength(std::max(2 * limit, length));" in files
    assert "!validateLength(caption.text)" in files
    assert "Ui::ComputeRealUnicodeCharactersCount(text) - limit" in files
    assert "!validateLength(file.caption.text)" in files


def test_targets_and_translations():
    cmake = source(SRC.parent / "CMakeLists.txt")
    languages = [source(SRC.parent / f"Resources/langs/{name}.strings")
                 for name in ("lang", "netgram_ru")]
    files = [SRC / "netgram/plugins/plugins_ui.cpp", SRC / "window/window_peer_menu.cpp",
             SRC / "ayu/ui/settings/settings_appearance.cpp", SRC / "window/window_main_menu.cpp"]
    for stem in ("netgram/chat_privacy", "netgram/calculator_ui", "netgram/inline_calculator",
                 "netgram/appearance", "ui/effects/season_snow", "media/player/media_player_music_search"):
        for suffix in (".h", ".cpp"):
            name = stem + suffix
            assert cmake.count(name) == 1, name
            assert (SRC / name).is_file()
            files.append(SRC / name)
    used = set(re.findall(r"tr::(lng_netgram_[a-zA-Z0-9_]+)", "\n".join(map(source, files))))
    for lang in languages:
        for key in used:
            assert lang.count(f'"{key}" =') == 1, key


def test_preflight_overlay():
    with tempfile.TemporaryDirectory() as work:
        root = Path(work)
        for name in ("tests/prepare_netgram_release_preflight.py", "tests/netgram_release_preflight.cpp", "test/test_agent.cpp",
                     "netgram/plugins/plugins.cpp", "netgram/plugins/plugins_ui.cpp"):
            (root / name).parent.mkdir(exist_ok=True, parents=True)
            shutil.copyfile(SRC / name, root / name)
        subprocess.run([sys.executable, "-B", str(root / "tests/prepare_netgram_release_preflight.py")],
                       check=True)
        assert "CheckActivityForPreflight" in source(root / "netgram/plugins/plugins.cpp")
        scenario = source(root / "test/test_scenario.cpp")
        assert "KPM consent scoped to the inspected file" in scenario
        assert "topic still hidden after restart" in scenario
        assert "folder mask changed without resizing" in scenario
        assert "save expired snow preference" in scenario
        assert "expired snow removed after restart" in scenario
        windows = source(SRC / "platform/win/integration_win.cpp")
        clock = windows.split("case WM_TIMECHANGE:", 1)[1].split("break;", 1)[0]
        assert "Netgram::Appearance::NotifySystemTimeChanged();" in clock


if __name__ == "__main__":
    for name, value in list(globals().items()):
        if name.startswith("test_") and callable(value):
            value()
    print("ok")
