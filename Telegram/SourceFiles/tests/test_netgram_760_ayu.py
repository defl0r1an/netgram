"""Source guards for the AyuGram changes integrated with Telegram 7.6.0."""
from pathlib import Path
import re


SRC = Path(__file__).resolve().parents[1]
VIEW = "history/view/"
CONTROLS = VIEW + "controls/"


def source(path):
    return (SRC / path).read_text(encoding="utf-8")


def method(text, signature):
    return text.split(signature, 1)[1].split("\n}", 1)[0]


def test_round_video_marks_read_only_once_per_stream():
    player = source("media/player/media_player_instance.cpp")
    assert "bool viewOnceRead = false;" in player
    frame = player.split("}, [&](UpdateVideo) {", 1)[1].split("}, [&](PreloadedAudio)", 1)[0]
    assert "!data->streamed->viewOnceRead" in frame
    assert "&& IsViewOnceRound(data->streamed->id)" in frame
    assert frame.index("viewOnceRead = true;") < frame.index("markMediaRead(document)")
    assert "document->isVideoMessage() && !IsViewOnceRound(audioId)" in player


def test_rewritten_draft_link_is_preferred_over_heuristic():
    processor = source(CONTROLS + "history_view_webpage_processor.cpp")
    candidate = method(processor, "QString CloudLinkCandidate(")
    assert candidate.index("later.contains(url)") < candidate.index("getBetterLinkPreview(link)")
    assert candidate.index("getBetterLinkPreview(link) == url") < candidate.index("links.size() == 2")
    check = method(processor, "void WebpageProcessor::checkPreview()")
    assert "CloudLinkCandidate(_links, first, _draft.url)" in check
    assert "getBetterLinkPreview(later) == _draft.url" in check


def test_message_shot_uses_the_initiating_window():
    shot = source("ayu/features/message_shot/message_shot.cpp")
    assert "tryResolveWindow()" not in shot
    assert "widget->controller()" in shot
    assert "crl::guard(widget.get(), std::move(clearSelected))" in shot
    assert "controller->show(std::move(box))" in shot
    widget = method(source("history/history_widget.cpp"), "void HistoryWidget::messageShotSelected()")
    assert re.search(r"MessageShot::Wrapper\(\s*_list\.data\(\),\s*controller\(\),", widget)
    assert "crl::guard(this," in widget
    assert "_config.controller->show(" in source("ayu/ui/boxes/message_shot_box.cpp")


def test_single_visible_folder_and_undo_preserve_local_tail():
    data = source("data/data_chat_filters.cpp")
    fallback = method(data, "bool SyncAllChatsFolder(")
    assert "list.empty() || !hide" in fallback
    assert "hide && list.size() > 1" in fallback
    assert "tabsDirty = true" in fallback
    assert "!_list.empty() && _list.front().id()" in method(data, "bool ChatFilters::has()")
    for action in ("received", "set", "remove", "removeTemporarily", "finishRemoval", "refreshLocal"):
        assert "SyncAllChatsFolder(_list, _tabsDirty)" in method(data, f"ChatFilters::{action}("), action
    received = method(data, "void ChatFilters::received(")
    assert "removed.take(parsed.id())" in received
    assert "begin(_list) + serverCount()" in received
    assert "std::min(*restoreAt, serverCount())" in method(data, "void ChatFilters::finishRemoval(")
    assert "hideAllChatsFolder()" in method(data, "void ChatFilters::moveAllToFront()")
    strip = source("ui/widgets/chat_filters_tabs_strip.cpp")
    assert "wrap->toggle(filters->has()," in strip
    assert "list.size() && !list[0].id()" in strip


def test_archive_undo_does_not_reset_a_custom_tab_on_acknowledgement():
    archive = method(source("dialogs/dialogs_archive.cpp"), "void ArchiveChats(")
    assert "toggleHistoriesArchived(restore, false, done)" in archive
    toggle = method(source("apiwrap.cpp"), "void ApiWrap::toggleHistoriesArchived(")
    callbacks, local = toggle.split("}).afterRequest(after).send();", 1)
    assert "activeWindow()" not in callbacks and "setActiveChatsFilter(" not in callbacks
    before, after = local.split("move(history, archived);", 1)
    assert "if (!archived && AyuSettings::getInstance().hideAllChatsFolder())" in before
    assert "&& &controller->session() == _session.get()" in before
    assert "&& controller->openedFolder().current()" in before
    assert "leaveArchive = base::make_weak(controller)" in before
    assert after.index("if (leaveArchive)") < after.index("leaveArchive->setActiveChatsFilter(")
    assert "chatsFilters().defaultId()" in after


def test_reactions_refreshed_when_visibility_changes():
    widget = source(VIEW + "history_view_list_widget.cpp")
    changes = widget.split("FiltersCacheController::updates()", 1)[1].split("}, lifetime());", 1)[0]
    assert changes.index("view->refreshReactions();") < changes.index("view->setPendingResize();")
    reactions = source(VIEW + "reactions/history_view_reactions.cpp")
    inline = method(reactions, "InlineListData InlineListDataFromMessage(")
    assert inline.index("result.recent[id] = item->reactionParticipants(id)") < inline.index(
        "FiltersController::isBlocked(peer)")
    assert "if (j == end(result.recent))" in inline


def test_compose_geometry_and_forwarding():
    compose = source(CONTROLS + "history_view_compose_controls.cpp")
    assert re.search(r"_scheduled = nullptr;\s*updateControlsGeometry\(_wrap->size\(\)\);", compose)
    geometry = method(compose, "void ComposeControls::updateControlsGeometry(")
    for check in ("_agentPill", "_replaceMedia.get()", "showAttachButtonInMessageField()",
                  "attachButton->moveToLeft(", "left += attachButton->width()"):
        assert check in geometry, check
    widget = method(source("history/history_widget.cpp"), "void HistoryWidget::updateSendRestriction()")
    assert widget.index("AyuForward::isForwarding") < widget.index("_sendRestrictionKey = key")
    assert 'u":forward:%1"_q' in widget and "boostsToLift" in widget


def test_voice_confirmations_keep_shapes_and_transcription():
    record = source(CONTROLS + "history_view_voice_record_bar.cpp")
    direct = method(record, "void VoiceRecordBar::stopRecording(")
    preview = method(record, "void VoiceRecordBar::requestToSendWithOptions(")
    for flow in (direct, preview):
        for check in ("generation != _sendGeneration", "roundConfirmation()", "voiceConfirmation()",
                      ".clearVoiceDraft = clear,", ".outdated =", ".transcription = std::move(*transcription)", "data.shapes"):
            assert check in flow, check
    assert "!data.content.isEmpty()" in direct and "resolve && !_resume.tailLost" in direct
    assert "*deleted || *outdated" in preview and "VoiceTranscription(_recognizer, liveText)" in preview
    button = source(VIEW + "history_view_transcribe_button.cpp")
    assert button.index('InterceptClientEvent(u"transcribe"_q') < button.index("return transcribes.toggle(item);")
    item = method(source("history/history_item.cpp"), "void HistoryItem::setText(")
    assert item.index("RemoveComponents(HistoryMessageTranscription::Bit())") < item.index("detectTextLinks(")
    assert "filterZalgo(" in item and "applyLocalPremiumEmoji(" in item


def test_plain_layout_does_not_alias_deletion_flags():
    header = source(VIEW + "history_view_bottom_info.h")
    flags = method(header, "enum class Flag : uint32 {").split("};", 1)[0]
    values = [int(value, 16) for value in re.findall(r"=\s*(0x[0-9a-fA-F]+)", flags)]
    assert len(set(values)) == len(values)
    for flag in ("NameLine", "FullDate", "AyuDeleted", "AyuBurnt", "DeletedBySender"):
        assert flag in flags, flag
    info = source(VIEW + "history_view_bottom_info.cpp")
    assert "item->isDeletedBySender() && !item->isDeleted()" in info
    assert "Flag::NameLine" in info and "editedIconWidth(_compactDate)" in info
    message = source(VIEW + "history_view_message.cpp")
    assert "!bubbleless() && !AyuFeatures::MessageShot::isTakingShot()" in message
    assert "plainHeaderHeight()" in message and "plainFooterHeight()" in message


def test_plain_file_preview_matches_click_target():
    document = source(VIEW + "media/history_view_document.cpp")
    optimal = method(document, "QSize Document::countOptimalSize(")
    assert "_textPreview.maxWidth() + rect::m::sum::h(padding)" in optimal
    current = method(document, "QSize Document::countCurrentSize(")
    assert "newWidth - rect::m::sum::h(padding)" in current
    assert "if (!_parent->bubbleless())" in current
    draw = method(document, "void Document::draw(\n")
    assert ".position = { padding.left(), captiontop }" in draw
    hit = method(document, "TextState Document::textState(\n")
    assert "const auto previeww = width - rect::m::sum::h(padding);" in hit
    assert "point - QPoint(padding.left(), bottom)" in hit


def test_custom_switch_press_is_separate_from_checked_state():
    plugins = source("netgram/plugins/plugins_ui.cpp")
    notifications = source("settings/sections/settings_notifications.cpp")
    plugin = method(plugins, "class PwToggle final")
    split = method(notifications, "class SplitToggleButton final")
    for button in (plugin, split):
        state = button.split("void onStateChanged(", 1)[1].split("\n\t}", 1)[0]
        assert "setOver(false, StateChangeSource::ByHover)" in button
        assert button.count("setPressed(") == 1
        assert "_view.setPressed(isDown()" in state and "&& !isDisabled()" in state
        assert "source == StateChangeSource::ByPress" in state
        assert "source == StateChangeSource::ByHover && isOver()" in state
        assert "setChecked(" not in state
    assert "Ui::SettingsButton::onStateChanged(was, source)" in split
    assert "Ui::SettingsButton::paintEvent(e)" in split
    assert "toggle->checkView()" in method(notifications, "SplitToggle SetupSplitToggle(")
    assert "checkView->setClock(" in notifications


def test_clear_deleted_messages_includes_detached_topic_items_only_when_selected():
    menu = source("ayu/ui/context_menu/context_menu.cpp")
    clear = method(menu, "Fn<void()> ClearDeletedMessagesHandler(")
    assert "->blocks" not in clear
    assert clear.index("AyuMessages::clearDeletedMessages(peer, topicId);") < clear.index(
        "peer->owner().history(peer)->destroyDeletedMessages(")
    assert "MsgId(topicId)" in clear
    assert "void destroyDeletedMessages(MsgId topicRootId);" in source("history/history.h")
    purge = method(source("history/history.cpp"), "void History::destroyDeletedMessages(")
    assert "for (const auto &message : _items)" in purge and "mainView()" not in purge
    assert "message->isDeleted()" in purge and "isDeletedBySender()" not in purge
    assert "(!topicRootId || message->topicRootId() == topicRootId)" in purge
    assert purge.index("toDestroy.push_back(message.get());") < purge.index(
        "owner().notifyItemsAboutToBeDestroyed(toDestroy);") < purge.index("item->destroy();")


def test_forwarded_voice_caption_and_ephemeral_reply():
    sync = source("ayu/features/forward/ayu_sync.cpp")
    args = source("storage/localimageloader.h").split("struct VoiceArgs {", 1)[1].split("};", 1)[0]
    assert "TextWithTags caption;" in args and "HistoryTranscription transcription;" in args
    for sender in (sync, source("apiwrap.cpp")):
        init = sender.split("FileLoadTask::VoiceArgs{", 1)[1].split("}", 1)[0]
        names = re.findall(r"\.(\w+)\s*=", init)
        positions = [args.index(" " + name + ";") if " " + name + ";" in args
                     else args.index(" " + name + " =") for name in names]
        assert positions == sorted(positions) and len(positions) == len(set(positions))
    voice = method(sync, "void sendVoiceSync(")
    assert ".duration = duration," in voice and ".caption = message.textWithTags" in voice
    load = method(source("storage/localimageloader.cpp"), "FileLoadTask::FileLoadTask(VoiceArgs &&args)")
    assert "_waveform(std::move(args.waveform))" in load
    assert "_shapes(std::move(args.videoSource.shapes))" in load
    assert "_caption(std::move(args.caption))" in load
    assert "_transcription(std::move(args.transcription))" in load
    rich = method(sync, "bool sendRichMessageSync(")
    assert rich.index("StripEphemeralReply(sending);") < rich.index("if (sending.replyTo)")
    assert "sending.mtpReplyTo()" in rich


if __name__ == "__main__":
    for name, value in list(globals().items()):
        if name.startswith("test_") and callable(value):
            value()
    print("ok")
