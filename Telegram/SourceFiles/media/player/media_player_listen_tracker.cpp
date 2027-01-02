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

#include <memory>

namespace Media::Player {
namespace {

constexpr auto kReportDurationSecondsMin = TimeId(3);

struct PendingListen {
	mtpRequestId requestId = 0;
	bool cancelled = false;
	rpl::lifetime lifetime;
};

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
	if (!document
		|| !document->isSong()
		|| document->isSecretFile()
		|| peerIsSecretChat(state.id.contextId().peer)) {
		finalize();
		return;
	}
	const auto contextId = state.id.contextId();
	if (_document != document || _contextId != contextId || !_session) {
		finalize();
		if (!CanReportListen(document, contextId)) {
			return;
		}
		_session = base::make_weak(&document->session());
		_document = document;
		_contextId = contextId;
		Netgram::Privacy::ReadPolicyChanges(
			&document->session()
		) | rpl::on_next([=] {
			if (!_session || !CanReportListen(document, contextId)) {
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
	const auto session = base::take(_session);
	const auto document = base::take(_document);
	const auto contextId = base::take(_contextId);
	const auto duration = static_cast<int>(base::take(_listenedMs) / 1000);
	if (!session || !document || duration < kReportDurationSecondsMin
		|| !CanReportListen(document, contextId)) {
		return;
	}

	// The API owns the callbacks while offline or refreshing a file reference.
	// Keep the report revocable without retaining its session or a player.
	const auto pending = std::make_shared<PendingListen>();
	const auto weak = std::weak_ptr<PendingListen>(pending);
	Netgram::Privacy::ReadPolicyChanges(session.get()) | rpl::on_next([
			weak, session, contextId] {
		const auto state = weak.lock();
		if (!state || !session
			|| Netgram::Privacy::SendRead(session.get(), contextId.peer)) {
			return;
		}
		state->cancelled = true;
		if (const auto id = base::take(state->requestId)) {
			session->api().request(id).cancel();
		}
	}, pending->lifetime);
	const auto origin = Data::FileOrigin(
		Data::FileOriginMessage(contextId));
	const auto send = [=](auto resend) -> void {
		if (!session || pending->cancelled || !CanReportListen(document, contextId)) {
			return;
		}
		const auto usedFileReference = document->fileReference();
		pending->requestId = session->api().request(MTPmessages_ReportMusicListen(
			document->mtpInput(),
			MTP_int(duration)
		)).done([pending](const MTPBool &) {
			pending->requestId = 0;
			pending->lifetime.destroy();
		}).fail([=](const MTP::Error &error) {
			pending->requestId = 0;
			if (session && !pending->cancelled && error.code() == 400
				&& error.type().startsWith(u"FILE_REFERENCE_"_q)
				&& CanReportListen(document, contextId)) {
				session->api().refreshFileReference(
					origin,
					[=](const auto &) {
						if (session && !pending->cancelled
							&& document->fileReference() != usedFileReference) {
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
