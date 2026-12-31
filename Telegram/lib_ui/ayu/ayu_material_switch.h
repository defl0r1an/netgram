// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/ayu_switch_painter.h"
#include "ui/effects/animations.h"

namespace style {
struct Toggle;
} // namespace style

namespace AyuUi {

class MaterialSwitch final {
public:
	explicit MaterialSwitch(Fn<void()> update);

	void toggle(bool checked, float64 from);
	void setPressed(bool pressed, bool checked);
	void setLocked(bool locked);
	void setClock(bool clock);
	void finishAnimating();

	[[nodiscard]] bool toggling() const;
	[[nodiscard]] float64 progress() const;

	void paint(
		QPainter &p,
		const QRect &rect,
		const style::Toggle &st,
		bool checked,
		float64 progress);

private:
	bool springCallback(crl::time now);
	bool rippleCallback(crl::time now);
	[[nodiscard]] float64 rippleOpacity(crl::time now) const;

	const Fn<void()> _update;

	Ui::Animations::Basic _springAnimation;
	SwitchSpring _springStart;
	SwitchSpring _spring;
	float64 _springTarget = 0.;

	Ui::Animations::Basic _rippleAnimation;
	crl::time _ripplePressed = 0;
	crl::time _rippleReleased = 0;
	bool _rippleActive = false;

	Ui::Animations::Simple _pressedAnimation;
	Ui::Animations::Simple _lockedAnimation;
	Ui::Animations::Simple _clockAnimation;
	bool _pressed = false;
	bool _locked = false;
	bool _clock = false;
	bool _painted = false;

};

} // namespace AyuUi
