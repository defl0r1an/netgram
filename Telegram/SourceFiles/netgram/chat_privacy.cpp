#include "netgram/chat_privacy.h"

#include "ayu/ayu_settings.h"
#include "data/data_peer.h"
#include "main/main_session.h"
#include "main/main_session_settings.h"

namespace Netgram::Privacy {
namespace {

[[nodiscard]] ChatRules Get(not_null<PeerData*> peer) {
	return peer->session().settings().chatRules(peer->id);
}

[[nodiscard]] bool Resolve(Rule rule, bool inherited) {
	return (rule == Rule::Inherit) ? inherited : (rule == Rule::Allow);
}

} // namespace

bool SendRead(not_null<PeerData*> peer, bool passthrough) {
	const auto &ghost = AyuSettings::ghost(&peer->session());
	return Resolve(Get(peer).read, passthrough || ghost.sendReadMessages());
}

bool SendRead(not_null<Main::Session*> session, PeerId peerId) {
	// The API outbox can be restored before the peer cache is constructed.
	return peerId && Resolve(
		session->settings().chatRules(peerId).read,
		AyuSettings::ghost(session).sendReadMessages());
}

rpl::producer<> ReadPolicyChanges(not_null<Main::Session*> session) {
	auto account = AyuSettings::getInstance().useGlobalGhostModeValue(
	) | rpl::map([=](bool) {
		return AyuSettings::ghost(session).sendReadMessagesValue();
	}) | rpl::flatten_latest() | rpl::distinct_until_changed() | rpl::skip(1);
	return rpl::merge(
		session->settings().chatReadRulesChanges(),
		std::move(account) | rpl::to_empty);
}

bool ReadAfterAction(not_null<PeerData*> peer) {
	const auto &ghost = AyuSettings::ghost(&peer->session());
	return Get(peer).read == Rule::Inherit
		&& !ghost.sendReadMessages()
		&& ghost.markReadAfterAction();
}

bool SendActivity(not_null<PeerData*> peer) {
	const auto &ghost = AyuSettings::ghost(&peer->session());
	return Resolve(Get(peer).typing, ghost.sendUploadProgress());
}

bool SaveDeleted(not_null<PeerData*> peer) {
	return !peer->isSecretChat()
		&& Resolve(Get(peer).deleted, AyuSettings::getInstance().saveDeletedMessages());
}

bool RetentionBlocked(not_null<PeerData*> peer) {
	return peer->isSecretChat() || (Get(peer).deleted == Rule::Block);
}

bool UseGlobalMediaRetention(not_null<PeerData*> peer) {
	// A chat may opt out, but a local "always" must not enable TTL retention.
	return AyuSettings::getInstance().saveDeletedMessages()
		&& !RetentionBlocked(peer);
}

} // namespace Netgram::Privacy
