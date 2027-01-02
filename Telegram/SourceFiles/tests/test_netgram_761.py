"""Regression checks for the 7.6.1 port. Exercise runtime paths in the CI preflight."""
from pathlib import Path
import re


SRC = Path(__file__).resolve().parents[1]
VIEW = "history/view/"
IMPL = "ayu/features/translator/implementations/"


def source(path):
    return (SRC / path).read_text(encoding="utf-8")


def method(text, signature):
    return re.split(r"^\}$", text.split(signature, 1)[1], maxsplit=1, flags=re.M)[0]


def before(text, guard, operation):
    assert text.index(guard) < text.index(operation), (guard, operation)


def test_shared_declarations_are_unique_after_merge():
    header = source("data/data_document.h")
    document = source("data/data_document.cpp")
    item = source("history/history_item.h")
    assert header.count("int32 dcId() const;") == 1
    assert document.count("int32 DocumentData::dcId() const {") == 1
    assert item.count("void applyTTL(TimeId destroyAt);") == 1
    assert "void applyTTL(const MTPDmessage &data);" in item
    assert "void applyTTL(const MTPDmessageService &data);" in item


def test_secret_messages_never_cross_plugin_bridge():
    bridge = source("netgram/plugins/plugins.cpp")
    for start, sink in [
        ("ComposeField *ActiveComposeField()", "return &field;"),
        ("AllHistories(", "result.push_back(history);"),
        ("void SendFromPlugin(", "auto message ="),
        ("SendResult OnSendMessage(", "CurrentDialog ="),
        ("QJsonObject MessageToJson(not_null<HistoryItem*> item) {", "originalText()"),
        ("void NotifyNewMessage(", "RememberLoginCode(item);"),
        ("bool InterceptClientEvent(", "MessageToJson(item)"),
        ("bool InterceptFileOpen(", "MessageToJson(item)"),
        ("std::optional<QString> UiHookText(", 'u"text"_q'),
        ("int64 DialogId(", "peer->asUser()"),
    ]:
        before(method(bridge, start), "isSecretChat()", sink)
    hooks = method(bridge, "std::optional<QString> UiHookText(")
    assert "item->history()->peer->isSecretChat()" in hooks
    assert "peer && peer->isSecretChat()" in hooks
    for start in ("bool InterceptUrl(", "bool InterceptLocalUrl("):
        assert "InSecretChat()" in method(bridge, start)
    assert "peerIsSecretChat(current.contextId().peer)" in bridge
    menus = source("netgram/plugins/plugins_ui.cpp")
    for start in ("void AddMessageMenuItems(", "void AddChatMenuItems(", "void AddProfileMenuItems("):
        before(method(menus, start), "isSecretChat()", "DialogId(")
    wrap = source("apiwrap.cpp")
    before(wrap, "Api::SendSecretText(", "Plugins::OnSendMessage(")
    assert re.search(r'!action.history->peer->isSecretChat\(\)\s*&& Netgram::Plugins::HasUiHook\(u"send_media"', wrap)


def test_encrypted_api_is_reserved_for_client():
    bridge = source("netgram/plugins/plugins.cpp")
    deny = method(bridge, "bool SandboxRequestAllowed(")
    tests = source("tests/prepare_netgram_release_preflight.py")
    schema = source("mtproto/scheme/api.tl").split("---functions---")[-1]
    methods = {
        row.split("#")[0].replace(".", "_")
        for row in schema.splitlines()
        if row.startswith("messages.") and ("InputEncryptedChat" in row or "Encryption#" in row)
    }
    assert len(methods) >= 9
    methods.update({"messages_getDhConfig", "messages_receivedQueue", "updates_getDifference"})
    for name in methods:
        assert f"mtpTypeId(mtpc_{name})" in deny, name
        assert f"mtpc_{name}," in tests, name
    assert "toggleSecretChatsDisabled" in source("settings/sections/settings_active_sessions.cpp")
    assert "data.secretChatsDisabled" in source("settings/sections/settings_session_details.cpp")


def test_no_retention_or_custom_export_for_secret_chats():
    archive = method(source("main/main_account_archive.cpp"), "void CollectHistories(")
    before(archive, "!history->peer->isSecretChat()", "seen.emplace(history)")
    privacy = source("netgram/chat_privacy.cpp")
    assert "!peer->isSecretChat()" in method(privacy, "bool SaveDeleted(")
    assert "peer->isSecretChat() ||" in method(privacy, "bool RetentionBlocked(")
    storage = source("ayu/data/messages_storage.cpp")
    for start in ("void addEditedMessage(", "void addDeletedMessage("):
        before(method(storage, start), "isSecretChat()", "map(item, message)")
    shot = source("ayu/features/message_shot/message_shot.cpp")
    before(method(shot, "void WrapperImpl("), "peerIsSecretChat(id.peer)", "ShowMessageShotBox(")
    forward = source("ayu/features/forward/ayu_forward.cpp")
    before(method(forward, "void intelligentForward("), "isSecretChat()", "auto chunks =")
    assert "isSecretChat()" in method(source(VIEW + "history_view_translate_tracker.cpp"), "void TranslateTracker::setup()")


def test_persisted_options_and_geometry():
    header = source("ayu/ayu_settings.h")
    settings = source("ayu/ayu_settings.cpp")
    menu = source("window/window_main_menu.cpp")
    for field, initial in (("centerChat", "false"), ("chatContentWidth", "980"),
                           ("showMoneyInDrawer", "true"), ("showNewsInDrawer", "true"),
                           ("autoRunWidgets", "false")):
        assert f"_{field} = {initial};" in header
        assert f'"{field}", s._{field}.current()' in settings
        assert f's._{field} = j.value("{field}", defaults._{field}.current());' in settings
        ui = "chats" if field == "autoRunWidgets" else "appearance"
        assert f'u"ayu/{field}"' in source(f"ayu/ui/settings/settings_{ui}.cpp")
    before(menu, "settings.showMoneyInDrawer()", "tr::lng_wallet_menu()")
    before(menu, "settings.showNewsInDrawer()", "tr::lng_menu_news()")
    for file in ("history/history_widget.cpp", VIEW + "history_view_chat_section.cpp",
                 VIEW + "history_view_secret_section.cpp"):
        section = source(file)
        for marker in ("ComputeChatContentLayout(", "centerChatChanges()", "chatContentWidthChanges()", "wheelEvent("):
            assert marker in section, (file, marker)
    assert "std::clamp(" in source(VIEW + "history_view_chat_layout.h")


def test_widgets_require_explicit_consent_for_changed_html():
    for path, name, key in [
        (VIEW + "media/history_view_html_widget.cpp", "HtmlWidget", "_realParent->globalId()"),
        ("info/profile/info_profile_bot_widget_page.cpp", "BotWidgetPage", "LookupRunKey(_bot)"),
    ]:
        text = source(path)
        allowed = method(text, f"bool {name}::runAllowed()")
        assert "autoRunWidgets()" in allowed and key in allowed
        assert "QCryptographicHash::hash(_html," in allowed
        start = method(text, f"void {name}::runWidget()")
        assert "allowed.size() >= 128" in start
        assert "QCryptographicHash::hash(" in start
        assert "runAllowed()" in method(text, f"{name}::{name}(")


def test_translator_opt_in_and_no_redirects():
    code = source(IMPL + "microsoft.cpp")
    assert 'https://api.cognitive.microsofttranslator.com/translate"' in code
    assert "CredReadW(" in code and "CredWriteW(" in code and "CredDeleteW(" in code
    assert "CRED_PERSIST_LOCAL_MACHINE" in code
    for forbidden in ("ignoreSslErrors", "okhttp", "QMessageAuthenticationCode", "LOG(("):
        assert forbidden not in code
    before(code, "credentials.key.isEmpty()", "_nam.post(")
    before(code, "QNetworkRequest::ManualRedirectPolicy", "_nam.post(")
    assert 'request.setRawHeader("Ocp-Apim-Subscription-Key", credentials.key)' in code
    assert "TranslationProvider::Microsoft" in source("lang/translate_provider.cpp")
    assert "TranslationProvider::Microsoft" in source("ayu/features/translator/ayu_translator.cpp")
    settings = source("ayu/ui/settings/settings_general.cpp")
    assert "Ui::PasswordInput" in settings and "MicrosoftSettingsBox" in settings
    assert "Provider::forget()" in settings


def test_music_ghost_feed_and_shot_background():
    music = method(source("api/api_sending.cpp"), "void ForwardSavedMusic(")
    before(music, "applyGhostScheduling(action);", "api->sendAction(action);")
    before(music, "applyGhostScheduling(action);", "SendMusicSelectionBatch(")
    news = method(source("api/api_news_feed.cpp"), "void NewsFeed::requestAds(")
    before(news, "disableAds()", "MTPfeed_GetSponsoredMessages(")
    assert "FiltersController::filtered(" in source("dialogs/dialogs_news_list.cpp")
    shot = source("ayu/features/message_shot/message_shot.cpp")
    for token in ("getPersistedBackground()", "controller->currentChatTheme()->background()",
                  "Ui::CacheBackground(", "renderPatternBackground("):
        assert token in shot
    before(method(shot, "void Make("), "if (!showBackground)", "renderBackground(")


if __name__ == "__main__":
    for name, value in list(globals().items()):
        if name.startswith("test_") and callable(value):
            value()
    print("ok")
