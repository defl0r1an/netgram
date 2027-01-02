// This scenario is copied into test/test_scenario.cpp only in the CI preflight.
#include "test/test_runner.h"
#include "api/api_feed_events.h"
#include "ayu/ayu_settings.h"
#include "core/core_settings.h"
#include "data/data_chat_filters.h"
#include "window/notifications_manager_default.h"
#include "test/test_log.h"
#include "test/test_widgets.h"
#include "ayu/utils/telegram_helpers.h"
#include "data/data_replies_list.h"
#include "history/history.h"
#include "history/history_unread_things.h"
#include "data/data_messages.h"
#include "data/data_search_controller.h"
#include "media/player/media_player_music_search.h"
#include "netgram/inline_calculator.h"
#include "ui/userpic_view.h"
#include "ui/widgets/fields/input_field.h"
#include "netgram/appearance.h"
#include "settings.h"
#include "rpl/lifetime.h"
#include "ui/filter_icons.h"
#include "ui/style/style_core_icon.h"
#include <array>
#include <optional>
#include "ui/abstract_button.h"
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QCryptographicHash>
#include "core/application.h"
#include "core/cli/cli_parser.h"
#include "core/cli/cli_restart.h"
#include "data/data_channel.h"
#include "data/data_secret_chat.h"
#include "history/view/history_view_chat_layout.h"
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
#include "netgram/plugins/plugin_config.h"
#include "core/version.h"
#include "netgram/chat_privacy.h"
#include "window/window_controller.h"

namespace Netgram::Plugins {
QByteArray CatalogHashForPreflight();
bool CheckActivityForPreflight(not_null<Main::Session*> session, bool allowRead);
void OpenCatalogForPreflight(not_null<Window::SessionController*> controller);
} // namespace Netgram::Plugins

namespace Test {
namespace {

constexpr auto kTopicId = MsgId(101);

struct StartupPreferences {
	bool pixels = false;
	bool plain = false;
};

std::optional<StartupPreferences> LoadedPreferences;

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

void CapturePreferencesForPreflight() {
	Expects(!LoadedPreferences.has_value());
	const auto &settings = Core::App().settings();
	LoadedPreferences = StartupPreferences{
		.pixels = settings.notificationPixels(),
		.plain = settings.plainMode(),
	};
}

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
		.name = u"netgram CLI"_q,
		.run = [] {
			Check(!Core::App().settings().localAutomationEnabled(),
				u"CLI: local control disabled by default"_q);
			const auto parsed = Core::Cli::ParseArguments({
				u"-ghost"_q, u"--no-log-file"_q, u"-testagent"_q,
				u"-workdir"_q, u"private_directory"_q,
				u"-key"_q, u"private_name"_q,
				u"--"_q, u"private_target"_q,
			});
			const auto launch = std::get_if<Core::Cli::Launch>(&parsed);
			Check(launch && launch->options.ghost && launch->options.noLogFile
				&& launch->options.testAgent && launch->options.debug,
				u"CLI: legacy ghost and test agent with new flags"_q);
			if (!launch) {
				return;
			}
			const auto summary = Core::Cli::LogSummary(*launch);
			Check(!summary.contains(u"private_"_q)
				&& !summary.contains(u"ghost"_q)
				&& summary.contains(u"open(1)"_q),
				u"CLI: private arguments omitted"_q);
			for (const auto target : {
					Core::Cli::RestartTarget::Application,
					Core::Cli::RestartTarget::WindowsUpdater,
					Core::Cli::RestartTarget::MacUpdater }) {
				const auto args = Core::Cli::RestartArguments(
					launch->options,
					Core::Cli::Restart{ .target = target });
				Check(args.contains(u"-ghost"_q)
					&& args.contains(u"--no-log-file"_q)
					&& !args.contains(u"-testagent"_q),
					u"CLI: restart keeps privacy and drops test mode"_q);
			}
			const auto invalid = Core::Cli::ParseArguments({
				u"--ghost"_q, u"--proxy"_q, u"status"_q,
			});
			Check(std::holds_alternative<Core::Cli::ParseError>(invalid),
				u"CLI: reject mixed startup and proxy actions"_q);
		},
	});
	runner->add({
		.name = u"inline calculator"_q,
		.run = [] {
			using Netgram::Calculator::Evaluate;
			using Netgram::Calculator::ParseRates;
			using CalcState = Netgram::Calculator::State;
			const auto expect = [](const QString &input, const QString &expected) {
				const auto result = Evaluate(input);
				Check(result.state == CalcState::Ready && result.text == expected,
					u"calculator: "_q + input, result.text);
			};
			expect(u"=2 + 3 * (4 - 1)"_q, u"11"_q);
			expect(u"2^3^2="_q, u"512"_q);
			expect(u"=-2^2 + sqrt(81)"_q, u"5"_q);
			expect(u"200 − 15%"_q, u"170"_q);
			expect(u"=200-15%"_q, u"170"_q);
			expect(u"=15% от 200"_q, u"30"_q);
			expect(u"=0,1 + 0,2"_q, u"0,3"_q);
			expect(u"2,5 км в м"_q, u"2500 m"_q);
			expect(u"90 km/h to m/s"_q, u"25 m/s"_q);
			expect(u"32 °F → °C"_q, u"0 °C"_q);
			expect(u"1 GiB to MiB"_q, u"1024 MiB"_q);
			expect(u"2026-01-02 00:30 UTC в UTC-5"_q, u"2026-01-01 19:30 UTC-5"_q);
			expect(u"2026-01-02 14:30 UTC+3 to UTC+05:30"_q, u"2026-01-02 17:00 UTC+05:30"_q);
			Check(Evaluate(u"="_q).state == CalcState::Examples
				&& Evaluate(u"Встреча в 15:00"_q).state == CalcState::Empty
				&& Evaluate(u"=2+2\n2+2"_q).state == CalcState::Empty
				&& Evaluate(QString(256, '1')).state == CalcState::Empty,
				u"calculator: ordinary and long drafts are ignored"_q);
			Check(Evaluate(u"=1/0"_q).state == CalcState::Invalid
				&& Evaluate(u"=1e999"_q).state == CalcState::Invalid
				&& Evaluate(u"=5 km to kg"_q).state == CalcState::Invalid
				&& Evaluate(u"=24:61 UTC to UTC+3"_q).state == CalcState::Invalid
				&& Evaluate(u"=1+abc()"_q).state == CalcState::Invalid
				&& Evaluate(u"="_q + QString(40, '-') + u"1"_q).state == CalcState::Invalid,
				u"calculator: invalid input rejected"_q);

			const auto xml = QByteArray(
				"<?xml version=\"1.0\" encoding=\"windows-1251\"?>"
				"<ValCurs Date=\"20.12.2026\">"
				"<Valute><CharCode>USD</CharCode><Nominal>1</Nominal><Value>80,00</Value></Valute>"
				"<Valute><CharCode>EUR</CharCode><Nominal>1</Nominal><Value>100,00</Value></Valute>"
				"<Valute><CharCode>JPY</CharCode><Nominal>100</Nominal><Value>50,00</Value></Valute>"
				"</ValCurs>");
			const auto rates = ParseRates(xml);
			Check(rates.date == QDate(2026, 12, 20)
				&& Evaluate(u"10 USD в RUB"_q).state == CalcState::NeedRates
				&& Evaluate(u"10 USD в RUB"_q, rates).text == u"800 RUB"_q
				&& Evaluate(u"$10 to EUR"_q, rates).text == u"8 EUR"_q
				&& Evaluate(u"200 JPY в рубли"_q, rates).text == u"100 RUB"_q
				&& Evaluate(u"10 GBP to USD"_q, rates).state == CalcState::NoQuote,
				u"calculator: offline rates, cross rates and nominal"_q);
			Check(!ParseRates(xml.left(xml.size() - 3)).date.isValid()
				&& !ParseRates(QByteArray(xml).replace("80,00", "-1")).date.isValid()
				&& !ParseRates(QByteArray(xml).replace("USD", "EUR")).date.isValid()
				&& !ParseRates(QByteArray("<!DOCTYPE x>") + xml).date.isValid(),
				u"calculator: bad public rate feed rejected"_q);
		},
	});
	runner->add({
		.name = u"music search"_q,
		.run = [] {
			auto &session = Core::App().domain().active().session();
			auto pages = Media::Player::MusicSearchPages();
			const auto one = FullMsgId(PeerId(UserId(1)), MsgId(100));
			const auto two = FullMsgId(PeerId(UserId(2)), MsgId(100));
			const auto three = FullMsgId(PeerId(UserId(2)), MsgId(90));
			const auto old = pages.begin();
			Check(old && pages.loading() && !pages.begin(), u"music: first request only"_q);
			pages.reset();
			const auto first = pages.begin();
			pages.append(old, { one }, one, 1);
			pages.fail(old);
			Check(pages.ids().empty() && pages.pending(first), u"music: ignore stale reply"_q);
			pages.append(first, { one, one, two }, two, 10);
			Check(pages.more() && pages.ids().size() == 2, u"music: deduplicate in page"_q);
			Check(pages.offset() == two && pages.rate() == 10, u"music: offset and rate"_q);
			const auto failed = pages.begin();
			pages.fail(failed);
			Check(pages.failed() && pages.more() && pages.offset() == two, u"music: failure keeps offset"_q);
			const auto retry = pages.begin();
			Check(pages.remove(one), u"music: remove item"_q);
			pages.append(retry, { one, two, three }, three, 9);
			Check(pages.ids().size() == 2 && pages.ids().front() == two, u"music: retry skips old ids"_q);
			pages.append(pages.begin(), { two }, two, 10);
			Check(!pages.more() && !pages.begin(), u"music: stop cycle"_q);
			pages.reset();
			pages.append(pages.begin(), {}, {}, 0);
			Check(!pages.more() && pages.ids().empty(), u"music: stop empty page"_q);
			const auto empty = Api::ParseGlobalMediaResult(
				&session, MTP_messages_messagesNotModified(MTP_int(0)), false);
			Check(empty.messageIds.empty() && !empty.offsetPosition, u"music: messagesNotModified"_q);
		},
	});
	runner->add({
		.name = u"avatars and character count"_q,
		.run = [] {
			Check(Ui::ComputeRealUnicodeCharactersCount(u"Я😃!"_q) == 3,
				u"counter: count a surrogate pair once"_q);
			auto photos = Ui::ProfileUserpics();
			auto cloud = std::make_shared<QImage>(
				96, 96, QImage::Format_ARGB32_Premultiplied);
			cloud->fill(Qt::red);
			const auto key = Ui::ProfileUserpics::Key{
				.peer = 1,
				.source = cloud->cacheKey(),
				.pixels = 32,
				.dpr = 1,
			};
			const auto image = cloud->scaled(32, 32);
			photos.remember(key, cloud, image);
			Check(photos.lookup(key).cacheKey() == image.cacheKey(),
				u"profile: reuse rendered avatar"_q);
			auto other = key;
			other.dpr = 2;
			Check(photos.lookup(other).isNull(), u"profile: avoid stale scale"_q);
			other = key;
			other.corners = 1;
			Check(photos.lookup(other).isNull(), u"profile: avoid stale mask"_q);
			other = key;
			other.peer = 2;
			Check(photos.lookup(other).isNull(), u"profile: isolate peers"_q);
			other = key;
			++other.source;
			Check(photos.lookup(other).isNull(), u"profile: avoid stale photo"_q);
			photos.forget(key.peer);
			Check(photos.lookup(key).isNull(), u"profile: invalidate on change"_q);

			auto view = Ui::PeerUserpicView();
			const auto circle = Ui::PeerUserpicShape::Circle;
			Ui::ValidateUserpicCache(view, cloud.get(), nullptr, 32, circle);
			const auto first = view.cached.cacheKey();
			Ui::ValidateUserpicCache(view, cloud.get(), nullptr, 32, circle);
			Check(first == view.cached.cacheKey(), u"avatar: keep identical image"_q);
			cloud->fill(Qt::blue);
			Ui::ValidateUserpicCache(view, cloud.get(), nullptr, 32, circle);
			Check(view.cached.pixelColor(16, 16) == QColor(Qt::blue),
				u"avatar: refresh changed image at same size"_q);
		},
	});
	runner->add({
		.name = u"appearance preferences"_q,
		.run = [=] {
			using namespace Netgram::Appearance;
			Check(SnowLastDay(QDate(2026, 12, 31)) == QDate(2027, 1, 14)
				&& SnowLastDay(QDate(2027, 1, 14)) == QDate(2027, 1, 14)
				&& SnowLastDay(QDate(2027, 1, 15)) == QDate(2028, 1, 14),
				u"one-time snow expiry across new year"_q);
			const auto snowPath = cWorkingDir() + u"tdata/appearance-snow-until"_q;
			if (phase == u"hide"_q) {
				auto expired = QFile(snowPath);
				Check(expired.open(QIODevice::WriteOnly | QIODevice::NewOnly)
					&& expired.write("2000-01-14") == 10 && expired.flush(),
					u"save expired snow preference"_q);
			} else {
				auto enabled = true;
				auto lifetime = rpl::lifetime();
				SnowEnabledValue() | rpl::on_next([&](bool value) {
					enabled = value;
				}, lifetime);
				Check(!enabled && !QFile::exists(snowPath),
					u"expired snow removed after restart"_q);
			}
			const auto snapshot = [] {
				const auto &icons = Ui::LookupFilterIcon(Ui::FilterIcon::All);
				return std::array<QImage, 4>{
					icons.normal->instance(QColor(Qt::black)),
					icons.active->instance(QColor(Qt::white)),
					icons.tabs->instance(QColor(Qt::white)),
					icons.userpic->instance(QColor(Qt::black)),
				};
			};
			const auto before = snapshot();
			const auto sample = SamplePack();
			Check(!sample.isEmpty(), u"nonempty sample icon pack"_q);
			if (phase == u"hide"_q) {
				Check(CurrentPack().isEmpty() && InstallPack(sample)
					&& CurrentPack() == sample, u"save sample icon pack"_q);
				auto invalid = sample;
				invalid.replace("\"folder.all\"", "\"../file\"");
				Check(invalid != sample && !InstallPack(invalid)
					&& !InstallPack(sample.left(75))
					&& !InstallPack(QByteArray(512 * 1024 + 1, 'a'))
					&& CurrentPack() == sample,
					u"reject unknown icons, truncated and oversized packs atomically"_q);
			} else {
				Check(CurrentPack() == sample, u"icon pack restored after restart"_q);
				Check(InstallPack(QByteArray()) && CurrentPack().isEmpty(),
					u"restore default icon pack"_q);
			}
			const auto after = snapshot();
			for (auto i = 0; i != 4; ++i) {
				Check(!before[i].isNull() && before[i].size() == after[i].size()
					&& before[i].devicePixelRatio() == after[i].devicePixelRatio()
					&& before[i] != after[i],
					u"folder mask changed without resizing"_q);
			}
		},
	});
	runner->add({
		.name = u"forum topic"_q,
		.run = [=] {
			auto &session = Core::App().domain().active().session();
			const auto channel = session.data().channel(ChannelId(191048));
			channel->setFlags(ChannelDataFlag::Forum | ChannelDataFlag::Left);
			const auto forum = channel->forum();
			{
				const auto secret = session.data().secretChat(SecretChatId(191052));
				Check(secret->isSecretChat()
					&& !Netgram::Privacy::SaveDeleted(secret)
					&& Netgram::Privacy::RetentionBlocked(secret)
					&& !Netgram::Privacy::UseGlobalMediaRetention(secret)
					&& !Netgram::Plugins::DialogId(secret)
					&& Netgram::Plugins::DialogId(channel) != 0,
					u"secret chats: excluded from history retention and plugin IDs"_q);
			}
			{
				auto &prefs = AyuSettings::getInstance();
				const auto first = (phase == u"hide"_q);
				Check(!prefs.autoRunWidgets()
					&& prefs.showMoneyInDrawer() == first
					&& prefs.showNewsInDrawer() == first
					&& prefs.centerChat() != first
					&& prefs.chatContentWidth() == (first ? 980 : 910),
					u"layout: preferences and widget consent after startup"_q);
				prefs.setCenterChat(true);
				prefs.setChatContentWidth(1500);
				Check(prefs.chatContentWidth() == AyuSettings::kMaxChatContentWidth,
					u"layout: clamp maximum conversation width"_q);
				prefs.setChatContentWidth(910);
				const auto wide = HistoryView::ComputeChatContentLayout(5600, 40);
				const auto narrow = HistoryView::ComputeChatContentLayout(360, 40);
				Check(wide.width == style::ConvertScale(910)
					&& wide.left == 40 + (5560 - wide.width) / 2
					&& narrow.left == 40 + narrow.margin
					&& narrow.width == 320 - 2 * narrow.margin
					&& narrow.margin > 0,
					u"layout: centered wide and narrow conversations"_q);
				prefs.setShowMoneyInDrawer(!first);
				prefs.setShowNewsInDrawer(!first);
				if (!first) {
					prefs.setCenterChat(false);
					prefs.setChatContentWidth(980);
				}
				AyuSettings::save();
			}
			{
				using namespace Netgram::Privacy;
				using Api::FeedAction;
				auto &settings = session.settings();
				const auto previous = settings.chatRules(channel->id);
				const auto source = session.data().channel(ChannelId(191049));
				const auto prevSource = settings.chatRules(source->id);
				settings.setChatRules(source->id, { Rule::Allow });
				settings.setChatRules(channel->id, { Rule::Block });
				auto changes = 0;
				auto lifetime = rpl::lifetime();
				ReadPolicyChanges(&session) | rpl::on_next([&] {
					++changes;
				}, lifetime);
				const auto event = [&](FeedAction action) {
					return Api::CanSendFeedEvent({ .peer = channel, .action = action });
				};
				const auto forward = [&] {
					return Api::CanSendFeedEvent({
						.peer = source,
						.action = FeedAction::OpenChannel,
						.contextPeer = channel->id,
					});
				};
				Check(!SendRead(&session, PeerId())
					&& !SendRead(&session, channel->id)
					&& !event(FeedAction::OpenPost)
					&& !event(FeedAction::ListView)
					&& !forward(),
					u"privacy: blocked views, visits and forwarded posts"_q);
				Check(event(FeedAction::LikePost) && event(FeedAction::HidePost),
					u"privacy: explicit feed ratings remain available"_q);
				settings.setChatRules(channel->id, { Rule::Block, Rule::Allow });
				Check(!changes, u"privacy: typing changes leave read policy intact"_q);
				settings.setChatRules(channel->id, { Rule::Allow });
				Check(changes == 1 && SendRead(&session, channel->id)
					&& event(FeedAction::OpenPost) && forward(),
					u"privacy: allowed views resume after a rule change"_q);
				settings.setChatRules(source->id, { Rule::Block });
				Check(changes == 2 && !forward(),
					u"privacy: forwarded posts respect the source rule"_q);
				settings.setChatRules(source->id, prevSource);
				settings.setChatRules(channel->id, previous);
			}
			{
				auto &folders = session.data().chatsFilters();
				auto &prefs = AyuSettings::getInstance();
				const auto old = prefs.hideAllChatsFolder();
				prefs.setHideAllChatsFolder(true);
				folders.set(Data::ChatFilter().withId(42));
				Check(folders.has() && folders.tabsCount() == 1
					&& folders.defaultId() == 42, u"folders: single custom tab"_q);
				const auto pending = folders.removeTemporarily(42);
				Check(!folders.has(), u"folders: pending removal"_q);
				folders.finishRemoval(pending, 0);
				Check(folders.has() && folders.defaultId() == 42,
					u"folders: undo removal"_q);
				folders.remove(42);
				prefs.setHideAllChatsFolder(old);
			}
			{
				using Window::Notifications::Default::internal::NotificationMosaic;
				auto frame = QImage(QSize(200, 80), QImage::Format_ARGB32_Premultiplied);
				frame.setDevicePixelRatio(2.);
				frame.fill(Qt::white);
				const auto pixels = NotificationMosaic(frame);
				Check(pixels.size() == QSize(10, 4)
					&& pixels.devicePixelRatio() == 1.
					&& pixels.pixelColor(0, 0) == QColor(Qt::white)
					&& frame.size() == QSize(200, 80)
					&& frame.devicePixelRatio() == 2.
					&& NotificationMosaic(QImage()).isNull(),
					u"notifications: mosaic scale and original frame"_q);
				auto &settings = Core::App().settings();
				const auto first = (phase == u"hide"_q);
				// This fixture has no server authorization across launches.
				// The production startup reads preferences before clearing
				// them on last logout. Never write a fake login to skip it.
				Check(LoadedPreferences && LoadedPreferences->pixels == !first,
					u"notifications: startup pixels read from profile"_q);
				Check(LoadedPreferences && LoadedPreferences->plain == !first,
					u"notifications: startup Plain read from profile"_q);
				if (first) {
					Check(!settings.notificationPixels() && !settings.plainMode(),
						u"notifications: opt-in"_q);
				} else {
					Check(LoadedPreferences && LoadedPreferences->pixels
						&& LoadedPreferences->plain,
						u"notifications: saved preference alongside Plain"_q);
					if (!settings.notificationPixels() && !settings.plainMode()) {
						Step(u"notifications: preferences cleared before fixture login"_q);
					}
				}
				auto independent = Core::Settings();
				independent.setNotificationPixels(first);
				independent.setPlainMode(!first);
				Check(independent.readPref<bool>("netgram/notificationPixels") == first
					&& independent.readPref<bool>("plain_mode") == !first,
					u"notifications: independent preference keys"_q);
				independent.resetOnLastLogout();
				Check(!independent.notificationPixels() && !independent.plainMode()
					&& !independent.readPref<bool>("netgram/notificationPixels")
					&& !independent.readPref<bool>("plain_mode"),
					u"notifications: logout resets both preferences"_q);
				settings.setNotificationPixels(first);
				settings.setPlainMode(first);
				Core::App().saveSettings();
				Check(settings.notificationPixels() == first
					&& settings.plainMode() == first,
					u"notifications: apply and reset preferences"_q);
			}
			{
				using namespace Netgram::Privacy;
				auto valid = true;
				for (auto i = 0; i != 27; ++i) {
					valid = valid && ChatRules::unpack(i).pack() == i;
				}
				Check(valid, u"chat privacy all rule combinations"_q);
				auto &settings = session.settings();
				const auto previous = settings.chatRules(channel->id);
				settings.setChatRules(channel->id, { Rule::Block, Rule::Allow, Rule::Block });
				Check(!SendRead(channel) && !SendRead(channel, true)
					&& !ReadAfterAction(channel) && SendActivity(channel)
					&& !SaveDeleted(channel) && RetentionBlocked(channel)
					&& !UseGlobalMediaRetention(channel), u"chat privacy overrides"_q);
				auto copy = Main::SessionSettings();
				copy.addFromSerialized(settings.serialize(), AppVersion);
				Check(copy.chatRules(channel->id).pack() == settings.chatRules(channel->id).pack()
					&& !copy.chatRules(session.userPeerId()).pack(),
					u"chat privacy serialized and isolated"_q);
				settings.setChatRules(channel->id, { Rule::Allow, Rule::Block, Rule::Allow });
				Check(SendRead(channel) && !SendActivity(channel) && SaveDeleted(channel)
					&& !RetentionBlocked(channel),
					u"chat privacy opposite overrides"_q);
				settings.setChatRules(channel->id, previous);
				Check(settings.chatRules(channel->id).pack() == previous.pack(), u"chat privacy reset"_q);
			}
			{
				using namespace Netgram::Privacy;
				const auto probe = session.data().channel(ChannelId(191049));
				probe->setLoadedStatus(PeerData::LoadedStatus::Normal);
				auto &settings = session.settings();
				const auto previous = settings.chatRules(probe->id);
				settings.setChatRules(probe->id, { Rule::Allow, Rule::Block, Rule::Block });
				const auto readOnly = Netgram::Plugins::CheckActivityForPreflight(&session, true);
				settings.setChatRules(probe->id, { Rule::Block, Rule::Allow, Rule::Block });
				const auto typingOnly = Netgram::Plugins::CheckActivityForPreflight(&session, false);
				settings.setChatRules(probe->id, previous);
				Check(readOnly && typingOnly, u"typed plugin requests respect chat privacy"_q);
			}
			Expects(forum != nullptr);
			const auto topic = forum->applyTopicAdded(
				kTopicId, u"Preflight topic"_q, 0, {}, session.userPeerId(), 1, true);
			Expects(topic != nullptr);
			const auto sibling = forum->applyTopicAdded(
				MsgId(102), u"Visible topic"_q, 0, {}, session.userPeerId(), 1, true);
			Expects(sibling != nullptr);
			{
				using namespace Netgram::Privacy;
				auto &settings = session.settings();
				const auto previous = settings.chatRules(channel->id);
				settings.setChatRules(channel->id, { Rule::Allow, Rule::Block, Rule::Block });
				const auto replies = sibling->replies();
				replies->setInboxReadTill(MsgId(99), 1);
				sibling->unreadMentions().setCount(1);
				sibling->unreadReactions().setCount(1);
				Check(SendRead(channel) && sibling->chatListBadgesState().unread
					&& sibling->unreadMentions().has() && sibling->unreadReactions().has(),
					u"local read: fixture with automatic receipts allowed"_q);
				MarkHistoryAsReadLocally(sibling->history());
				Check(replies->inboxReadTillId() == sibling->lastKnownServerMessageId()
					&& replies->unreadCountCurrent() == 0
					&& !sibling->unreadMentions().has() && !sibling->unreadReactions().has()
					&& SendRead(channel), u"local read: clear badges and preserve rule"_q);
				settings.setChatRules(channel->id, previous);
			}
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
			if (!Netgram::Plugins::RuntimeError().isEmpty()) {
				Fail(u"Plugin runtime failed to initialize"_q);
				return false;
			}
			const auto window = Core::App().activePrimaryWindow();
			return window && window->sessionController()
				&& Netgram::Plugins::Started();
		},
		.then = [] {
			Check(InstalledFixture().isEmpty(), u"KPM fixture initially absent"_q);
			// Test installation without running code from a third-party plugin.
			const auto safeMode = Netgram::Plugins::Call(
				u"safe_mode"_q,
				{ { u"enabled"_q, true } });
			if (!safeMode.isArray()) {
				Fail(u"KPM safe mode unavailable"_q);
				return;
			}
			Check(safeMode.toArray().isEmpty(), u"KPM safe mode with clean profile"_q);
			if (!safeMode.toArray().isEmpty()) {
				return;
			}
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
			Check(!Netgram::Bool(u"plugins_unknown_sources"_q)
				&& record.value(u"trusted"_q).toBool(),
				u"KPM consent scoped to the inspected file"_q);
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
