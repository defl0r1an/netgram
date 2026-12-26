#include "media/player/media_player_music_search.h"

#include "apiwrap.h"
#include "base/timer.h"
#include "data/data_document.h"
#include "data/data_forum.h"
#include "data/data_messages.h"
#include "data/data_peer.h"
#include "data/data_search_controller.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "media/audio/media_audio.h"
#include "media/player/media_player_instance.h"
#include "mtproto/instance/sender.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/text/format_song_document_name.h"
#include "ui/text/format_values.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/multi_select.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_overview.h"
#include "styles/style_widgets.h"

#include <QtCore/QPointer>

#include <algorithm>
#include <map>

namespace Media::Player {

void MusicSearchPages::reset() {
	const auto next = _token + 1;
	*this = MusicSearchPages();
	_token = next;
}

uint64 MusicSearchPages::begin() {
	if (_loading || !_more) {
		return 0;
	}
	_loading = true;
	_failed = false;
	return ++_token;
}

bool MusicSearchPages::pending(uint64 token) const {
	return _loading && _token == token;
}

void MusicSearchPages::fail(uint64 token) {
	if (pending(token)) {
		_loading = false;
		_failed = true;
	}
}

void MusicSearchPages::append(
		uint64 token,
		const std::vector<FullMsgId> &ids,
		FullMsgId last,
		int nextRate) {
	if (!pending(token)) {
		return;
	}
	for (const auto id : ids) {
		if (id && _seen.emplace(id).second) {
			_ids.push_back(id);
		}
	}
	// The last server item can be filtered out locally. Always advance by
	// the server cursor, and stop if a server repeats a previous page.
	_more = last && last.peer && nextRate && _offsets.emplace(last).second;
	_offset = last;
	_rate = nextRate;
	_loading = false;
}

bool MusicSearchPages::remove(FullMsgId id) {
	// Keep the tombstone in _seen in case subsequent pages overlap.
	return _seen.contains(id) && std::erase(_ids, id) > 0;
}

namespace {

constexpr auto kSearchDelay = crl::time(350);
constexpr auto kPageSize = 40;

[[nodiscard]] int RowHeight() {
	const auto &layout = st::overviewFileLayout;
	return layout.songPadding.top()
		+ layout.songThumbSize
		+ layout.songPadding.bottom();
}

[[nodiscard]] DocumentData *TrackDocument(HistoryItem *item) {
	if (!item || !item->isRegular()) {
		return nullptr;
	}
	const auto media = item->media();
	const auto document = (media && !media->ttlSeconds())
		? media->document()
		: nullptr;
	if (!document || !document->isSharedMediaMusic()) {
		return nullptr;
	}
	if (const auto forum = item->history()->peer->forum()) {
		if (forum->hiddenTopics().contains(item->topicRootId())) {
			return nullptr;
		}
	}
	return document;
}

class TrackButton final : public Ui::AbstractButton {
public:
	TrackButton(
		QWidget *parent,
		not_null<HistoryItem*> item,
		not_null<DocumentData*> document,
		Fn<void(bool)> activate)
	: AbstractButton(parent)
	, _name(Ui::Text::FormatSongNameFor(document).string())
	, _details(Ui::FormatDurationText(document->duration() / 1000)
		+ u"  ·  "_q
		+ (item->history()->peer->isSelf()
			? tr::lng_saved_messages(tr::now)
			: item->history()->peer->name()))
	, _jump(this, st::boxTitleClose) {
		setIsListItem(true);
		setFocusPolicy(Qt::TabFocus);
		_jump.setFocusPolicy(Qt::TabFocus);
		setAccessibleName(_name + u", "_q + _details);
		setClickedCallback([=] { activate(false); });
		_jump.setIconOverride(&st::menuIconShowInChat, &st::menuIconShowInChat);
		_jump.setAccessibleName(tr::lng_reply_show_in_chat(tr::now));
		_jump.setToolTip(tr::lng_reply_show_in_chat(tr::now));
		_jump.setClickedCallback([=] { activate(true); });
	}

	void setPlaying(bool playing) {
		if (_playing != playing) {
			_playing = playing;
			update();
		}
	}

private:
	void resizeEvent(QResizeEvent *) override {
		_jump.moveToRight(0, (height() - _jump.height()) / 2);
	}

	void paintEvent(QPaintEvent *) override {
		auto p = QPainter(this);
		const auto &layout = st::overviewFileLayout;
		const auto over = isOver() || isDown() || hasFocus() || _jump.hasFocus();
		if (over) {
			p.fillRect(rect(), st::windowBgOver);
		}
		const auto left = layout.songPadding.left();
		const auto top = layout.songPadding.top();
		const auto size = layout.songThumbSize;
		const auto &icon = _playing ? layout.songPause : layout.songPlay;
		p.setPen(Qt::NoPen);
		p.setBrush(over ? layout.songOverBg : layout.songIconBg);
		{
			auto hq = PainterHighQualityEnabler(p);
			p.drawEllipse(myrtlrect(left, top, size, size));
		}
		icon.paint(
			p,
			left + (size - icon.width()) / 2,
			top + (size - icon.height()) / 2,
			width());
		const auto x = left + size + layout.songPadding.right();
		const auto available = std::max(width() - x - _jump.width(), 0);
		p.setFont(st::semiboldFont);
		p.setPen(_playing ? st::windowActiveTextFg : st::windowFg);
		Ui::DrawTextLeft(p, x, layout.songNameTop, width(),
			st::semiboldFont->elided(_name, available));
		p.setFont(st::normalFont);
		p.setPen(st::windowSubTextFg);
		Ui::DrawTextLeft(p, x, layout.songStatusTop, width(),
			st::normalFont->elided(_details, available));
	}

	const QString _name;
	const QString _details;
	Ui::IconButton _jump;
	bool _playing = false;
};

class SearchResults final : public Ui::RpWidget {
public:
	SearchResults(
		not_null<Ui::GenericBox*> box,
		not_null<Window::SessionController*> controller)
	: RpWidget(box)
	, _box(box)
	, _controller(controller)
	, _session(&controller->session())
	, _delay([=] { requestPage(); })
	, _footer(this, _status.value(), st::musicAttachShowAllButton) {
		_footer.setClickedCallback([=] {
			if (!_delay.isActive()) {
				requestPage();
			}
		});
		_box->boxClosing() | rpl::on_next([=] {
			_closed = true;
			cancel();
		}, lifetime());
		// Changing the account in this window keeps the old session alive.
		rpl::merge(
			_session->data().sessionDataAboutToBeCleared(),
			controller->window().sessionControllerValue(
			) | rpl::filter([=](Window::SessionController *current) {
				return !current || current != _controller.get();
			}) | rpl::to_empty
		) | rpl::on_next([=] {
			if (!_closed) {
				_closed = true;
				cancel();
				_box->closeBox();
			}
		}, lifetime());
		_session->data().itemRemoved(
		) | rpl::on_next([=](not_null<const HistoryItem*> item) {
			remove(item->fullId());
		}, lifetime());
		_session->data().itemDataChanges(
		) | rpl::on_next([=](not_null<HistoryItem*> item) {
			const auto id = item->fullId();
			if (!_pages.seen(id)) {
				return;
			}
			if (!TrackDocument(item)) {
				remove(id);
			} else if (_visible.erase(id)) {
				refreshRows();
			}
		}, lifetime());

		instance()->updatedNotifier(
		) | rpl::on_next([=](const TrackState &state) {
			updatePlaying(state);
		}, lifetime());
		updatePlaying(instance()->getState(AudioMsgId::Type::Song));
	}

	~SearchResults() {
		cancel();
	}

	void setQuery(QString query) {
		query = query.trimmed();
		if (!valid() || query == _query) {
			return;
		}
		cancel();
		_query = std::move(query);
		_box->scrollToY(0);
		_delay.callOnce(kSearchDelay);
		refresh();
	}

	void submit(Qt::KeyboardModifiers modifiers) {
		if (_delay.isActive() || _pages.failed() || _pages.ids().empty()) {
			_delay.cancel();
			requestPage();
		} else {
			activate(_pages.ids().front(), modifiers.testFlag(Qt::ControlModifier));
		}
	}

	void start() {
		if (_query.isEmpty() && !_delay.isActive() && !_requestId) {
			requestPage();
		}
	}

private:
	[[nodiscard]] bool valid() const {
		return !_closed && _controller && _session
			&& (&_controller->session() == _session.get());
	}

	void cancel() {
		_delay.cancel();
		_pages.reset();
		if (const auto id = base::take(_requestId); id && _session) {
			_session->api().request(id).cancel();
		}
		_visible.clear();
	}

	void requestPage() {
		if (!valid()) {
			return;
		}
		const auto token = _pages.begin();
		if (!token) {
			return;
		}
		refresh();
		if (!_pages.pending(token) || !valid()) {
			return;
		}
		const auto offset = _pages.offset();
		// Omit folder_id to include archived chats. A blank query with the
		// music filter returns recent tracks and never invokes an inline bot.
		_requestId = _session->api().request(MTPmessages_SearchGlobal(
			MTP_flags(0),
			MTP_int(0),
			MTPInputChannel(),
			MTP_string(_query),
			MTP_inputMessagesFilterMusic(),
			MTP_int(0),
			MTP_int(0),
			MTP_int(_pages.rate()),
			offset.peer
				? _session->data().peer(offset.peer)->input()
				: MTP_inputPeerEmpty(),
			MTP_int(offset.msg),
			MTP_int(kPageSize)
		)).done(crl::guard(this, [=](const MTPmessages_Messages &result) {
			if (!_pages.pending(token) || !valid()) {
				return;
			}
			_requestId = 0;
			const auto guard = QPointer(this);
			const auto page = Api::ParseGlobalMediaResult(
				_session.get(),
				result,
				false);
			if (!guard || !_pages.pending(token) || !valid()) {
				return;
			}
			auto ids = std::vector<FullMsgId>();
			ids.reserve(page.messageIds.size());
			for (const auto &entry : page.messageIds) {
				if (TrackDocument(_session->data().message(entry.fullId))) {
					ids.push_back(entry.fullId);
				}
			}
			_pages.append(token, ids, page.offsetPosition.fullId, page.offsetRate);
			refresh();
		})).fail(crl::guard(this, [=](const MTP::Error &) {
			if (_pages.pending(token) && valid()) {
				_requestId = 0;
				_pages.fail(token);
				refresh();
			}
		})).send();
	}

	void remove(FullMsgId id) {
		if (_pages.remove(id)) {
			_visible.erase(id);
			refresh();
		}
	}

	void activate(FullMsgId id, bool jump) {
		if (!valid()) {
			return;
		}
		const auto item = _session->data().message(id);
		const auto document = TrackDocument(item);
		if (!document) {
			remove(id);
			_box->showToast(tr::lng_netgram_music_missing(tr::now));
		} else if (jump) {
			_controller->showMessage(item);
		} else {
			instance()->playPause(AudioMsgId(document, id));
		}
	}

	void updatePlaying(const TrackState &state) {
		if (state.id.type() != AudioMsgId::Type::Song) {
			return;
		}
		const auto document = state.id.audio();
		const auto playing = (document
			&& (&document->session() == _session.get())
			&& ShowPauseIcon(state.state))
			? state.id.contextId()
			: FullMsgId();
		if (_playing == playing) {
			return;
		}
		const auto was = std::exchange(_playing, playing);
		for (const auto id : { was, playing }) {
			if (const auto i = _visible.find(id); i != _visible.end()) {
				i->second->setPlaying(id == playing);
			}
		}
	}

	void refresh() {
		const auto loading = _pages.loading() || _delay.isActive();
		const auto empty = _pages.ids().empty();
		_status = loading
			? tr::lng_contacts_loading(tr::now)
			: _pages.failed()
			? tr::lng_netgram_music_retry(tr::now)
			: _pages.more()
			? tr::lng_netgram_music_more(tr::now)
			: empty && _query.isEmpty()
			? tr::lng_netgram_music_empty(tr::now)
			: tr::lng_search_tab_no_results(tr::now);
		const auto interactive = !loading && _pages.more();
		_footer.setDisabled(!interactive);
		_footer.setPointerCursor(interactive);
		_footer.setFocusPolicy(interactive ? Qt::TabFocus : Qt::NoFocus);
		_footer.setVisible(empty || _pages.more());
		resizeToWidth(width());
		refreshRows();
	}

	int resizeGetHeight(int newWidth) override {
		const auto rowsHeight = int(_pages.ids().size()) * RowHeight();
		_footer.resizeToWidth(newWidth);
		_footer.move(0, rowsHeight);
		return rowsHeight + (_footer.isHidden() ? 0 : _footer.height());
	}

	void resizeEvent(QResizeEvent *) override {
		refreshRows();
	}

	void visibleTopBottomUpdated(int top, int bottom) override {
		const auto height = RowHeight();
		if (_top / height == top / height && _bottom / height == bottom / height) {
			return;
		}
		_top = top;
		_bottom = bottom;
		refreshRows();
	}

	void refreshRows() {
		if (!valid() || !width()) {
			return;
		}
		// Only the visible buttons and one spare row at either end need
		// widgets. Scrolling through long result sets retains ids only.
		const auto &ids = _pages.ids();
		const auto height = RowHeight();
		const auto first = std::max(0, (_top / height) - 1);
		const auto end = std::min(int(ids.size()), (_bottom / height) + 2);
		std::erase_if(_visible, [&](const auto &entry) {
			const auto index = entry.second->y() / height;
			return index < first || index >= end || ids[index] != entry.first;
		});
		for (auto i = first; i < end; ++i) {
			const auto id = ids[i];
			auto &button = _visible[id];
			if (!button) {
				const auto item = _session->data().message(id);
				const auto document = TrackDocument(item);
				if (!document) {
					_visible.erase(id);
					continue;
				}
				button = std::make_unique<TrackButton>(
					this,
					item,
					document,
					[=](bool jump) { activate(id, jump); });
				button->setPlaying(id == _playing);
			}
			button->setGeometry(0, i * height, width(), height);
			button->show();
		}
	}

	const not_null<Ui::GenericBox*> _box;
	const base::weak_ptr<Window::SessionController> _controller;
	const base::weak_ptr<Main::Session> _session;
	base::Timer _delay;
	QString _query;
	mtpRequestId _requestId = 0;
	MusicSearchPages _pages;
	rpl::variable<QString> _status = tr::lng_contacts_loading(tr::now);
	Ui::SettingsButton _footer;
	std::map<FullMsgId, std::unique_ptr<TrackButton>> _visible;
	FullMsgId _playing;
	int _top = 0;
	int _bottom = st::boxMaxListHeight;
	bool _closed = false;
};

void MusicSearchBox(
		not_null<Ui::GenericBox*> box,
		not_null<Window::SessionController*> controller) {
	box->setTitle(tr::lng_netgram_music_search());
	box->setWidth(st::boxWideWidth);
	box->setMinHeight(st::boxMaxListHeight);
	box->setMaxHeight(st::boxMaxListHeight);
	box->addTopButton(st::boxTitleClose, [=] { box->closeBox(); });
	const auto search = box->setPinnedToTopContent(
		object_ptr<Ui::MultiSelect>(
			box,
			st::defaultMultiSelect,
			tr::lng_netgram_music_query()));
	const auto results = box->addRow(
		object_ptr<SearchResults>(box, controller),
		style::margins());
	search->setQueryChangedCallback([=](const QString &query) {
		results->setQuery(query);
	});
	search->setSubmittedCallback([=](Qt::KeyboardModifiers modifiers) {
		results->submit(modifiers);
	});
	search->setCancelledCallback([=] {
		if (search->getQuery().isEmpty()) {
			box->closeBox();
		} else {
			search->clearQuery();
		}
	});
	box->setFocusCallback([=] { search->setInnerFocus(); });
	box->setShowFinishedCallback([=] { results->start(); });
}

} // namespace

void ShowMusicSearch(not_null<Window::SessionController*> controller) {
	controller->show(Box(MusicSearchBox, controller));
}

} // namespace Media::Player
