#include "netgram/calculator_ui.h"

#include "lang/lang_keys.h"
#include "netgram/inline_calculator.h"
#include "settings.h"
#include "ui/abstract_button.h"
#include "ui/widgets/fields/input_field.h"
#include "styles/style_basic.h"
#include "styles/style_boxes.h"

#include <QtCore/QFile>
#include <QtCore/QPointer>
#include <QtCore/QSaveFile>
#include <QtCore/QTimer>
#include <QtGui/QKeyEvent>
#include <QtGui/QPainter>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>
#include <QtWidgets/QTextEdit>

#include <algorithm>

namespace Netgram::Calculator {
namespace {

[[nodiscard]] QString CachePath() {
	return cWorkingDir().isEmpty()
		? QString()
		: cWorkingDir() + u"tdata/netgram-rates.xml"_q;
}

// Only the public daily bulletin is cached, never the draft or currency pair.
[[nodiscard]] Rates &CachedRates() {
	static auto result = [] {
		const auto path = CachePath();
		auto file = QFile(path);
		return (!path.isEmpty() && file.open(QIODevice::ReadOnly))
			? ParseRates(file.read(kMaxRateBytes + 1))
			: Rates();
	}();
	return result;
}

[[nodiscard]] bool SaveRates(const QByteArray &document) {
	const auto parsed = ParseRates(document);
	if (!parsed.date.isValid() || parsed.date < CachedRates().date) {
		return false;
	}
	CachedRates() = parsed;
	const auto path = CachePath();
	auto file = QSaveFile(path);
	if (!path.isEmpty() && file.open(QIODevice::WriteOnly)
		&& file.write(document) == document.size()) {
		file.commit();
	}
	return true;
}

class Chip final : public Ui::AbstractButton {
public:
	explicit Chip(QWidget *parent) : AbstractButton(parent) {
		setFocusPolicy(Qt::NoFocus);
		hide();
	}

	void setLabel(const QString &label, const QString &note, bool enabled) {
		_label = label;
		_note = note;
		setDisabled(!enabled);
		setPointerCursor(enabled);
		setToolTip(accessibilityName());
		update();
	}

	[[nodiscard]] QString accessibilityName() override {
		return _note.isEmpty() ? _label : _label + '\n' + _note;
	}

private:
	void onStateChanged(State was, StateChangeSource source) override {
		update();
	}

	void paintEvent(QPaintEvent *) override {
		auto p = QPainter(this);
		p.setRenderHint(QPainter::Antialiasing);
		const auto over = !isDisabled() && (isOver() || isDown());
		const auto radius = style::ConvertScale(10);
		const auto inset = style::ConvertScale(11);
		const auto content = rect().adjusted(inset, 0, -inset, 0);
		p.setPen(QPen(st::windowBgOver->c, st::lineWidth));
		p.setBrush(over ? st::windowBgOver->c : st::boxBg->c);
		p.drawRoundedRect(rect().adjusted(1, 1, -1, -1), radius, radius);
		const auto &title = st::semiboldFont;
		const auto &subtitle = st::normalFont;
		const auto h = title->height + subtitle->height;
		const auto line = _note.isEmpty() ? content : QRect(
			content.x(), (height() - h) / 2, content.width(), title->height);
		p.setFont(title->f);
		p.setPen(isDisabled() ? st::windowFg->c : st::windowActiveTextFg->c);
		p.drawText(
			line,
			Qt::AlignVCenter | (_note.isEmpty() ? Qt::AlignHCenter : Qt::AlignLeft),
			title->elided(_label, line.width()));
		if (!_note.isEmpty()) {
			p.setFont(subtitle->f);
			p.setPen(st::windowSubTextFg->c);
			p.drawText(
				QRect(line.x(), line.bottom() + 1, line.width(), subtitle->height),
				Qt::AlignVCenter | Qt::AlignLeft,
				subtitle->elided(_note, line.width()));
		}
	}

	QString _label;
	QString _note;
};

class Preview final : public QObject {
public:
	explicit Preview(not_null<Ui::InputField*> field)
	: QObject(field.get())
	, _field(field.get())
	, _editor(field->rawTextEdit().get()) {
		_timer.setSingleShot(true);
		connect(&_timer, &QTimer::timeout, this, [this] { refresh(); });
		_field->installEventFilter(this);
		_editor->installEventFilter(this);
		if (_field->parentWidget()) {
			_field->parentWidget()->installEventFilter(this);
		}
		field->changes() | rpl::on_next([this] {
			hide();
			_dismissed = false;
			if (_field->getLastText().size() <= kMaxInput && !_field->empty()) {
				_timer.start(85);
			}
		}, _lifetime);
		_timer.start(0);
	}

	~Preview() override {
		delete _main.data();
		delete _action.data();
	}

private:
	bool eventFilter(QObject *watched, QEvent *event) override {
		switch (event->type()) {
		case QEvent::KeyPress: {
			if (watched != _editor || !_main || !_main->isVisible()) {
				break;
			}
			const auto key = static_cast<QKeyEvent*>(event);
			if (key->modifiers() != Qt::NoModifier) {
				break;
			}
			if (key->key() == Qt::Key_Escape) {
				_dismissed = true;
				hide();
				return true;
			} else if (key->key() == Qt::Key_Tab && !_main->isDisabled()) {
				insert();
				return true;
			}
		} break;
		case QEvent::FocusOut:
			if (watched == _editor) {
				hide();
			}
			break;
		case QEvent::Hide:
			hide();
			break;
		case QEvent::Move:
		case QEvent::Resize:
		case QEvent::Show:
		case QEvent::FocusIn:
			if (!_dismissed && !_field->empty()) {
				_timer.start(0);
			}
			break;
		default:
			break;
		}
		return false;
	}

	void hide() {
		_timer.stop();
		if (_main) _main->hide();
		if (_action) _action->hide();
	}

	[[nodiscard]] Result current() const {
		if (_dismissed || !_field->isVisible() || !_editor->hasFocus()
			|| _editor->isReadOnly() || !_field->getTextWithTags().tags.empty()) {
			return {};
		}
		const auto &text = _field->getLastText();
		const auto result = Evaluate(text);
		return result.state == State::NeedRates
			? Evaluate(text, CachedRates())
			: result;
	}

	void insert() {
		const auto result = current();
		if (result.state != State::Ready || result.text != _offered) {
			refresh();
			return;
		}
		hide();
		_field->setTextWithTags(
			{ result.text, {} },
			Ui::InputField::HistoryAction::NewEntry);
		auto cursor = _field->textCursor();
		cursor.movePosition(QTextCursor::End);
		_field->setTextCursor(cursor);
	}

	void requestRates() {
		if (_loading || !current().currency) {
			return;
		}
		_loading = true;
		_failed = false;
		refresh();
		// This is the only network entry point. The button requests the full
		// daily list, with no draft, account identifiers or query parameters.
		const auto manager = new QNetworkAccessManager(this);
		auto request = QNetworkRequest(QUrl(
			u"https://www.cbr.ru/scripts/XML_daily.asp"_q));
		request.setTransferTimeout(10000);
		request.setAttribute(
			QNetworkRequest::RedirectPolicyAttribute,
			QNetworkRequest::ManualRedirectPolicy);
		request.setAttribute(
			QNetworkRequest::CookieLoadControlAttribute,
			QNetworkRequest::Manual);
		request.setAttribute(
			QNetworkRequest::CookieSaveControlAttribute,
			QNetworkRequest::Manual);
		const auto reply = manager->get(request);
		reply->setReadBufferSize(kMaxRateBytes + 1);
		connect(reply, &QNetworkReply::readyRead, reply, [reply] {
			if (reply->bytesAvailable() > kMaxRateBytes) {
				reply->abort();
			}
		});
		connect(reply, &QNetworkReply::finished, this, [this, manager, reply] {
			_loading = false;
			_failed = (reply->error() != QNetworkReply::NoError)
				|| (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 200)
				|| !SaveRates(reply->read(kMaxRateBytes + 1));
			manager->deleteLater();
			refresh();
		});
	}

	void refresh() {
		const auto result = current();
		if (result.state == State::Empty) {
			hide();
			return;
		}
		const auto height = st::semiboldFont->height
			+ st::normalFont->height + style::ConvertScale(12);
		const auto gap = style::ConvertScale(5);
		// Topic composers can have a short wrapper of their own. Pick the
		// closest ancestor with room above the field, within this window.
		auto host = _field->parentWidget();
		while (host && !host->isWindow()
			&& _field->mapTo(host, QPoint()).y() < height + gap) {
			host = host->parentWidget();
		}
		if (!host || host->width() < style::ConvertScale(155)) {
			hide();
			return;
		}
		const auto point = _field->mapTo(host, QPoint());
		if (point.y() < height + gap) {
			hide();
			return;
		}
		if (!_main || !_action || _main->parentWidget() != host) {
			delete _main.data();
			delete _action.data();
			_main = new Chip(host);
			_action = new Chip(host);
			_main->setClickedCallback([this] { insert(); });
			_action->setClickedCallback([this] { requestRates(); });
		}
		_offered = result.text;
		auto title = QString();
		auto note = QString();
		auto action = QString();
		switch (result.state) {
		case State::Ready:
			title = u"= "_q + result.text;
			note = tr::lng_netgram_calc_insert(tr::now);
			break;
		case State::NeedRates:
			title = _failed
				? tr::lng_netgram_calc_rates_failed(tr::now)
				: tr::lng_netgram_calc_rates_needed(tr::now);
			break;
		case State::NoQuote:
			title = tr::lng_netgram_calc_missing(tr::now);
			break;
		case State::Examples:
			title = tr::lng_netgram_calc_examples(tr::now);
			note = tr::lng_netgram_calc_examples_more(tr::now);
			break;
		case State::Invalid:
			title = tr::lng_netgram_calc_invalid(tr::now);
			note = tr::lng_netgram_calc_examples(tr::now);
			break;
		case State::Empty:
			return;
		}
		if (result.currency) {
			const auto date = CachedRates().date;
			note = tr::lng_netgram_calc_rates_source(tr::now);
			if (date.isValid()) {
				note += u" · "_q + date.toString(u"dd.MM.yyyy"_q);
				if (_failed) {
					note = tr::lng_netgram_calc_offline(tr::now) + u" · "_q + note;
				} else if (result.state == State::Ready) {
					note += u" · "_q + tr::lng_netgram_calc_tab(tr::now);
				}
			}
			action = _loading
				? tr::lng_netgram_calc_rates_loading(tr::now)
				: date.isValid()
				? tr::lng_netgram_calc_rates_refresh(tr::now)
				: tr::lng_netgram_calc_rates_load(tr::now);
		}
		const auto padding = style::ConvertScale(24);
		const auto available = host->width() - 2 * gap;
		const auto button = action.isEmpty() ? 0 : std::min(
			available * 2 / 5,
			st::semiboldFont->width(action) + padding);
		const auto extra = button ? button + gap : 0;
		const auto width = std::min(
			available - extra,
			std::max(st::semiboldFont->width(title), st::normalFont->width(note))
				+ padding);
		const auto left = std::clamp(point.x(), gap, host->width() - gap - width - extra);
		const auto top = point.y() - height - gap;
		_main->setLabel(title, note, result.state == State::Ready);
		_main->setGeometry(left, top, width, height);
		_main->show();
		_main->raise();
		if (button) {
			_action->setLabel(action, {}, !_loading);
			_action->setGeometry(left + width + gap, top, button, height);
			_action->show();
			_action->raise();
		} else {
			_action->hide();
		}
	}

	Ui::InputField *const _field;
	QTextEdit *const _editor;
	QPointer<Chip> _main;
	QPointer<Chip> _action;
	QString _offered;
	QTimer _timer;
	bool _dismissed = false;
	bool _loading = false;
	bool _failed = false;
	rpl::lifetime _lifetime;
};

} // namespace

void Attach(not_null<Ui::InputField*> field) {
	new Preview(field);
}

} // namespace Netgram::Calculator
