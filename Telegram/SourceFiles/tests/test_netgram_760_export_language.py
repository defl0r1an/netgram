"""Source checks for the 7.6 export and language integrations."""
from pathlib import Path
import re


SRC = Path(__file__).resolve().parents[1]


def source(path):
    return (SRC / path).read_text(encoding="utf-8")


def method(text, signature):
    return text.split(signature, 1)[1].split("\n}", 1)[0]


def ordered(text, *parts):
    for part in parts:
        assert part in text, part
        text = text.split(part, 1)[1]


def test_export_profile_keeps_the_legacy_prefix_and_optional_topic():
    storage = source("storage/storage_account.cpp")
    write = method(storage, "void Account::writeExportSettings(")
    assert "!settings.hasDateLimits()" in write.split("ClearKey(", 1)[0]
    ordered(write, "settings.singlePeer.match(",
            "data.stream << qint32(settings.singlePeerDateRange.from)",
            "data.stream << qint32(settings.singlePeerDateRange.till)",
            "if (settings.onlySingleTopic())",
            "data.stream << qint32(settings.singleTopicRootId)",
            "data.stream << settings.singleTopicTitle", "writeEncrypted(")
    read = method(storage, "Export::Settings Account::readExportSettings()")
    ordered(read, "singlePeerFrom = 0, singlePeerTill = 0",
            "if (!file.stream.atEnd())", "file.stream >> singlePeerType",
            "if (!file.stream.atEnd())", "file.stream >> singlePeerFrom >> singlePeerTill",
            "result.singlePeerDateRange = {", "std::max(singlePeerFrom, qint32(0))",
            "std::max(singlePeerTill, qint32(0))",
            "if (!file.stream.atEnd())", "file.stream >> result.singleTopicRootId",
            "if (!file.stream.atEnd())", "file.stream >> result.singleTopicTitle",
            "file.stream.status() == QDataStream::Ok && result.validate()")
    for peer in ("User", "Chat", "Channel"):
        assert f"case kSinglePeerType{peer}Old:" in read
        assert f"case kSinglePeerType{peer}:" in read
    validate = method(source("export/export_settings.cpp"), "bool Settings::validate()")
    assert "singleTopicRootId < 0" in validate
    assert "singlePeer.type() != mtpc_inputPeerChannel" in validate
    assert "!singlePeerDateRange.valid()" in validate


def test_export_range_follows_the_selected_target():
    view = source("export/view/export_view_settings.cpp")
    target = method(view, "void SetExportTarget(")
    ordered(target, "previous != ReadPeerId(self, state.singlePeer)",
            "settings.singleTopicRootId != state.singleTopicRootId",
            "settings.singlePeerDateRange = {};", "settings.singlePeer = state.singlePeer;",
            "settings.singleTopicRootId = state.singleTopicRootId;",
            "settings.singleTopicTitle = state.singleTopicTitle;")
    assert "addLimitsLabel(container);" in method(view, "void SettingsWidget::setupFullExportOptions(")
    assert "WithExportTime(date, *toSave)" in view
    panel = source("export/view/export_view_panel_controller.cpp")
    assert "singlePeerDateRange = {}" not in method(panel, "void ResolveSettings(")
    ordered(method(panel, "void SuggestBox::prepare()"), "readExportSettings()",
            "settings.singlePeer,", "settings.singleTopicRootId,", "settings.singleTopicTitle")


def test_counting_filtering_and_downloads_share_the_same_interval():
    api = source("export/export_api_wrap.cpp")
    counts = source("export/data/export_message_counts.cpp")
    settings = source("export/export_settings.h")
    assert "singlePeerDateRange.hasLimits()" in settings
    assert "settings.singlePeerDateRange.contains(date)" in counts
    assert "CountToDate(" in api and "MessageDateLimits::Ignore" in api
    assert "offsetDate ? 0 : offsetId" in api
    assert "onlyMyMessages || settings.onlySinglePeer()" in api
    ordered(method(api, "void ApiWrap::startMessagesSlice("),
            "largestIdPlusOne = slice.list.back().id + 1", "std::erase_if(",
            "Data::SkipMessageByDate(", "resumeMessagesSlice()")
    for path in (SRC / "export").rglob("*"):
        if path.suffix in (".h", ".cpp"):
            assert not re.search(r"\bsinglePeer(From|Till)\b", path.read_text(encoding="utf-8")), path


def test_local_languages_are_immediately_usable_and_search_survives_reload():
    box = source("boxes/language_box.cpp")
    loader = method(source("boxes/language_list_loader.cpp"), "void LoadLanguageList(")
    section = source("settings/sections/settings_language.cpp")
    assert "Local::readRecentLanguages()" in method(box, "PrepareLists() {")
    assert "switchToLanguage(language)" in box
    assert "Ui::show(Box<LanguageBox>(controller, highlightId))" in method(box, "void LanguageBox::Show(")
    ordered(loader, "const auto local = show();", "manager.languageList().empty()",
            "manager.languageListChanged()", "manager.languageListFailed()",
            "rows->detachRows();", "local->deleteLater();", "show();",
            "tr::lng_bot_download_retry()", "manager.requestLanguageList();")
    assert "list->filter(select->getQuery())" in box
    assert "list->filter(_search->query())" in section
    for key in ("show-button", "translate-chats", "do-not-translate", "platform"):
        assert f'"language/{key}"' in box and f'"language/{key}"' in section


def test_news_and_chat_translation_use_the_chosen_provider():
    box = source("boxes/language_box.cpp")
    tracker = source("history/view/history_view_translate_tracker.cpp")
    setup = method(tracker, "void TranslateTracker::setup()")
    assert "settings.setTranslationProvider(" in box
    assert "Core::kTranslateButtonChosenKey" in box
    ordered(setup, "translateChatEnabledValue()", "Flag::TranslatedTo", "newsTranslateTo()",
            "Tracking::News", "Tracking::Chat", "translationProviderChanges(", "resetProvider()")
    ordered(method(tracker, "void TranslateTracker::resetProvider()"),
            "cancelToRequest()", "cancelSentRequest()", "Ui::CreateTranslateProvider(",
            "return ref();", "invalidateTranslations()")
    assert "clear(migrated)" in tracker
    assert "TranslationSwitch data" in tracker
    assert "_trackingLanguage" not in tracker


if __name__ == "__main__":
    for name, value in list(globals().items()):
        if name.startswith("test_") and callable(value):
            value()
    print("ok")
