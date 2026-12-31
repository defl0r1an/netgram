"""Cross-check the compatibility seams introduced by Telegram Desktop 7.6."""
from pathlib import Path
import subprocess
import sys
import tempfile


SRC = Path(__file__).resolve().parents[1]


def source(name):
    return (SRC / name).read_text(encoding="utf-8")


def test_updater_stays_on_netgram():
    updater = source("core/update_checker.cpp")
    assert "make_unique<MtpChecker>" not in updater
    assert "std::make_unique<HttpChecker>(_testing)" in updater
    assert "startImplementation(&_mtpImplementation, nullptr)" in updater
    assert "kUpdaterTimeout" not in updater
    assert "Test::SuppressUpdateChecks()" in updater
    assert "checker.checkNow(Core::UpdateChecker::Origin::Manual)" in source(
        "settings/sections/settings_advanced.cpp")


def test_new_sensitive_calls_are_private():
    native = source("netgram/plugins/plugins.cpp")
    deny = native.split("bool SandboxRequestAllowed(", 1)[1].split("\n}", 1)[0]
    for name in (
        "account_requestSimBindNative", "account_confirmSimBindNative",
        "account_reportSimStatus", "fragment_assignUsername",
        "agent_connect", "agent_disconnect", "agent_getSettings",
        "agent_setModel", "agent_setEffort", "agent_setActiveProvider",
        "messages_reportReadMetrics", "messages_reportFeedEvents",
        "messages_reportMusicListen",
    ):
        assert f"mtpTypeId(mtpc_{name})" in deny, name
    assert "'agent.connect.key'" in source("codegen/scheme/codegen_scheme.py")
    dump = source("mtproto/protocol/mtproto_dump_to_text.cpp")
    assert "base::take(to.hideLeaf)" in dump and 'to.add("[HIDDEN]")' in dump


def test_resolved_http_service_follows_the_connected_route():
    abstract = source("mtproto/transport/connection_abstract.cpp")
    assert "ConnectionPointer::New<HttpConnection>" in abstract
    assert "ConnectionPointer::New<ResolvingConnection>" in abstract
    resolver = source("mtproto/proxy/resolving_connection.cpp")
    request = resolver.split("ResolvingConnection::serviceRequest() const")[1].split("\n}")[0]
    assert "_connected && _child" in request
    assert "_child->serviceRequest()" in request
    assert "TransportServiceRequest::None" in request
    needed = resolver.split("ResolvingConnection::serviceRequestNeeded(")[1].split("\n}")[0]
    assert "_connected && _child && _child->serviceRequestNeeded(request)" in needed


def test_proxy_checks_keep_their_own_transport():
    socket = source("mtproto/details/mtproto_web_proxy_socket.cpp")
    assert "Transport::ForCheck(proxy, _checkLifetime)" in socket
    assert "ProxyConnectionUse::ProxyCheck" in socket
    check = source("mtproto/proxy/check.cpp")
    assert "state->mtproxyAttempt.use = ProxyConnectionUse::ProxyCheck" in check
    assert "MTP::StartProxyCheck(" in source("core/control/external_control.cpp")
    assert "checkAttemptsExhausted(key);" in source("mtproto/details/mtproto_domain_resolver.cpp")
    instance = source("mtproto/instance/mtp_instance.cpp")
    assert instance.count("_instance->proxyDomainResolved(") == 1
    assert "base::take(_timeDoneCallback)();" in source("mtproto/config/special_config_request.cpp")


def test_sticker_lifetime_and_plugin_edit_follow_current_api():
    stickers = source("chat_helpers/stickers_list_widget.cpp")
    visible = stickers.split("void StickersListWidget::setupVisibleStickerAnimation(")[1].split("\n}")[0]
    assert "ensureMediaCreated()" not in visible
    assert visible.index("!itemVisible(info, index)") < visible.index("set.stickerWithMedia(index)")
    assert visible.index("set.stickerWithMedia(index)") < visible.index("documentMedia->checkStickerSmall()")
    plugin = source("netgram/plugins/plugins.cpp")
    edit = plugin.split("PyObject *NativeEditMessage(")[1].split("\n}")[0]
    assert "Api::EditTextMessage(" in edit and "Api::MediaEdit{" in edit
    assert ".spoilered = item->media() && item->media()->hasSpoiler()" in edit


def test_channel_recommendations_obey_both_privacy_rules():
    view = source("history/view/media/history_view_similar_channels.cpp")
    assert "MakeOpenLink(channel, parent()->history()->peer->id)" in view
    assert ".contextPeer = contextPeer," in view
    assert "open->onClick(context);" in view
    api = source("api/api_feed_events.cpp")
    assert "Netgram::Privacy::SendRead(event.peer)" in api and "event.contextPeer)" in api


def test_local_control_requires_consent_and_can_be_revoked():
    core = source("core/core_settings.cpp")
    assert 'kAutomationPref = "automation.enabled"_cs' in core
    assert "readPref<bool>(kAutomationPref, false)" in core
    assert "_localAutomationEnabled = false;" in core.split("void Settings::resetOnLastLogout()")[1]
    ctl = source("core/control/external_control.cpp")
    prompt = ctl.split("void RequestEnableAutomation()")[1].split("show->show(Box(first));")[0]
    assert prompt.count("FillAutomationConfirmBox(") == 2
    assert prompt.count("!Core::App().passcodeLocked()") == 2
    assert "show->showBox(Box(second))" in prompt
    assert ctl.count("setLocalAutomationEnabled(true)") == 1
    assert "tr::lng_netgram_automation_confirm(tr::now)" in prompt
    assert "tr::lng_netgram_automation_request(tr::now)" in prompt
    assert "Telegram" not in ctl.split("namespace Core {", 1)[1]
    handle = ctl.split("QByteArray HandleExternalControl(")[1]
    assert handle.index("App().passcodeLocked()") < handle.index("RequestEnableAutomation()")
    assert handle.index("!LocalAutomationAllowed()") < handle.index('command == u"ping"')
    assert "setLocalAutomationEnabled(false)" in handle
    assert "App().passcodeLockValue()" in ctl and "localAutomationEnabledValue()" in ctl
    assert "results.empty() || !LocalAutomationAllowed()" in ctl
    folders = source("core/control/folders_control.cpp")
    assert folders.count("!batch->context || !LocalAutomationAllowed()") == 2
    assert "reply(LocalAutomationAllowed()" in folders
    advanced = source("settings/sections/settings_advanced.cpp")
    revoke = advanced.split('u"advanced/revoke_local_automation"_q')[1].split("builder.addSkip();")[0]
    assert "settings->setLocalAutomationEnabled(false);" in revoke
    assert "Core::App().saveSettings();" in revoke
    assert ".shown = settings->localAutomationEnabledValue()" in revoke
    assert "setLocalAutomationEnabled(true)" not in advanced


def test_protected_install_cannot_switch_to_another_update_channel():
    updater = source("core/update_checker.cpp").split("bool VerifyKeptUpdate(")[1].split("}")[0]
    assert "mode == Platform::UpdateInstallMode::Writable" in updater
    assert "UnpackUpdateV1(QString(), content, true)" in updater
    win = source("platform/win/launcher_win.cpp").split("std::optional<int> RunCliCommand(")[1]
    assert "std::holds_alternative<InstallUpdate>(request)" in win
    assert "Core::Cli::PrintFailure(" in win and "RunUpdateInstaller(" not in win


def test_preflight_is_injectable_without_changing_production_sources():
    with tempfile.TemporaryDirectory() as work:
        root = Path(work)
        for name in (
            "tests/prepare_netgram_release_preflight.py", "tests/netgram_release_preflight.cpp", "test/test_agent.cpp",
            "netgram/plugins/plugins.cpp", "netgram/plugins/plugins_ui.cpp",
        ):
            target = root / name
            target.parent.mkdir(exist_ok=True, parents=True)
            target.write_bytes((SRC / name).read_bytes())
        subprocess.run([sys.executable, "-B", str(root / "tests/prepare_netgram_release_preflight.py")],
                       check=True, timeout=30)
        scenario = (root / "test/test_scenario.cpp").read_text(encoding="utf-8")
        for marker in ("folders: undo removal", "notifications: opt-in",
                       "CLI: private arguments omitted", "privacy: blocked views",
                       "topic hidden before restart"):
            assert marker in scenario
        capture = "CapturePreferencesForPreflight"
        assert capture not in source("test/test_agent.cpp")
        agent = (root / "test/test_agent.cpp").read_text(encoding="utf-8")
        assert agent.count(capture) == 2 and agent.count("\tCapturePreferencesForPreflight();") == 1
        hook = agent.split("bool ApplyStartupOverrides() {", 1)[1].split("\n}", 1)[0]
        assert hook.index("if (!Active())") < hook.index(capture) < hook.index("TDESKTOP_TEST_SCALE")
        app = source("core/application.cpp")
        run = app.split("void Application::run() {", 1)[1].split("\n}", 1)[0]
        assert run.index("startLocalStorage();") < run.index("Test::ApplyStartupOverrides()")
        snapshot = scenario.split("void CapturePreferencesForPreflight() {", 1)[1].split("\n}", 1)[0]
        assert "Core::App().settings()" in snapshot
        assert ".pixels = settings.notificationPixels()" in snapshot
        assert ".plain = settings.plainMode()" in snapshot
        assert "setNotificationPixels" not in snapshot and "setPlainMode" not in snapshot
        assert scenario.count("LoadedPreferences = StartupPreferences{") == 1
        assert "LoadedPreferences && LoadedPreferences->pixels == !first" in scenario
        assert "LoadedPreferences && LoadedPreferences->plain == !first" in scenario
        assert "independent.resetOnLastLogout()" in scenario
        assert "CheckActivityForPreflight" not in source("netgram/plugins/plugins.cpp")
        assert "CheckActivityForPreflight" in (root / "netgram/plugins/plugins.cpp").read_text(encoding="utf-8")


if __name__ == "__main__":
    for name, value in list(globals().items()):
        if name.startswith("test_") and callable(value):
            value()
    print("ok")
