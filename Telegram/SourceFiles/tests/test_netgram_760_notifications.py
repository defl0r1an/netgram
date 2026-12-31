"""Guard the privacy boundaries around netgram's notification previews."""
from pathlib import Path


SRC = Path(__file__).resolve().parents[1]


def source(path):
    return (SRC / path).read_text(encoding="utf-8")


def method(text, signature):
    return text.split(signature, 1)[1].split("\n}", 1)[0]


SYSTEM = source("window/notifications_manager.cpp")
POPUP = source("window/notifications_manager_default.cpp")


def test_preference_is_optional_persisted_and_localized():
    settings = source("core/core_settings.cpp")
    assert "bool _notificationPixels = false;" in source("core/core_settings.h")
    assert "readPref<bool>(kNotificationPixelsPref)" in settings
    update = method(settings, "void Settings::setNotificationPixels(")
    assert "writePref<bool>(kNotificationPixelsPref, value)" in update
    for language in ("lang", "netgram_ru"):
        strings = source(f"../Resources/langs/{language}.strings")
        for key in ("lng_netgram_notification_pixels", "lng_netgram_notification_pixels_about"):
            assert strings.count(f'"{key}" =') == 1, (language, key)


def test_pixels_require_custom_popups_and_keep_the_native_preference():
    choice = method(SYSTEM, "bool System::useNativeNotifications()")
    assert "nativeEnforced()" in choice
    assert "settings.nativeNotifications() && !settings.notificationPixels()" in choice
    assert "Platform::Notifications::Supported()" in choice
    assert "useNativeNotifications()" in method(SYSTEM, "void System::setManager(")
    controls = method(source("settings/sections/settings_notifications.cpp"),
                      "void BuildSystemIntegrationAndAdvancedSection(")
    assert controls.index("nativeEnforced()") < controls.index('u"notifications/pixels"')
    assert "createManager()" in controls and "ChangeType::ViewParams" in controls
    assert "saveSettingsDelayed()" in controls
    pixels = controls.split("pixels->toggledChanges(", 1)[1].split("pixels->lifetime()", 1)[0]
    assert "setNotificationPixels(checked)" in pixels
    assert "setNativeNotifications" not in pixels
    native = controls.split("native->toggledChanges(", 1)[1].split("native->lifetime()", 1)[0]
    assert native.index("setNotificationPixels(false)") < native.index("setNativeNotifications(")


def test_hover_never_restores_redacted_text_or_account_name():
    options = method(SYSTEM, "Manager::DisplayOptions Manager::getNotificationOptions(")
    assert all(term in options for term in (
        "passcodeLocked()", "ManagerType::Native", "notificationPixels()", "forceHideDetails()"))
    native = method(SYSTEM, "void NativeManager::doShowNotification(")
    display = method(POPUP, "void Notification::updateNotifyDisplay()")
    for path in (native, display):
        assert "fullTitle = options.hideNameAndPhoto" in path
    hidden = display.split("if (composeText)", 1)[1].split("\n\t\t} else {", 1)[1]
    assert "_textCache = Ui::Text::String();" in hidden
    assert "_textRect = QRect();" in hidden
    assert "spoilerLoginCode = options.spoilerLoginCode" in display
    assert "if (!_textCache.isEmpty())" in method(POPUP, "void Notification::repaintText(")


def test_mask_is_exclusive_cached_and_invalidated():
    state = method(POPUP, "bool Notification::concealPreview()")
    assert "!_mouseOver || !_history" in state and "notificationPixels()" in state
    for hook, value in (("enter", "true"), ("leave", "false")):
        body = method(POPUP, f"void Notification::{hook}EventHook(")
        assert body.index("_mouseOver = " + value) < body.index("update();")
    paint = method(POPUP, "void Notification::paintEvent(")
    masked, revealed = paint.split("if (concealed)", 1)[1].split("\n\t} else {", 1)
    assert "_mosaic.isNull()" in masked and "NotificationMosaic(_cache)" in masked
    assert "SmoothPixmapTransform, false" in masked and "p.drawImage(frame, _mosaic)" in masked
    assert paint.count("p.drawImage(0, 0, _cache)") == 1
    assert "p.drawImage(0, 0, _cache)" in revealed
    for name in ("updateNotifyDisplay", "updatePeerPhoto", "repaintText"):
        assert "_mosaic = QImage();" in method(POPUP, f"void Notification::{name}(")
    assert "concealPreview()" in method(POPUP, "void Notification::customEmojiCallback(")


if __name__ == "__main__":
    for name, value in list(globals().items()):
        if name.startswith("test_") and callable(value):
            value()
    print("ok")
