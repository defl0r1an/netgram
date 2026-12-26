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
	return Resolve(Get(peer).deleted, AyuSettings::getInstance().saveDeletedMessages());
}

bool RetentionBlocked(not_null<PeerData*> peer) {
	return Get(peer).deleted == Rule::Block;
}

bool UseGlobalMediaRetention(not_null<PeerData*> peer) {
	// A chat may opt out, but a local "always" must not enable TTL retention.
	return AyuSettings::getInstance().saveDeletedMessages()
		&& !RetentionBlocked(peer);
}

} // namespace Netgram::Privacy
