// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <QtGui/QColor>
#include <QtCore/QRectF>

class QPainter;

namespace AyuUi {

struct SwitchColors {
	QColor track;
	QColor trackActive;
	QColor thumb;
	QColor thumbActive;
};

struct SwitchState {
	double progress = 0.;
	double pressed = 0.;
	double locked = 0.;
	double clock = 0.;
	double rippleExpand = 0.;
	double rippleOpacity = 0.;
	bool rippleActive = false;
	bool checked = false;
	bool checkIcon = false;
	bool mirrored = false;
};

struct SwitchSpring {
	double value = 0.;
	double velocity = 0.;

	[[nodiscard]] SwitchSpring advanced(double target, double seconds) const;
	[[nodiscard]] bool settled(double target) const;
};

void PaintSwitch(
	QPainter &p,
	const QRectF &rect,
	const SwitchColors &colors,
	const SwitchState &state);

} // namespace AyuUi
