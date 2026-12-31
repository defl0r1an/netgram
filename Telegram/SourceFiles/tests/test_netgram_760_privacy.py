"""Source guards for the 7.6.0 read policy and delayed reports."""
from pathlib import Path


SRC = Path(__file__).resolve().parents[1]


def source(name):
    return (SRC / name).read_text(encoding="utf-8")


def body(name, signature):
    return source(name).split(signature, 1)[1].split("\n}", 1)[0]


def test_policy_is_session_specific_and_reactive():
    privacy = "netgram/chat_privacy.cpp"
    by_id = body(privacy, "bool SendRead(not_null<Main::Session*>")
    assert "peerId && Resolve(" in by_id
    assert "session->settings().chatRules(peerId).read" in by_id
    assert "AyuSettings::ghost(session).sendReadMessages()" in by_id
    assert "session->data()" not in by_id  # Outbox restored before peer cache.
    changes = body(privacy, "rpl::producer<> ReadPolicyChanges(")
    assert "useGlobalGhostModeValue(" in changes
    assert "sendReadMessagesValue()" in changes
    assert "flatten_latest()" in changes
    assert "chatReadRulesChanges()" in changes
    assert "skip(1)" in changes


def test_explicit_ratings_and_passive_feed_events():
    feed = "api/api_feed_events.cpp"
    allowed = body(feed, "bool CanSendFeedEvent(")
    assert "FeedAction::LikePost" in allowed and "FeedAction::HidePost" in allowed
    assert allowed.index("return true;") < allowed.index("SendRead(event.peer)")
    assert "event.contextPeer" in allowed and allowed.count("SendRead(") == 2
    visits = source("history/view/history_view_visit_actions.cpp")
    assert ".contextPeer = item->history()->peer->id" in visits
    assert ".contextPeer = place->id" in visits
    add = body(feed, "void FeedEvents::add(")
    assert add.index("CanSendFeedEvent(event)") < add.index("_listViews.emplace(")
    timed = body(feed, "void FeedEvents::addTimed(")
    assert timed.index("CanSendFeedEvent(event)") < timed.index("hold(event,")
    assert timed.index("drop(id)") < timed.rindex("CanSendFeedEvent(event)") < timed.index("push(")
    assert "CanSendFeedEvent(event)" in body(feed, "uint64 FeedEvents::hold(")


def test_outbox_restore_resend_and_rule_changes():
    feed = "api/api_feed_events.cpp"
    restore = body(feed, "FeedEvents::FeedEvents(")
    assert "events.append(held)" in restore and "_pending" not in restore
    assert restore.index("IsRating(event)") < restore.index("EventEnd(event) > oldest") < restore.index(
        "_ratings.push_back(")
    assert restore.index("WriteOrClear(local, kOutboxPref, _ratings)") < restore.index(
        "local.clearPref(kHeldPref)")
    assert "ReadPolicyChanges(" in restore and "discardPassiveEvents();" in restore
    reset = body(feed, "void FeedEvents::discardPassiveEvents(")
    for check in ("cancel()", "_timed.clear()", "_pending.clear()", "IsRating(", "writeOutbox()"):
        assert check in reset, check
    assert "_ratings.clear()" not in reset and "_held.clear()" not in reset
    assert "SendRead(" in body(feed, "void FeedEvents::prune(")
    send = body(feed, "void FeedEvents::send(")
    assert send.index("prune()") < send.index("MTPmessages_ReportFeedEvents(")


def test_passive_views_stay_in_memory_and_undo_still_works():
    feed = "api/api_feed_events.cpp"
    outbox = body(feed, "void FeedEvents::writeOutbox(")
    assert "kOutboxPref, _ratings)" in outbox and "_pending" not in outbox
    held = body(feed, "void FeedEvents::saveHeld(")
    assert held.index("if (IsRating(event))") < held.index("events.push_back(event)") < held.index("kHeldPref")
    push = body(feed, "void FeedEvents::push(")
    assert push.index("if (IsRating(event))") < push.index("sendRating(event)") < push.index("save();")
    assert push.index("_pending.push_back(") < push.index("_timer.callOnce(")
    release = body(feed, "void FeedEvents::release(")
    assert release.index("_held.take(id)") < release.index("saveHeld();") < release.index("push(")
    drop = body(feed, "void FeedEvents::drop(")
    assert drop.index("_held.remove(id)") < drop.index("saveHeld();")
    assert "push(" not in drop


def test_disallowed_intervals_are_not_reported():
    tracker = "history/view/history_view_read_metrics_tracker.cpp"
    read = body(tracker, "std::optional<FullMsgId> ReadSource(")
    assert "SendRead(place)" in read and "SendRead(from)" in read
    collect = body(tracker, "ReadMetricsTracker::ReadMetricsTracker(")
    assert "ReadPolicyChanges(" in collect and "_tracked.clear()" in collect
    metrics = "api/api_read_metrics.cpp"
    add = body(metrics, "void ReadMetrics::add(")
    assert add.index("SendRead(peer)") < add.index("_pending[peer]")
    init = body(metrics, "ReadMetrics::ReadMetrics(")
    assert "ReadPolicyChanges(" in init and "_requests.clear()" in init
    assert "SendRead(" in body(metrics, "void ReadMetrics::prune(")
    send = body(metrics, "void ReadMetrics::send(")
    assert send.index("prune()") < send.index("MTPmessages_ReportReadMetrics(")
    assert "SendRead(peer)" in send  # Flood retry.
    dialogs = "dialogs/dialogs_inner_widget.cpp"
    assert "SendRead(history->peer)" in body(dialogs, "InnerWidget::listViewRows()")
    assert "_listViews->moved();" in body(dialogs, "ReadPolicyChanges(&session())")


def test_news_cursor_cannot_skip_a_protected_channel():
    api = "api/api_news_feed.cpp"
    allowed = body(api, "bool NewsReadMark::maySend(")
    assert "channels.contains(till.fullId.peer)" in allowed
    assert "ranges::all_of(channels" in allowed and "SendRead(_session, id)" in allowed
    assert "!maySend(till, channels)" in body(api, "void NewsReadMark::read(")
    send = body(api, "void NewsReadMark::send(")
    assert send.index("!maySend(") < send.index("MTPfeed_ReadFeed(")
    reset = body(api, "NewsReadMark::NewsReadMark(")
    assert reset.index("_sent = Read();") < reset.rindex("dropPending();")
    news = "dialogs/dialogs_news_list.cpp"
    seen = body(news, "void NewsList::markSeen(")
    assert seen.index("SendRead(") < seen.index("_seenItems.emplace(")
    advance = body(news, "void NewsList::readSeen(")
    assert advance.index("SendRead(") < advance.index("barrier = position")
    assert "UserDataFlag::Premium" in body(api, "bool NewsAvailable(")
    assert "PeerPremiumValue(session->user())" in body(api, "rpl::producer<bool> NewsAvailableValue(")


def test_music_respects_context_and_retries():
    music = "media/player/media_player_listen_tracker.cpp"
    allowed = body(music, "bool CanReportListen(")
    assert "contextId" in allowed and "SendRead(&document->session(), contextId.peer)" in allowed
    update = body(music, "void MusicListenTracker::update(")
    assert "_contextId != contextId" in update and "ReadPolicyChanges(" in update
    assert update.index("CanReportListen(") < update.index("_document = document;")
    report = body(music, "void MusicListenTracker::report(")
    assert report.index("CanReportListen(") < report.index("MTPmessages_ReportMusicListen(")
    assert report.index("FILE_REFERENCE_") < report.rindex("CanReportListen(") < report.index("refreshFileReference(")


def test_delayed_views_never_promote_a_private_lookup():
    views = "api/api_views.cpp"
    schedule = body(views, "void ViewsManager::scheduleIncrement(")
    assert schedule.index("SendRead(peer)") < schedule.index("j->second.readOnly") < schedule.index(
        "ids.emplace(item->id)")
    revoke = body(views, "ViewsManager::ViewsManager(")
    assert "ReadPolicyChanges(_session)" in revoke and "pending.disableIncrement()" in revoke
    assert "sent.empty() || Netgram::Privacy::SendRead(i->first)" in revoke
    assert revoke.index("_api.request(i->second.id).cancel()") < revoke.index(
        "readOnly.merge(sent.begin(), sent.end())") < revoke.index("_incrementRequests.erase(i)")
    convert = body(views, "void ViewsManager::PendingViews::disableIncrement(")
    assert convert.index("readOnly.merge(counted.begin(), counted.end())") < convert.index("counted.clear()")
    dispatch = body(views, "void ViewsManager::viewsIncrement(")
    assert dispatch.index("SendRead(i->first)") < dispatch.index("pending.disableIncrement()")
    assert "increment = allowed && pending.readOnly.empty()" in dispatch
    assert "increment ? pending.counted : pending.readOnly" in dispatch
    assert "MTP_bool(increment)" in dispatch and ".counted = increment ?" in dispatch
    done = body(views, "void ViewsManager::done(")
    assert done.index("_incrementRequests.erase(i)") < done.index("ids.size() == v.size()")


def test_pending_music_report_can_be_revoked_while_offline_or_refreshing():
    music = "media/player/media_player_listen_tracker.cpp"
    update = body(music, "void MusicListenTracker::update(")
    assert "_session = base::make_weak(&document->session())" in update
    report = body(music, "void MusicListenTracker::report(")
    assert report.index("base::take(_session)") < report.index("!session || !document")
    subscribe = report.split("ReadPolicyChanges(session.get())", 1)[1].split("}, pending->lifetime)", 1)[0]
    assert "std::weak_ptr<PendingListen>(pending)" in report
    assert "weak.lock()" in subscribe and "pending" not in subscribe
    assert subscribe.index("SendRead(session.get(), contextId.peer)") < subscribe.index(
        "state->cancelled = true") < subscribe.index("request(id).cancel()")
    send = report.split("const auto send =", 1)[1]
    assert send.index("!session || pending->cancelled") < send.index("pending->requestId = session->api().request(")
    refresh = send.split("refreshFileReference(", 1)[1]
    assert refresh.index("session && !pending->cancelled") < refresh.index("document->fileReference()") < refresh.index(
        "resend(resend)")


def test_sdk_blocks_sim_methods_and_global_feed_cursor():
    plugin = "netgram/plugins/plugins.cpp"
    methods = source("mtproto/scheme/api.tl").split("---functions---")[-1]
    sim = {line.split("#", 1)[0].replace(".", "_") for line in methods.splitlines()
           if line.startswith("account.") and "Sim" in line.split("#", 1)[0]}
    assert {"account_confirmSimBind", "account_confirmSimBindNative", "account_reportSimState"} <= sim
    denied = body(plugin, "bool SandboxRequestAllowed(")
    for method in sim | {"feed_readFeed", "messages_reportFeedEvents",
                         "messages_reportReadMetrics", "messages_reportMusicListen"}:
        assert f"mtpTypeId(mtpc_{method})" in denied, method
    assert "mtpc_feed_likePost" not in denied and "mtpc_feed_dislikePost" not in denied
    raw = body(plugin, "PyObject *NativeSendRawRequest(")
    for guard in ("!SandboxRequestAllowed(primes)", "!ActivityRequestAllowed(session, primes)"):
        assert raw.index(guard) < raw.index("session->api().request(")


def test_sdk_status_checks_the_active_session_in_both_paths():
    plugin = "netgram/plugins/plugins.cpp"
    status = body(plugin, "bool StatusRequestAllowed(")
    assert "return offline || AyuSettings::ghost(session).sendOnlinePackets();" in status
    typed = body(plugin, "bool ActivityRequestAllowed(").split("case mtpc_account_updateStatus:", 1)[1]
    assert typed.index("primes.size() != 2") < typed.index("mtpTypeId(primes[1])")
    assert "offline == mtpc_boolTrue || offline == mtpc_boolFalse" in typed
    assert "StatusRequestAllowed(session, offline == mtpc_boolTrue)" in typed
    legacy = body(plugin, "PyObject *NativeSendRequest(").split('name == u"account_updateStatus"_q', 1)[1]
    assert 'name == u"updateStatus"_q' in legacy and 'params.value(u"offline"_q).toBool()' in legacy
    assert legacy.index("!StatusRequestAllowed(session, offline)") < legacy.index("return 0;") < legacy.index(
        "MTPaccount_UpdateStatus(")


def test_sdk_story_receipts_need_story_consent_and_no_chat_veto():
    typed = body("netgram/plugins/plugins.cpp", "bool ActivityRequestAllowed(")
    for method in ("stories_readStories", "stories_incrementStoryViews"):
        assert typed.index(f"case mtpc_{method}:") < typed.index("default:")
        assert typed.index("IsLoginCodeChat(peer)") < typed.index(f"method == mtpc_{method}")
    assert "AyuSettings::ghost(session).sendReadStories()" in typed
    assert "&& Netgram::Privacy::SendRead(peer, true)" in typed
    by_peer = body("netgram/chat_privacy.cpp", "bool SendRead(not_null<PeerData*>")
    assert "Resolve(Get(peer).read, passthrough || ghost.sendReadMessages())" in by_peer


if __name__ == "__main__":
    for name, value in list(globals().items()):
        if name.startswith("test_") and callable(value):
            value()
    print("ok")
