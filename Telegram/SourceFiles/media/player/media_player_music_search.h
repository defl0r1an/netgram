#pragma once

#include "data/data_msg_id.h"

#include <set>
#include <vector>

namespace Window {
class SessionController;
} // namespace Window

namespace Media::Player {

void ShowMusicSearch(not_null<Window::SessionController*> controller);

// A search is scoped to one window and one account. Keep message ids, never
// pointers to messages or media objects that can be invalidated while scrolling.
class MusicSearchPages final {
public:
	void reset();
	[[nodiscard]] uint64 begin();
	[[nodiscard]] bool pending(uint64 token) const;
	void fail(uint64 token);
	void append(
		uint64 token,
		const std::vector<FullMsgId> &ids,
		FullMsgId last,
		int nextRate);
	[[nodiscard]] bool remove(FullMsgId id);
	[[nodiscard]] bool seen(FullMsgId id) const { return _seen.contains(id); }

	[[nodiscard]] const std::vector<FullMsgId> &ids() const {
		return _ids;
	}
	[[nodiscard]] FullMsgId offset() const { return _offset; }
	[[nodiscard]] int rate() const { return _rate; }
	[[nodiscard]] bool more() const { return _more; }
	[[nodiscard]] bool loading() const { return _loading; }
	[[nodiscard]] bool failed() const { return _failed; }

private:
	uint64 _token = 0;
	std::vector<FullMsgId> _ids;
	std::set<FullMsgId> _seen;
	std::set<FullMsgId> _offsets;
	FullMsgId _offset;
	int _rate = 0;
	bool _more = true;
	bool _loading = false;
	bool _failed = false;
};

} // namespace Media::Player
