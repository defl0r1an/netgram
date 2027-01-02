"""Install the disposable release scenario in the CI checkout."""

from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


def insert_once(text, anchor, insertion):
    if text.count(anchor) != 1:
        raise ValueError(f"Expected one preflight attachment point: {anchor!r}")
    return text.replace(anchor, insertion)


def main():
    plugin_ui = ROOT / "netgram/plugins/plugins_ui.cpp"
    text = plugin_ui.read_text(encoding="utf-8")
    text = insert_once(
        text,
        "\t\t\tif (left <= 0) {\n\t\t\t\tstate->timer.cancel();",
        """			if (left <= 0) {
				Test::Step(u"KPM: warning countdown complete"_q);
				Test::PublishLiveWidget(u"netgram-kpm-allow"_q, confirm);
				state->timer.cancel();""",
    )
    text = insert_once(
        text,
        "namespace Netgram::Plugins {",
        '#include "test/test_widgets.h"\n#include "test/test_log.h"\n\nnamespace Netgram::Plugins {\nstatic QByteArray PreflightHash;\nQByteArray CatalogHashForPreflight() { return PreflightHash; }',
    )
    text = insert_once(
        text,
        "\t\t*installButton = install;",
        """		if (id == u"link_syntax_fixer"_q) {
			Test::PublishLiveWidget(u"netgram-kpm-install"_q, install);
		}
		*installButton = install;""",
    )
    text = insert_once(
        text,
        "\t\t\tconst auto downloading = std::make_shared<bool>(false);",
        """			search->setText(u"link_syntax_fixer"_q);
			const auto downloading = std::make_shared<bool>(false);""",
    )
    text = insert_once(
        text,
        "\t\t\t\t\tbutton->setClickedCallback([=, item = entry] {",
        """					if (entry.id == u"link_syntax_fixer"_q) {
						Test::PublishLiveWidget(u"netgram-kpm-entry"_q, button);
					}
					button->setClickedCallback([=, item = entry] {""",
    )
    text = insert_once(
        text,
        "} // namespace Netgram::Plugins",
        """void OpenCatalogForPreflight(not_null<Window::SessionController*> controller) {
	// Give the actual catalog its own offscreen plugin layer stack. Startup
	// dialogs in the main window must not tear down the consent timer.
	const auto root = controller->lifetime().make_state<Ui::RpWidget>();
	root->resize(1200, 900);
	root->show();
	const auto layers = root->lifetime().make_state<Ui::LayerManager>(root);
	PwShowOverride = layers->uiShow();
	root->lifetime().add([] { PwShowOverride.reset(); });
	Test::Step(u"opened isolated plugin layers"_q);
	static const auto directory = QTemporaryDir();
	const auto path = directory.filePath(u"preflight.kpm"_q);
	auto collection = QFile(path);
	const auto bytes = QByteArray(R"json({"format":"kpm_collection_v2","plugins":["tg://kpm_install?plugin=link_syntax_fixer"]})json");
	if (!directory.isValid() || !collection.open(QIODevice::WriteOnly)
		|| collection.write(bytes) != bytes.size() || !collection.flush()) {
		Test::Step(u"KPM fixture write failed"_q);
		return;
	}
	collection.close();
	Test::Step(u"KPM collection opened"_q);
	ShowInstallBox(controller, path, false);
}

} // namespace Netgram::Plugins""",
    )
    text = insert_once(
        text,
        "state->timer.callEach(1000);",
        """Test::Step(u"KPM: warning countdown started"_q);
		box->lifetime().add([] { Test::Step(u"KPM: warning destroyed"_q); });
		state->timer.callEach(1000);""",
    )
    for anchor, stage in [
        ("if (!CatalogSignatureValid(item)) {", "catalog button activated"),
        ("*downloading = true;", "signature verified"),
        ("*downloading = false;", "download completed"),
        ("ShowInstallBox(strong, path, false, item.hash, item.id);", "file verified and saved"),
        ("ShowUnknownSourcesWarning(strong, [=](bool allowed) {", "warning requested"),
        ("state->confirmed = true;", "warning accepted"),
        ("if (install->isDisabled()) {", "install button activated"),
    ]:
        trace = f'Test::Step(u"KPM: {stage}"_q);\n'
        if stage == "file verified and saved":
            trace += "PreflightHash = item.hash;\n"
        text = insert_once(text, anchor, trace + anchor)
    plugin_ui.write_text(text, encoding="utf-8")
    native = ROOT / "netgram/plugins/plugins.cpp"
    bridge = insert_once(
        native.read_text(encoding="utf-8"),
        "} // namespace Netgram::Plugins",
        """bool CheckActivityForPreflight(not_null<Main::Session*> session, bool allowRead) {
	// Only the classifier is called, no requests are sent.
	const auto peer = mtpPrime(mtpc_inputPeerChannel);
	const auto target = mtpPrime(191049);
	const auto typing = mtpBuffer{ mtpPrime(mtpc_messages_setTyping), 0,
		peer, target, 0, 0, 0, mtpPrime(mtpc_sendMessageTypingAction) };
	const auto read = mtpBuffer{ mtpPrime(mtpc_messages_readHistory),
		peer, target, 0, 0, 0, 10 };
	const auto channel = mtpBuffer{ mtpPrime(mtpc_channels_readHistory),
		mtpPrime(mtpc_inputChannel), target, 0, 0, 0, 10 };
	auto views = mtpBuffer{ mtpPrime(mtpc_messages_getMessagesViews),
		peer, target, 0, 0, 0, mtpPrime(mtpc_vector), 1, 10, mtpPrime(mtpc_boolTrue) };
	const auto counted = ActivityRequestAllowed(session, views);
	views.back() = mtpPrime(mtpc_boolFalse);
	for (const auto method : {
			mtpc_agent_connect,
			mtpc_agent_setModel,
			mtpc_fragment_assignUsername,
			mtpc_account_confirmSimBind,
			mtpc_account_reportSimState,
			mtpc_feed_readFeed,
			mtpc_account_confirmSimBindNative,
			mtpc_messages_getDhConfig,
			mtpc_messages_requestEncryption,
			mtpc_messages_acceptEncryption,
			mtpc_messages_discardEncryption,
			mtpc_messages_setEncryptedTyping,
			mtpc_messages_readEncryptedHistory,
			mtpc_messages_sendEncrypted,
			mtpc_messages_sendEncryptedFile,
			mtpc_messages_sendEncryptedService,
			mtpc_messages_receivedQueue,
			mtpc_messages_reportEncryptedSpam,
			mtpc_messages_uploadEncryptedFile,
			mtpc_updates_getDifference,
			mtpc_messages_reportReadMetrics,
			mtpc_messages_reportFeedEvents,
			mtpc_messages_reportMusicListen }) {
		if (SandboxRequestAllowed(mtpBuffer{ mtpPrime(method) })) {
			return false;
		}
	}
	const auto offline = mtpBuffer{ mtpPrime(mtpc_account_updateStatus),
		mtpPrime(mtpc_boolTrue) };
	return counted == allowRead && ActivityRequestAllowed(session, views)
		&& ActivityRequestAllowed(session, offline)
		&& !ActivityRequestAllowed(session, offline.mid(0, 1))
		&& !ActivityRequestAllowed(session, views.mid(0, 9))
		&& ActivityRequestAllowed(session, typing) != allowRead
		&& ActivityRequestAllowed(session, read) == allowRead
		&& ActivityRequestAllowed(session, channel) == allowRead
		&& !ActivityRequestAllowed(session, typing.mid(0, 4))
		&& !ActivityRequestAllowed(session, mtpBuffer{ mtpPrime(mtpc_messages_readMessageContents) });
}

} // namespace Netgram::Plugins""",
    )
    native.write_text(bridge, encoding="utf-8")
    # Observe the real settings read, before the unauthorised test profile
    # reaches Domain::removePasscodeIfEmpty and resets last-account settings.
    agent = ROOT / "test/test_agent.cpp"
    hook = insert_once(
        agent.read_text(encoding="utf-8"),
        'bool ApplyStartupOverrides() {\n\tif (!Active()) {',
        'void CapturePreferencesForPreflight();\n\nbool ApplyStartupOverrides() {\n\tif (!Active()) {',
    )
    before_scale = '\tconst auto value = qEnvironmentVariable("TDESKTOP_TEST_SCALE");'
    hook = insert_once(hook, before_scale, '\tCapturePreferencesForPreflight();\n' + before_scale)
    agent.write_text(hook, encoding="utf-8")
    overlay = Path(__file__).with_name("netgram_release_preflight.cpp")
    (ROOT / "test/test_scenario.cpp").write_bytes(overlay.read_bytes())


if __name__ == "__main__":
    main()
