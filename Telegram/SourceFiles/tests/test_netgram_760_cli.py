"""Startup, restart, logging and native menu integration for netgram 7.6."""
from pathlib import Path
import re


SRC = Path(__file__).resolve().parents[1]


def source(name):
    return (SRC / name).read_text(encoding="utf-8")


def test_options_and_legacy_aliases():
    options = source("core/cli/cli_options.h")
    table = options.split("constexpr Option kOptions[] = {", 1)[1].split("};", 1)[0]
    for name in (
        "--ghost", "-ghost", "-testagent", "-debug", "-autostart", "-startintray",
        "-key", "-workdir", "-scale", "-fixprevious", "-cleanup", "-tosettings",
        "-quit", "-noupdate", "--", "--no-log-file", "--help", "--version",
        "--notifications", "--folders", "--theme", "--proxy", "--check-for-updates",
    ):
        assert table.count(f'"{name}"') == 1, name
    keys = options.split("enum class Key {", 1)[1].split("Count,", 1)[0]
    assert re.findall(r"\b(\w+),", keys) == re.findall(r"{ Key::(\w+),", table)
    parser = source("core/cli/cli_parser.cpp")
    assert "options.ghost = has(Key::Ghost)" in parser
    assert "options.debug = has(Key::Debug) || options.testAgent" in parser
    launcher = source("core/launcher.cpp")
    assert launcher.index("cSetGhost(_launch.options.ghost)") < launcher.index("\n\tinit();")
    assert "Launcher::processArguments(" not in launcher
    app = source("core/application.cpp")
    assert app.index("AutostartValidate();") < app.index("options.autoStart && Platform::AutostartSkip()")
    assert "cLaunchMode()" not in app


def test_private_arguments_and_working_directory():
    logs = source("logs.cpp")
    assert "Core::Cli::LogSummary(launcher.launchRequest())" in logs
    assert "launcher.arguments()" not in logs
    assert "LogsData->mainEnabled() && !launcher.customWorkingDir()" in logs
    assert "if (i != LogDataMain || !options.noLogFile)" in logs
    write = logs.split("void _logsWrite(", 1)[1].split("\n}", 1)[0]
    assert "LogsData->mainEnabled()" in write and "AlwaysWriteLogData(type)" in write
    assert "RunScopedDebugLogPath(type, debugLogRunId)" in logs
    parser = source("core/cli/cli_parser.cpp")
    summary = parser.split("QString LogSummary(", 1)[1].split("\n}", 1)[0]
    assert "open->targets.size()" in summary
    for private in ("<< options.workingDirectory", "<< options.dataKey", "options.ghost", "->argument"):
        assert private not in summary, private


def test_windows_commands_check_both_ends_before_exchanging_data():
    assert "inline bool LocalSocketPeerAllowed" not in source("platform/win/specific_win.h")
    windows = source("platform/win/specific_win.cpp")
    peer = windows.split("bool LocalSocketPeerAllowed(qintptr descriptor) {", 1)[1].split("\n}", 1)[0]
    assert "GetNamedPipeInfo" in peer and "PIPE_SERVER_END" in peer
    assert "GetNamedPipeClientProcessId" in peer and "GetNamedPipeServerProcessId" in peer
    assert "PROCESS_QUERY_LIMITED_INFORMATION" in peer
    assert "TOKEN_QUERY" in peer and "TokenUser" in peer
    assert "query(::GetCurrentProcess(), ours)" in peer and "query(peer, theirs)" in peer
    assert "EqualSid(ours.user.User.Sid, theirs.user.User.Sid)" in peer
    assert "return true;" not in peer
    sandbox = source("core/sandbox.cpp")
    assert sandbox.index("_localServer.setSocketOptions(QLocalServer::UserAccessOption)") < sandbox.index("_localServer.listen(")
    assert "LocalSocketPeerAllowed(client->socketDescriptor())" in sandbox
    assert "LocalSocketPeerAllowed(_localSocket.socketDescriptor())" in sandbox
    client = source("core/control/cli_control.cpp")
    assert client.index("LocalSocketPeerAllowed(socket.socketDescriptor())") < client.index("socket.write(request)")


def test_folder_batch_stays_interrupted_after_unlock_or_regrant():
    folders = source("core/control/folders_control.cpp")
    batch = folders.split("struct Batch {", 1)[1].split("\n};", 1)[0]
    assert "bool interrupted = false;" in batch and "rpl::lifetime permissionLifetime;" in batch
    assert batch.index("base::take(callback)") < batch.index("permissionLifetime.destroy()")
    assert "reply(LocalAutomationAllowed() && !interrupted && context" in batch
    assert 'Response({}, u"INTERRUPTED"_q)' in batch
    start = folders.split("const auto batch = std::make_shared<Batch>(", 1)[1]
    watch, request = start.split("MTPmessages_GetDialogFilters()", 1)
    assert "std::weak_ptr<Batch>(batch)" in watch
    assert "passcodeLockValue()" in watch and "localAutomationEnabledValue()" in watch
    assert "rpl::on_next([weak]" in watch and "weak.lock()" in watch
    assert watch.index("locked || !enabled") < watch.index("current->interrupted = true;")
    assert watch.index("current->interrupted = true;") < watch.index("current->respond({});")
    assert watch.index("batch->permissionLifetime") < watch.index("if (batch->interrupted)")
    assert "->interrupted = false" not in folders
    assert "batch->respond(Response(result, error.type()))" in request
    process = folders.split("void Process(", 1)[1].split("} // namespace", 1)[0]
    assert process.index("batch->interrupted") < process.index("Describe(") < process.index("Save(batch)")
    save = folders.split("void Save(", 1)[1].split("QString Prepare(", 1)[0]
    assert save.index("batch->interrupted") < save.index("api.request(")
    assert save.index("filters.apply(") < save.index("Save(batch);")
    assert "batch->respond(" in process and "batch->respond(" in save


def test_local_control_respects_session_locks_without_retargeting_edits():
    ctl = source("core/control/external_control.cpp")
    gate = ctl.split("bool LocalAutomationAllowed()", 1)[1].split("\n}", 1)[0]
    assert "passcodeLocked()" in gate and "localAutomationEnabled()" in gate
    assert "simRestricted" not in gate and "termsLocked" not in gate
    windows = ctl.split("CollectWindows() {", 1)[1].split("\n}", 1)[0]
    assert windows.index("!controller || controller->locked()") < windows.index("result.push_back")
    assert ctl.count("CollectWindows()") == 4
    folders = source("core/control/folders_control.cpp")
    restricted = folders.split("bool SessionRestricted(", 1)[1].split("\n}", 1)[0]
    assert "session->updates().simRestricted()" in restricted
    assert "session->termsLocked().has_value()" in restricted
    select = folders.split("auto accounts = QJsonArray();", 1)[1]
    assert select.index("++sessionCount") < select.index("if (SessionRestricted(current))")
    assert select.index("continue;") < select.index("current->uniqueId()") < select.index("accounts.append(id)")
    assert select.index("account.isUndefined() && sessionCount > 1") < select.index("Data::PremiumLimits(session)")
    watch = select.split("MTPmessages_GetDialogFilters()", 1)[0]
    assert "session->termsLockValue()" in watch and "simRestrictionChanges()" in watch
    assert "locked || !enabled || termsLocked || simRestricted" in watch
    assert folders.count("SessionRestricted(batch->session)") == 2
    assert "&& !SessionRestricted(session)" in folders


def test_startup_ghost_is_transient_and_applies_to_new_accounts():
    settings = source("ayu/ayu_settings.cpp")
    ghost = settings.split("AyuSettings::ghost(uint64 userId)", 1)[1].split("\n}", 1)[0]
    assert "getOverriddenGhostUserId(userId)" in ghost
    assert "cGhost() && !startup.applied" in ghost
    assert "save();" not in ghost and "setUseGlobalGhostMode(" not in ghost
    for field in ("readMessages", "readStories", "onlinePackets", "uploadProgress", "offlinePacketAfterOnline"):
        assert f"startup.{field} = account." in ghost
        assert f"s._startupGhost.{field}.value_or(" in settings
        assert settings.count(f"_startupGhost.{field}.reset();") == 2


def test_relaunch_preserves_privacy_and_install_identity():
    restart = source("core/cli/cli_restart.cpp").split("QStringList UntranslocatedArguments(", 1)[0]
    assert "RestartName(Key::Ghost)" in restart and "RestartName(Key::NoLogFile)" in restart
    for path in ("_other/updater_win.cpp", "_other/updater_osx.m", "_other/updater_linux.cpp"):
        updater = source(path)
        assert updater.count('-ghost"') == 2 and updater.count('--no-log-file"') == 2, path
    windows = source("_other/updater_win.cpp")
    assert 'L"Result arguments: "' not in windows and 'L"Argument: "' not in windows
    guid = "AB8971FC-807B-4A9C-B914-53D1B54461E8"
    assert "{" + guid + "}_is1" in windows
    assert guid in source("core/version.h") and guid in source("../build/setup.iss")
    assert 'L"netgram.exe"' in windows and 'L"https://github.com/defl0r1an/netgram"' in windows
    assert 'L"netgram"' in windows and 'L"Telegram.exe"' not in windows


def test_portable_upgrade_preserves_another_installation():
    updater = source("_other/updater_win.cpp")
    guard = updater.split("bool MatchesInstallLocation(")[1].split("} // namespace")[0]
    assert 'L"InstallLocation"' in guard and "RegGetValueW(" in guard
    assert "NormalizedInstallPath(updateTo)" in guard
    assert "!target.empty() && equal(target, NormalizedInstallPath(location))" in guard
    registry = updater.split("void updateRegistry() {")[1].split("RegCloseKey(key);")[0]
    assert "|| true" not in registry
    assert registry.index("if (MatchesInstallLocation(key))") < registry.index("RegSetValueExW(")
    assert "std::to_wstring(versionNum % 1000)" in registry
    assert 'set(L"DisplayVersion", version.c_str());' in registry


def test_native_ghost_menu_and_update_action():
    menu = source("platform/mac/global_menu_mac.mm")
    assert "buildGhostModeMenu(NSMenu *menu)" in menu
    assert "QMenu *" not in menu and "QAction *" not in menu
    assert "if (!window || window->locked())" in menu
    assert "SetMenuActionEnabled(_ghostMode, !next.ghostDisabled)" in menu
    assert "ghost->setUseScheduledMessages(false)" in menu
    assert "ghost->setMarkReadAfterAction(false)" in menu
    assert "checker.checkNow(Checker::Origin::Manual)" in menu


if __name__ == "__main__":
    for name, value in list(globals().items()):
        if name.startswith("test_") and callable(value):
            value()
    print("ok")
