/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/weak_ptr.h"

#include <QtCore/QCache>
#include <QtGui/QImage>
#include <QtGui/QColor>

class QPainter;

namespace Ui {

class EmptyUserpic;

[[nodiscard]] float64 ForumUserpicRadiusMultiplier();

struct CommunityUserpicEffect {
	QImage image;
	int size = 0;
	QRgb color = 0;
	int paletteVersion = 0;
	int dpr = 0;
	uint8 ayuState = 0xFF;
};

void PaintCommunityUserpicEffect(
	QPainter &p,
	CommunityUserpicEffect &cache,
	int x,
	int y,
	int size,
	QColor color);

enum class PeerUserpicShape : uint8 {
	Auto,
	Circle,
	Forum,
	Monoforum,
};

struct PeerUserpicView {
	[[nodiscard]] bool null() const {
		return cached.isNull() && !cloud && empty.null();
	}

	QImage cached;
	std::shared_ptr<QImage> cloud;
	qint64 sourceKey = 0;
	int cachedDpr = 0;
	base::weak_ptr<const EmptyUserpic> empty;
	uint32 paletteVersion : 30 = 0;
	uint32 shape : 2 = 0;
	uint8 ayuState = 0xFF;
};

// Only static profile pictures. Keep the decoded source alive between visits
// and charge both images to a per-account LRU budget.
class ProfileUserpics final {
public:
	struct Key {
		quint64 peer = 0;
		qint64 source = 0;
		int pixels = 0;
		int dpr = 0;
		PeerUserpicShape shape = PeerUserpicShape::Auto;
		uint8 corners = 0;

		bool operator==(const Key &) const = default;
	};

	[[nodiscard]] QImage lookup(const Key &key) const;
	void remember(const Key &key, std::shared_ptr<QImage> cloud, QImage rendered);
	void forget(quint64 peer);

private:
	struct Entry {
		Key key;
		std::shared_ptr<QImage> cloud;
		QImage rendered;
	};
	static constexpr auto kMaxBytes = 4 * 1024 * 1024;
	QCache<quint64, Entry> _entries{ kMaxBytes };
};

[[nodiscard]] bool PeerUserpicLoading(const PeerUserpicView &view);

void ValidateUserpicCache(
	PeerUserpicView &view,
	const QImage *cloud,
	const EmptyUserpic *empty,
	int size,
	PeerUserpicShape shape);

} // namespace Ui
