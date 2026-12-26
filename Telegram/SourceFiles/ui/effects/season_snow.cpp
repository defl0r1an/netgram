/*
This file is part of netgram, based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "ui/effects/season_snow.h"

#include "base/unique_qptr.h"
#include "ui/effects/animation_value.h"
#include "ui/power_saving.h"
#include "ui/rp_widget.h"
#include "styles/style_widgets.h"

#include <QtCore/QTimer>
#include <QtGui/QPainter>
#include <QtGui/QRegion>
#include <QtWidgets/QApplication>
#include <algorithm>
#include <array>
#include <cmath>

namespace Ui {
namespace {

constexpr auto kMaxFlakes = 24;
constexpr auto kFrameMs = 50;

class SnowLayer final : public RpWidget {
public:
	explicit SnowLayer(QWidget *parent) : RpWidget(parent) {
		setAttribute(Qt::WA_TransparentForMouseEvents);
		setFocusPolicy(Qt::NoFocus);
		lower();

		_timer.setInterval(kFrameMs);
		connect(&_timer, &QTimer::timeout, this, [=] {
			if (!canAnimate()) {
				refresh();
				return;
			}
			_seconds += kFrameMs / 1000.;
			advance();
		});
		connect(qApp, &QGuiApplication::applicationStateChanged, this, [=] {
			refresh();
		});
		windowActiveValue() | rpl::on_next([=] { refresh(); }, lifetime());
		PowerSaving::Changes() | rpl::on_next([=] { refresh(); }, lifetime());
		anim::Disables() | rpl::on_next([=] { refresh(); }, lifetime());
	}

private:
	[[nodiscard]] bool canAnimate() const {
		return isVisible()
			&& !size().isEmpty()
			&& window()->isActiveWindow()
			&& !window()->isMinimized()
			&& QGuiApplication::applicationState() == Qt::ApplicationActive
			&& !anim::Disabled()
			&& !On(PowerSaving::kAnimations)
			&& !On(PowerSaving::kChatBackground)
			&& !On(PowerSaving::kChatEffects);
	}

	void refresh() {
		if (canAnimate()) {
			if (!_timer.isActive()) {
				advance();
				_timer.start();
			}
		} else {
			pause();
		}
	}

	void pause() {
		_timer.stop();
		if (!_damage.isEmpty()) {
			update(_damage);
			_damage = QRegion();
			_count = 0;
		}
	}

	void showEvent(QShowEvent *e) override {
		RpWidget::showEvent(e);
		refresh();
	}
	void hideEvent(QHideEvent *e) override {
		pause();
		RpWidget::hideEvent(e);
	}
	void resizeEvent(QResizeEvent *e) override {
		RpWidget::resizeEvent(e);
		refresh();
	}

	void advance() {
		const auto unit = style::ConvertScale(8);
		const auto density = 30000. * (unit / 8.) * (unit / 8.);
		_count = std::clamp(
			int(double(width()) * height() / density),
			3,
			kMaxFlakes);
		auto dirty = QRegion();
		const auto span = height() + 2 * unit;
		for (auto i = 0; i != _count; ++i) {
			const auto x = width() * (((i * 613 + 83) % 991) / 991.)
				+ unit * std::sin(i * 1.7 + _seconds * 0.75);
			const auto y = std::fmod(
				span * (((i * 347 + 193) % 983) / 983.)
					+ _seconds * unit * (2.5 + (i % 5) * 0.6),
				double(span)) - unit;
			_points[i] = QPointF(x, y);
			dirty += QRect(int(x) - unit, int(y) - unit, 2 * unit, 2 * unit);
		}
		// Invalidate only the previous and current positions.
		update(_damage | dirty);
		_damage = std::move(dirty);
	}

	void paintEvent(QPaintEvent *) override {
		const auto dark = (st::windowBg->c.lightness() < 128);
		const auto tint = dark
			? QColor(239, 248, 255, 120)
			: QColor(92, 152, 202, 105);
		const auto unit = style::ConvertScale(8) / 8.;
		auto p = QPainter(this);
		p.setRenderHint(QPainter::Antialiasing);
		for (auto i = 0; i != _count; ++i) {
			const auto point = _points[i];
			if ((i % 4) == 0) {
				p.save();
				p.translate(point);
				p.rotate(15. * _seconds + i * 31.);
				p.setPen(QPen(tint, unit, Qt::SolidLine, Qt::RoundCap));
				for (auto j = 0; j != 3; ++j) {
					p.drawLine(QLineF(-3.5 * unit, 0., 3.5 * unit, 0.));
					p.rotate(60.);
				}
				p.restore();
			} else {
				const auto radius = unit * (1. + 0.4 * (i % 3));
				p.setPen(Qt::NoPen);
				p.setBrush(tint);
				p.drawEllipse(point, radius, radius);
			}
		}
	}

	QTimer _timer;
	std::array<QPointF, kMaxFlakes> _points;
	QRegion _damage;
	int _count = 0;
	double _seconds = 0.;
};

} // namespace

void AttachSeasonSnow(
		not_null<RpWidget*> parent,
		rpl::producer<bool> enabled,
		rpl::producer<QRect> bounds,
		rpl::producer<bool> visible) {
	const auto layer = parent->lifetime().make_state<base::unique_qptr<SnowLayer>>();
	rpl::combine(
		std::move(enabled),
		std::move(visible)
	) | rpl::map([](bool enabled, bool visible) {
		return enabled && visible;
	}) | rpl::distinct_until_changed(
	) | rpl::on_next([=, bounds = std::move(bounds)](bool shown) {
		if (!shown) {
			layer->reset();
			return;
		}
		const auto snow = layer->emplace(parent.get());
		rpl::duplicate(bounds) | rpl::on_next([=](QRect rect) {
			snow->setGeometry(rect);
		}, snow->lifetime());
		snow->show();
	}, parent->lifetime());
}

} // namespace Ui
