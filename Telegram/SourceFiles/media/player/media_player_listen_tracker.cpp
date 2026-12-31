/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "media/player/media_player_listen_tracker.h"

#include "apiwrap.h"
#include "data/data_document.h"
#include "data/data_file_origin.h"
#include "main/main_session.h"
#include "media/audio/media_audio.h"
#include "netgram/chat_privacy.h"

namespace Media::Player {
namespace {

constexpr auto kReportDurationSecondsMin = TimeId(3);

[[nodiscard]] bool CanReportListen(
		not_null<DocumentData*> document,
		FullMsgId contextId) {
	return contextId
		&& Netgram::Privacy::SendRead(&document->session(), contextId.peer);
}

} // namespace

MusicListenTracker::MusicListenTracker()
: _pauseTimer([=] { pauseTimedOut(); }) {
}

void MusicListenTracker::update(const TrackState &state) {
	const auto document = state.id.audio();
	if (!document || !document->isSong()) {
		finalize();
		return;
	}
	const auto contextId = state.id.contextId();
	if (_document != document || _contextId != contextId) {
		finalize();
		if (!CanReportListen(document, contextId)) {
			return;
		}
		_document = document;
		_contextId = contextId;
		Netgram::Privacy::ReadPolicyChanges(
			&document->session()
		) | rpl::on_next([=] {
			if (!CanReportListen(document, contextId)) {
				// Stop the interval without counting the hidden part later.
				finalize();
			}
		}, _privacyLifetime);
	}
	const auto stopped = IsStopped(state.state);
	const auto playing = !stopped && !IsPausedOrPausing(state.state);
	if (_playing == playing) {
		return;
	} else if (!_playing) {
		_playing = true;
		_playStartedAt = crl::now();
		_pauseTimer.cancel();
	} else {
		_playing = false;
		_listenedMs += crl::now() - _playStartedAt;
		if (stopped) {
			report();
		} else {
			_pauseTimer.callOnce(60 * crl::time(1000));
		}
	}
}

void MusicListenTracker::finalize() {
	if (base::take(_playing)) {
		_listenedMs += crl::now() - _playStartedAt;
	}
	_pauseTimer.cancel();
	report();
}

void MusicListenTracker::report() {
	_privacyLifetime.destroy();
	const auto document = base::take(_document);
	const auto contextId = base::take(_contextId);
	const auto duration = static_cast<int>(base::take(_listenedMs) / 1000);
	if (!document || duration < kReportDurationSecondsMin) {
		return;
	}

	const auto origin = Data::FileOrigin(
		Data::FileOriginMessage(contextId));
	const auto send = [=](auto resend) -> void {
		if (!CanReportListen(document, contextId)) {
			return;
		}
		const auto usedFileReference = document->fileReference();
		document->session().api().request(MTPmessages_ReportMusicListen(
			document->mtpInput(),
			MTP_int(duration)
		)).fail([=](const MTP::Error &error) {
			if (error.code() == 400
				&& error.type().startsWith(u"FILE_REFERENCE_"_q)
				&& CanReportListen(document, contextId)) {
				document->session().api().refreshFileReference(
					origin,
					[=](const auto &) {
						if (document->fileReference() != usedFileReference) {
							resend(resend);
						}
					});
			}
		}).send();
	};
	send(send);
}

void MusicListenTracker::pauseTimedOut() {
	report();
}

} // namespace Media::Player
