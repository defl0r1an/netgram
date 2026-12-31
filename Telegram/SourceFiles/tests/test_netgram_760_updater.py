"""Source guards for update controls in both versions of Advanced Settings."""

import re
from pathlib import Path


SRC = Path(__file__).resolve().parents[1]
UI = (SRC / "settings/sections/settings_advanced.cpp").read_text(encoding="utf-8")
CORE = (SRC / "core/update_checker.cpp").read_text(encoding="utf-8")


def method(text, signature):
    return text.split(signature, 1)[1].split("\n}", 1)[0]


def test_both_views_keep_manual_checks_available_when_auto_updates_are_off():
    for signature in ("void BuildUpdateSection(", "void SetupUpdate("):
        body = method(UI, signature)
        assert "rpl::on_next(ToggleAutoUpdate, toggle->lifetime())" in body
        assert "UpdateInProgress(checker.status().phase)" in body
        assert "return !downloading;" in body
        assert "SubscribeToUpdateChecker(" in body
        assert "ManualUpdateCheck(" in body and "(InstallReadyUpdate)" in body
    manual = method(UI, "void ManualUpdateCheck(")
    assert "cAutoUpdate()" not in manual
    assert "checker.checkNow(Core::UpdateChecker::Origin::Manual)" in manual
    assert "(!cAutoUpdate() && origin != Origin::Manual)" in method(
        CORE, "bool Updater::checkNow("
    )


def test_toggle_resumes_the_scheduler_and_preserves_a_completed_download():
    toggle = method(UI, "void ToggleAutoUpdate(")
    assert "if (enabled == cAutoUpdate())" in toggle
    assert toggle.index("cSetAutoUpdate(enabled)") < toggle.index("Local::writeSettings()")
    assert re.search(r"if \(enabled\) \{\s*checker\.start\(\);", toggle)
    assert re.search(
        r"else if \(phase != Phase::Ready && phase != Phase::Unpacking\) \{"
        r"(?:\s*//[^\n]*)?\s*checker\.stop\(\);",
        toggle,
    )
    assert toggle.count("checker.stop()") == 1
    assert "reset(Phase::Waiting)" in method(CORE, "void Updater::stop()")
    assert "notifyStatus();" in method(CORE, "void Updater::reset(")


def test_status_is_replayed_on_open_and_releases_controls_on_cancellation():
    assert "_statusChanges.events_starting_with(status())" in method(
        CORE, "rpl::producer<Status> Updater::statusValue()"
    )
    observe = method(UI, "void SubscribeToUpdateChecker(")
    assert "checker.statusValue(" in observe
    assert "phase == Phase::Checking || UpdateInProgress(phase)" in observe
    assert "Qt::WA_TransparentForMouseEvents" in observe
    assert "update->setVisible(phase == Phase::Ready)" in observe
    assert "downloading->fire(UpdateInProgress(phase))" in observe
    assert "return phase == Phase::Loading || phase == Phase::Unpacking;" in method(
        UI, "bool UpdateInProgress("
    )
    assert re.search(r"case Phase::Waiting:\s*texts->fire_copy\(version\);", observe)
    assert set(re.findall(r"case Phase::(\w+):", observe)) == {
        "Waiting", "Checking", "Loading", "Unpacking", "Ready", "Latest", "Failed",
    }


def test_cancelled_check_cannot_show_a_toast_for_a_later_automatic_check():
    manual = method(UI, "void ManualUpdateCheck(")
    assert manual.index("checker.checkNow(") < manual.index("checker.statusValue(")
    assert "return status.phase != Phase::Checking;" in manual
    assert manual.index("rpl::take(1)") < manual.index("status.phase == Phase::Waiting")
    assert re.search(r"if \(status.phase == Phase::Waiting\) \{\s*return;", manual)


def test_install_requires_the_ready_state_and_a_valid_package():
    install = method(UI, "void InstallReadyUpdate(")
    assert "checker.status().phase != Core::UpdateChecker::Phase::Ready" in install
    assert re.search(r"if \(Core::checkReadyUpdate\(\)\) \{\s*Core::Restart\(\);", install)
    assert install.count("Core::Restart()") == 1
    assert re.search(r"else \{\s*checker.stop\(\);", install)
    assert "tr::lng_netgram_check_failed(tr::now)" in install


if __name__ == "__main__":
    for name, value in list(globals().items()):
        if name.startswith("test_") and callable(value):
            value()
    print("ok")
