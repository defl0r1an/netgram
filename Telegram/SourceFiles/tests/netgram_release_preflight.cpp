// This scenario is copied into test/test_scenario.cpp only in the CI preflight.
#include "test/test_runner.h"
#include "test/test_log.h"
#include "test/test_widgets.h"
#include "ui/abstract_button.h"
#include <QtCore/QFile>
#include <QtCore/QCryptographicHash>
#include "core/application.h"
#include "data/data_channel.h"
#include "data/data_forum.h"
#include "data/data_forum_topic.h"
#include "data/data_session.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "main/main_session_settings.h"
#include "mtproto/config/mtproto_dc_options.h"
#include "mtproto/instance/mtp_instance.h"
#include "netgram/plugins/plugins.h"
#include "window/window_controller.h"

namespace Netgram::Plugins {
QByteArray CatalogHashForPreflight();
void OpenCatalogForPreflight(not_null<Window::SessionController*> controller);
} // namespace Netgram::Plugins

namespace Test {
namespace {

constexpr auto kTopicId = MsgId(101);

void ActivateButton(QWidget *widget) {
	// Offscreen Qt has no real pointer. Invoke the same enabled button callback.
	const auto button = dynamic_cast<Ui::AbstractButton*>(widget);
	Expects(button && ReadButtonState(widget).usable());
	button->clicked(Qt::NoModifier, Qt::LeftButton);
}

void CreateFixtureSession() {
	auto &domain = Core::App().domain();
	if (domain.active().mtp().environment() != MTP::Environment::Test) {
		Expects(!domain.active().sessionExists());
		domain.addActivated(MTP::Environment::Test);
	}
	auto &account = domain.active();
	// This disposable Test DC user has no server authorization. A rejected
	// background sync must not log it out mid-test and destroy its windows.
	Expects(account.mtp().environment() == MTP::Environment::Test);
	account.mtp().setGlobalFailHandler([](const MTP::Error &, const MTP::Response &) {
		Step(u"fixture: test DC rejected synthetic session"_q);
	});
	if (account.sessionExists()) {
		Expects(account.session().userId() == UserId(9000000000000LL));
		return;
	}
	account.createSession(MTP_user(
		MTP_flags(MTPDuser::Flag::f_self),
		MTP_long(9000000000000LL),
		MTPlong(),
		MTPstring(),
		MTPstring(),
		MTPstring(),
		MTPstring(),
		MTPUserProfilePhoto(),
		MTPUserStatus(),
		MTPint(),
		MTPVector<MTPRestrictionReason>(),
		MTPstring(),
		MTPstring(),
		MTPEmojiStatus(),
		MTPVector<MTPUsername>(),
		MTPRecentStory(),
		MTPPeerColor(),
		MTPPeerColor(),
		MTPint(),
		MTPlong(),
		MTPlong(),
		MTPlong()));
}

QJsonObject InstalledFixture() {
	for (const auto &value : Netgram::Plugins::Call(u"list"_q).toArray()) {
		const auto record = value.toObject();
		if (record.value(u"id"_q).toString() == u"link_syntax_fixer"_q) {
			return record;
		}
	}
	return {};
}

} // namespace

void SetupScenario(not_null<Runner*> runner) {
	const auto phase = qEnvironmentVariable("NETGRAM_PREFLIGHT_PHASE");
	runner->add({
		.name = u"fixture session"_q,
		.run = [=] {
			Expects(phase == u"hide"_q || phase == u"restore-and-install"_q);
			CreateFixtureSession();
		},
	});
	runner->add({
		.name = u"forum topic"_q,
		.run = [=] {
			auto &session = Core::App().domain().active().session();
			const auto channel = session.data().channel(ChannelId(191048));
			channel->setFlags(ChannelDataFlag::Forum | ChannelDataFlag::Left);
			const auto forum = channel->forum();
			Expects(forum != nullptr);
			const auto topic = forum->applyTopicAdded(
				kTopicId, u"Preflight topic"_q, 0, {}, session.userPeerId(), 1, true);
			Expects(topic != nullptr);
			const auto sibling = forum->applyTopicAdded(
				MsgId(102), u"Visible topic"_q, 0, {}, session.userPeerId(), 1, true);
			Expects(sibling != nullptr);
			if (phase == u"hide"_q) {
				Check(topic->inChatList(), u"fixture topic initially visible"_q);
				forum->setTopicHidden(kTopicId, true);
				Check(forum->hiddenTopics().contains(kTopicId)
					&& !topic->inChatList(), u"topic hidden before restart"_q);
				Check(sibling->inChatList(), u"other topic remains visible"_q);
			} else {
				Check(forum->hiddenTopics().contains(kTopicId)
					&& !topic->inChatList(), u"topic still hidden after restart"_q);
				Check(sibling->inChatList(), u"other topic visible after restart"_q);
				forum->setTopicHidden(kTopicId, false);
				Check(!forum->hiddenTopics().contains(kTopicId)
					&& topic->inChatList(), u"topic restored"_q);
			}
		},
	});
	if (phase == u"hide"_q) {
		return;
	}
	runner->add({
		.name = u"open live KPM catalog"_q,
		.until = [] {
			const auto window = Core::App().activePrimaryWindow();
			return window && window->sessionController()
				&& Netgram::Plugins::Started();
		},
		.then = [] {
			Check(InstalledFixture().isEmpty(), u"KPM fixture initially absent"_q);
			// Test installation without running code from a third-party plugin.
			(void)Netgram::Plugins::Call(u"safe_mode"_q, { { u"enabled"_q, true } });
			Netgram::Plugins::OpenCatalogForPreflight(
				Core::App().activePrimaryWindow()->sessionController());
		},
	});
	runner->actOnWidget(
		u"choose signed KPM entry"_q,
		[] { return ReadLiveWidget(u"netgram-kpm-entry"_q).widget; },
		[](QWidget *widget) { ActivateButton(widget); },
		[](QWidget *widget) { return ReadButtonState(widget).usable(); },
		45000);
	runner->actOnWidget(
		u"acknowledge catalog source warning"_q,
		[] { return ReadLiveWidget(u"netgram-kpm-allow"_q).widget; },
		[](QWidget *widget) { ActivateButton(widget); },
		[](QWidget *widget) { return ReadButtonState(widget).usable(); },
		65000);
	runner->actOnWidget(
		u"confirm KPM installation"_q,
		[] { return ReadLiveWidget(u"netgram-kpm-install"_q).widget; },
		[](QWidget *widget) { ActivateButton(widget); },
		[](QWidget *widget) { return ReadButtonState(widget).usable(); },
		45000);
	runner->add({
		.name = u"check installed KPM entry"_q,
		.until = [] { return !InstalledFixture().isEmpty(); },
		.then = [] {
			const auto record = InstalledFixture();
			auto installed = QFile(record.value(u"path"_q).toString());
			const auto expected = Netgram::Plugins::CatalogHashForPreflight();
			Check(expected.size() == 64 && installed.open(QIODevice::ReadOnly)
				&& QCryptographicHash::hash(installed.readAll(),
					QCryptographicHash::Sha256).toHex() == expected,
				u"installed file matches signed KPM hash"_q);
			Check(record.value(u"safe_mode"_q).toBool()
				&& !record.value(u"loaded"_q).toBool(),
				u"plugin not executed"_q);
			Check(record.value(u"error"_q).toString().isEmpty()
				&& !record.value(u"version"_q).toString().isEmpty(),
				u"KPM installed via catalog"_q);
		},
	});
}

} // namespace Test
