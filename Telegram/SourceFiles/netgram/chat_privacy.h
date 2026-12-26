#pragma once

class PeerData;

namespace Netgram::Privacy {

enum class Rule {
	Inherit,
	Allow,
	Block,
};

struct ChatRules {
	Rule read = Rule::Inherit;
	Rule typing = Rule::Inherit;
	Rule deleted = Rule::Inherit;

	[[nodiscard]] int pack() const {
		return int(read) + 3 * int(typing) + 9 * int(deleted);
	}
	[[nodiscard]] static ChatRules unpack(int value) {
		return { Rule(value % 3), Rule((value / 3) % 3), Rule((value / 9) % 3) };
	}
};

[[nodiscard]] bool SendRead(not_null<PeerData*> peer, bool passthrough = false);
[[nodiscard]] bool ReadAfterAction(not_null<PeerData*> peer);
[[nodiscard]] bool SendActivity(not_null<PeerData*> peer);
[[nodiscard]] bool SaveDeleted(not_null<PeerData*> peer);
[[nodiscard]] bool RetentionBlocked(not_null<PeerData*> peer);
[[nodiscard]] bool UseGlobalMediaRetention(not_null<PeerData*> peer);

} // namespace Netgram::Privacy
