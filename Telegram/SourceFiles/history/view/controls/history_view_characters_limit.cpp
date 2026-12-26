/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "history/view/controls/history_view_characters_limit.h"

#include "ayu/ayu_settings.h"
#include "ui/rect.h"
#include "ui/widgets/fields/input_field.h"
#include "styles/style_widgets.h"

#include "styles/style_chat_helpers.h"

#include <algorithm>

namespace {

constexpr auto kMinus = QChar(0x2212);
constexpr auto kLimit = int(999);

[[nodiscard]] int CountDigits(int n) {
	return n == 0 ? 1 : static_cast<int>(std::log10(std::abs(n))) + 1;
}

} // namespace

namespace HistoryView::Controls {

int CountMessageCharacters(not_null<Ui::InputField*> field, bool trim) {
	const auto &tags = field->getMarkdownTags();
	const auto formatted = std::any_of(tags.begin(), tags.end(), [](const auto &tag) {
		return tag.closed;
	});
	if (!formatted && !trim) {
		return Ui::ComputeFieldCharacterCount(field);
	}
	auto text = formatted
		? field->getTextWithAppliedMarkdown().text
		: field->getLastText();
	if (trim) {
		text = text.trimmed();
	}
	return Ui::ComputeRealUnicodeCharactersCount(text);
}

CharactersLimitLabel::CharactersLimitLabel(
	not_null<Ui::RpWidget*> parent,
	not_null<Ui::RpWidget*> widgetToAlign,
	style::align align,
	QMargins margins)
: Ui::FlatLabel(parent, st::historyCharsLimitationLabel)
, _widgetToAlign(widgetToAlign)
, _position((align == style::al_top)
	? Fn<void(int, const QRect &)>([=](int height, const QRect &g) {
		const auto w = width();
		move(
			g.x() + (g.width() - w) / 2 + margins.left(),
			rect::bottom(g) + margins.top());
	})
	: Fn<void(int, const QRect &)>([=](int height, const QRect &g) {
		const auto w = width();
		move(
			g.x() + (g.width() - w) / 2 + margins.left(),
			g.y() - height - margins.bottom());
	})) {
	setAttribute(Qt::WA_TransparentForMouseEvents);
	Expects((align == style::al_top) || align == style::al_bottom);
	rpl::combine(
		Ui::RpWidget::heightValue(),
		widgetToAlign->geometryValue()
	) | rpl::on_next(_position, lifetime());
}

void CharactersLimitLabel::setLeft(int value) {
	const auto orderChanged = !_initialized
		|| (CountDigits(value) != CountDigits(_lastValue))
		|| ((value > 0) != (_lastValue > 0));
	_initialized = true;
	_lastValue = value;

	if (value > 0) {
		setTextColorOverride(st::historyCharsLimitationLabel.textFg->c);
		Ui::FlatLabel::setText(kMinus
			+ QString::number(std::min(value, kLimit)));
	} else {
		setTextColorOverride(st::windowSubTextFg->c);
		Ui::FlatLabel::setText(QString::number(-value));
	}

	if (orderChanged) {
		_position(height(), _widgetToAlign->geometry());
	}
}

void InstallTextCounter(not_null<Ui::InputField*> field) {
	const auto label = Ui::CreateChild<Ui::FlatLabel>(
		field.get(),
		QString(),
		st::defaultInputFieldLimit);
	label->setAttribute(Qt::WA_TransparentForMouseEvents);
	const auto space = st::defaultInputFieldLimit.style.font->width(
		u"0000 "_q);
	const auto update = [=] {
		const auto enabled = AyuSettings::getInstance().showCharacterCounter();
		label->setVisible(enabled && !field->getLastText().isEmpty());
		if (enabled) {
			label->setText(QString::number(Ui::ComputeFieldCharacterCount(field)));
		}
	};
	AyuSettings::getInstance().showCharacterCounterValue(
	) | rpl::on_next([=](bool enabled) {
		field->setAdditionalMargins({ 0, 0, enabled ? space : 0, 0 });
		update();
	}, label->lifetime());
	field->changes() | rpl::on_next(update, label->lifetime());
	rpl::combine(
		field->sizeValue(),
		label->sizeValue()
	) | rpl::on_next([=](QSize, QSize) {
		label->moveToRight(0, field->st().textMargins.top()
			+ field->st().style.font->ascent
			- st::defaultInputFieldLimit.style.font->ascent);
	}, label->lifetime());
}

} // namespace HistoryView::Controls
