// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ayu_material_switch.h"

#include "ui/style/style_core.h"
#include "styles/style_widgets.h"

#include <QtCore/QEasingCurve>

namespace AyuUi {
namespace {

constexpr auto kPressedDuration = crl::time(100);
constexpr auto kLockedDuration = crl::time(380);
constexpr auto kClockDuration = crl::time(200);
constexpr auto kRippleExpandDuration = crl::time(225);
constexpr auto kRippleFadeInDuration = crl::time(75);
constexpr auto kRippleFadeOutDuration = crl::time(150);

[[nodiscard]] QEasingCurve CubicBezier(QPointF c1, QPointF c2) {
	auto result = QEasingCurve(QEasingCurve::BezierSpline);
	result.addCubicBezierSegment(c1, c2, QPointF(1., 1.));
	return result;
}

[[nodiscard]] float64 EaseStandard(float64 delta, float64 dt) {
	static const auto curve = CubicBezier({ 0.2, 0. }, { 0., 1. });
	return delta * curve.valueForProgress(dt);
}

[[nodiscard]] float64 EaseOutQuint(float64 delta, float64 dt) {
	static const auto curve = CubicBezier({ 0.23, 1. }, { 0.32, 1. });
	return delta * curve.valueForProgress(dt);
}

[[nodiscard]] float64 EaseRipple(float64 dt) {
	static const auto curve = CubicBezier({ 0.4, 0. }, { 0.2, 1. });
	return curve.valueForProgress(dt);
}

[[nodiscard]] float64 Elapsed(
		crl::time from,
		crl::time now,
		crl::time duration) {
	const auto full = float64(duration * anim::SlowMultiplier());
	return anim::Disabled()
		? 1.
		: std::clamp((now - from) / full, 0., 1.);
}

[[nodiscard]] SwitchColors ToggleColors(const style::Toggle &st) {
	return {
		.track = st.untoggledFg->c,
		.trackActive = st.toggledFg->c,
		.thumb = st.untoggledBg->c,
		.thumbActive = st.toggledBg->c,
	};
}

} // namespace

MaterialSwitch::MaterialSwitch(Fn<void()> update)
: _update(std::move(update))
, _springAnimation([=](crl::time now) { return springCallback(now); })
, _rippleAnimation([=](crl::time now) { return rippleCallback(now); }) {
}

void MaterialSwitch::toggle(bool checked, float64 from) {
	_springStart = toggling() ? _spring : SwitchSpring{ .value = from };
	_spring = _springStart;
	_springTarget = checked ? 1. : 0.;
	_springAnimation.start();
}

bool MaterialSwitch::springCallback(crl::time now) {
	const auto elapsed = (now - _springAnimation.started())
		/ (1000. * anim::SlowMultiplier());
	_spring = _springStart.advanced(_springTarget, elapsed);
	const auto finished = anim::Disabled() || _spring.settled(_springTarget);
	if (finished) {
		_spring = { .value = _springTarget };
	}
	_update();
	return !finished;
}

void MaterialSwitch::setPressed(bool pressed, bool checked) {
	if (_pressed == pressed) {
		return;
	}
	_pressed = pressed;
	_pressedAnimation.start(
		_update,
		pressed ? 0. : 1.,
		pressed ? 1. : 0.,
		kPressedDuration,
		EaseStandard);
	if (pressed) {
		_ripplePressed = crl::now();
		_rippleReleased = 0;
		_rippleActive = checked;
	} else {
		_rippleReleased = std::max(
			crl::now(),
			_ripplePressed + kRippleExpandDuration * anim::SlowMultiplier());
	}
	_rippleAnimation.start();
}

bool MaterialSwitch::rippleCallback(crl::time now) {
	const auto finished = anim::Disabled()
		|| (_rippleReleased
			? (Elapsed(_rippleReleased, now, kRippleFadeOutDuration) == 1.)
			: (Elapsed(_ripplePressed, now, kRippleExpandDuration) == 1.));
	if (finished && _rippleReleased) {
		_ripplePressed = _rippleReleased = 0;
	}
	_update();
	return !finished;
}

float64 MaterialSwitch::rippleOpacity(crl::time now) const {
	if (!_ripplePressed) {
		return 0.;
	}
	const auto shown = Elapsed(_ripplePressed, now, kRippleFadeInDuration);
	const auto hidden = _rippleReleased
		? Elapsed(_rippleReleased, now, kRippleFadeOutDuration)
		: 0.;
	return shown * (1. - hidden);
}

void MaterialSwitch::setLocked(bool locked) {
	if (_locked == locked) {
		return;
	}
	_locked = locked;
	if (_painted) {
		_lockedAnimation.start(
			_update,
			locked ? 0. : 1.,
			locked ? 1. : 0.,
			kLockedDuration,
			EaseOutQuint);
	}
}

void MaterialSwitch::setClock(bool clock) {
	if (_clock == clock) {
		return;
	}
	_clock = clock;
	if (_painted) {
		_clockAnimation.start(
			_update,
			clock ? 0. : 1.,
			clock ? 1. : 0.,
			kClockDuration,
			anim::sineInOut);
	}
}

void MaterialSwitch::finishAnimating() {
	_springAnimation.stop();
	_pressedAnimation.stop();
	_lockedAnimation.stop();
	_clockAnimation.stop();
	if (_rippleReleased) {
		_rippleAnimation.stop();
		_ripplePressed = _rippleReleased = 0;
	}
}

bool MaterialSwitch::toggling() const {
	return _springAnimation.animating();
}

float64 MaterialSwitch::progress() const {
	return _spring.value;
}

void MaterialSwitch::paint(
		QPainter &p,
		const QRect &rect,
		const style::Toggle &st,
		bool checked,
		float64 progress) {
	_painted = true;

	const auto now = crl::now();
	PaintSwitch(
		p,
		rect,
		ToggleColors(st),
		{
			.progress = toggling() ? _spring.value : progress,
			.pressed = _pressedAnimation.value(_pressed ? 1. : 0.),
			.locked = _lockedAnimation.value(_locked ? 1. : 0.),
			.clock = _clockAnimation.value(_clock ? 1. : 0.),
			.rippleExpand = EaseRipple(
				Elapsed(_ripplePressed, now, kRippleExpandDuration)),
			.rippleOpacity = rippleOpacity(now),
			.rippleActive = _rippleActive,
			.checked = checked,
			.checkIcon = (st.xsize > 0),
			.mirrored = style::RightToLeft(),
		});
}

} // namespace AyuUi
