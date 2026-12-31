// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ayu_switch_painter.h"

#include <QtGui/QPainter>
#include <QtGui/QPainterPath>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace AyuUi {
namespace {

constexpr auto kTrackWidth = 52.;
constexpr auto kTrackHeight = 32.;
constexpr auto kThumbBox = 32.;
constexpr auto kThumbRadiusInactive = 8.;
constexpr auto kThumbRadiusActive = 12.;
constexpr auto kThumbRadiusPressed = 14.;
constexpr auto kThumbRadiusMorphing = 11.;
constexpr auto kThumbMorphingSpan = 5.;
constexpr auto kMorphingSplitActive = 150. / 250.;
constexpr auto kMorphingSplitInactive = 100. / 250.;
constexpr auto kRippleRadius = 20.;
constexpr auto kRippleStartRatio = 0.6;
constexpr auto kRippleOpacity = 0.15;

constexpr auto kIconSize = 16.;
constexpr auto kIconGrid = 24.;
constexpr auto kIconLiveArea = 20.;
constexpr auto kIconStroke = 3.6;
constexpr auto kIconCross = std::array{ 6., 6., 18., 18., 6., 18., 18., 6. };
constexpr auto kIconCheck = std::array{
	4.5, 13.1, 9., 17.6,
	9., 17.6, 19.8, 6.8,
};
constexpr auto kClockMinuteHand = 8.5;
constexpr auto kClockHourHand = 6.8;
constexpr auto kLockGrid = 30.;

constexpr auto kSpringStiffness = 510.;
constexpr auto kSpringDamping = 0.65;
constexpr auto kSpringValueThreshold = 0.001 * 0.75;
constexpr auto kSpringVelocityThreshold = kSpringValueThreshold * 62.5;

[[nodiscard]] double Lerp(double from, double to, double progress) {
	return from + (to - from) * progress;
}

[[nodiscard]] QColor Lerp(
		const QColor &from,
		const QColor &to,
		double progress) {
	return QColor(
		int(Lerp(from.red(), to.red(), progress)),
		int(Lerp(from.green(), to.green(), progress)),
		int(Lerp(from.blue(), to.blue(), progress)),
		int(Lerp(from.alpha(), to.alpha(), progress)));
}

[[nodiscard]] QColor WithOpacity(QColor color, double opacity) {
	color.setAlphaF(color.alphaF() * opacity);
	return color;
}

[[nodiscard]] double EaseInOut(double progress) {
	return (1. - std::cos(progress * std::numbers::pi)) / 2.;
}

[[nodiscard]] QRectF ThumbRect(const SwitchState &state) {
	const auto withIcon = state.checkIcon
		? 1.
		: std::max(state.locked, state.clock);
	const auto resting = Lerp(
		kThumbRadiusInactive,
		kThumbRadiusActive,
		withIcon);
	const auto motion = std::acos(
		1. - 2. * std::clamp(state.progress, 0., 1.)) / std::numbers::pi;
	const auto time = state.checked ? motion : (1. - motion);
	const auto split = state.checked
		? kMorphingSplitActive
		: kMorphingSplitInactive;
	const auto from = state.checked ? resting : kThumbRadiusActive;
	const auto to = state.checked ? kThumbRadiusActive : resting;

	auto radius = 0.;
	auto span = 0.;
	if (time < split) {
		const auto morph = EaseInOut(time / split);
		radius = Lerp(from, kThumbRadiusMorphing, morph);
		span = kThumbMorphingSpan * morph;
	} else {
		const auto morph = EaseInOut((time - split) / (1. - split));
		radius = Lerp(kThumbRadiusMorphing, to, morph);
		span = kThumbMorphingSpan * (1. - morph);
	}
	radius = Lerp(radius, kThumbRadiusPressed, state.pressed);
	span *= 1. - state.pressed;
	return QRectF(
		-span - radius,
		-radius,
		2. * (span + radius),
		2. * radius);
}

void PaintCheckIcon(QPainter &p, const QColor &color, double progress) {
	auto points = std::array<QPointF, 4>();
	for (auto i = 0; i != int(points.size()); ++i) {
		points[i] = QPointF(
			Lerp(kIconCross[i * 2], kIconCheck[i * 2], progress),
			Lerp(kIconCross[i * 2 + 1], kIconCheck[i * 2 + 1], progress));
	}
	p.translate(-kIconGrid / 2., -kIconGrid / 2.);
	p.setPen(QPen(color, kIconStroke, Qt::SolidLine, Qt::RoundCap));
	p.drawLine(points[0], points[1]);
	p.drawLine(points[2], points[3]);
}

void PaintClockIcon(QPainter &p, const QColor &color, double shown) {
	p.setPen(QPen(
		WithOpacity(color, shown),
		kIconStroke,
		Qt::SolidLine,
		Qt::RoundCap));
	p.drawLine(QPointF(), QPointF(0., -kClockMinuteHand));
	p.rotate(-90. * (1. - shown));
	p.drawLine(QPointF(), QPointF(kClockHourHand, 0.));
}

// Traces the permission_locked drawable on its 30x30 pixel grid.
void PaintLockIcon(QPainter &p, const QColor &color) {
	const auto scale = kIconLiveArea / kLockGrid;
	p.scale(scale, scale);
	p.translate(-kLockGrid / 2., -kLockGrid / 2.);

	auto shackle = QPainterPath(QPointF(8.5, 16.));
	shackle.lineTo(8.5, 9.);
	shackle.arcTo(QRectF(8.5, 2.5, 13., 13.), 180., -180.);
	shackle.lineTo(21.5, 16.);
	p.strokePath(shackle, QPen(color, 5., Qt::SolidLine, Qt::FlatCap));

	p.setPen(Qt::NoPen);
	p.setBrush(color);
	p.drawRoundedRect(QRectF(2., 14., 26., 16.), 4., 4.);
}

} // namespace

SwitchSpring SwitchSpring::advanced(double target, double seconds) const {
	const auto natural = std::sqrt(kSpringStiffness);
	const auto decay = kSpringDamping * natural;
	const auto damped = natural
		* std::sqrt(1. - kSpringDamping * kSpringDamping);
	const auto cosine = value - target;
	const auto sine = (decay * cosine + velocity) / damped;
	const auto envelope = std::exp(-decay * seconds);
	const auto c = std::cos(damped * seconds);
	const auto s = std::sin(damped * seconds);
	const auto displacement = envelope * (cosine * c + sine * s);
	return {
		.value = target + displacement,
		.velocity = envelope * damped * (sine * c - cosine * s)
			- decay * displacement,
	};
}

bool SwitchSpring::settled(double target) const {
	return (std::abs(value - target) < kSpringValueThreshold)
		&& (std::abs(velocity) < kSpringVelocityThreshold);
}

void PaintSwitch(
		QPainter &p,
		const QRectF &rect,
		const SwitchColors &colors,
		const SwitchState &state) {
	const auto progress = std::clamp(state.progress, 0., 1.);
	const auto trackColor = Lerp(colors.track, colors.trackActive, progress);
	const auto scale = rect.height() / kTrackHeight;

	p.save();
	p.setRenderHint(QPainter::Antialiasing);
	p.translate(rect.center());
	p.scale(scale, scale);

	const auto track = QRectF(
		-kTrackWidth / 2.,
		-kTrackHeight / 2.,
		kTrackWidth,
		kTrackHeight);
	p.setPen(Qt::NoPen);
	p.setBrush(trackColor);
	p.drawRoundedRect(track, kTrackHeight / 2., kTrackHeight / 2.);

	const auto direction = state.mirrored ? -1. : 1.;
	p.translate(
		(direction
			* (state.progress * 2. - 1.)
			* (kTrackWidth - kThumbBox)
			/ 2.),
		0.);

	if (state.rippleOpacity > 0.) {
		const auto radius = kRippleRadius
			* Lerp(kRippleStartRatio, 1., state.rippleExpand);
		const auto shift = (kRippleRadius - radius)
			* (state.rippleActive ? -direction : direction);
		p.setBrush(WithOpacity(
			state.rippleActive ? colors.trackActive : colors.track,
			state.rippleOpacity * kRippleOpacity));
		p.drawEllipse(QPointF(shift, 0.), radius, radius);
	}

	const auto thumb = ThumbRect(state);
	p.setBrush(Lerp(colors.thumb, colors.thumbActive, progress));
	p.drawRoundedRect(thumb, thumb.height() / 2., thumb.height() / 2.);

	const auto paintIcon = [&](double shown, auto &&paint) {
		if (shown > 0.) {
			const auto iconScale = shown * kIconSize / kIconGrid;
			p.save();
			p.scale(iconScale, iconScale);
			paint();
			p.restore();
		}
	};
	paintIcon(state.locked, [&] { PaintLockIcon(p, trackColor); });
	if (state.checkIcon) {
		paintIcon(1. - state.locked, [&] {
			PaintCheckIcon(p, trackColor, progress);
		});
	} else if (state.clock > 0.) {
		paintIcon(1. - state.locked, [&] {
			PaintClockIcon(p, trackColor, state.clock);
		});
	}
	p.restore();
}

} // namespace AyuUi
