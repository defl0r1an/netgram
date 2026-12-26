#include "netgram/inline_calculator.h"

#include <QtCore/QDateTime>
#include <QtCore/QRegularExpression>
#include <QtCore/QStringList>
#include <QtCore/QTimeZone>
#include <QtCore/QXmlStreamReader>

#include <cmath>
#include <limits>

namespace Netgram::Calculator {
namespace {

constexpr auto kMaxDepth = 24;
constexpr auto kInvalid = std::numeric_limits<double>::quiet_NaN();

struct Value {
	double number = kInvalid;
	bool percent = false;
};

// Only the operators below can be evaluated. Even incomplete drafts are
// bounded both by input length and by the nesting limit.
class Arithmetic final {
public:
	explicit Arithmetic(const QString &input) : _input(input) {
	}

	[[nodiscard]] double parse() {
		const auto result = sum(0);
		skip();
		return (_position == _input.size()) ? result.number : kInvalid;
	}

private:
	void skip() {
		while (_position < _input.size() && _input.at(_position).isSpace()) {
			++_position;
		}
	}
	bool take(QChar ch) {
		skip();
		if (_position < _input.size() && _input.at(_position) == ch) {
			++_position;
			return true;
		}
		return false;
	}
	Value sum(int depth) {
		auto v = product(depth);
		while (std::isfinite(v.number)) {
			const auto plus = take('+');
			if (!plus && !take('-')) {
				break;
			}
			const auto term = product(depth);
			// A bare discount or markup is relative to the subtotal.
			const auto add = term.percent ? v.number * term.number : term.number;
			v = { v.number + (plus ? add : -add) };
		}
		return v;
	}
	Value product(int depth) {
		auto v = unary(depth);
		while (std::isfinite(v.number)) {
			const auto multiply = take('*') || take('x') || take(u'х');
			if (!multiply && !take('/')) {
				break;
			}
			const auto term = unary(depth).number;
			if (!std::isfinite(term) || (!multiply && term == 0.)) {
				return {};
			}
			v = { multiply ? v.number * term : v.number / term };
		}
		return v;
	}
	Value unary(int depth) {
		if (depth > kMaxDepth) {
			return {};
		}
		const auto minus = take('-');
		if (minus || take('+')) {
			auto v = unary(depth + 1);
			if (minus) {
				v.number = -v.number;
			}
			return v;
		}
		auto v = primary(depth);
		if (!std::isfinite(v.number)) {
			return {};
		}
		if (take('%')) {
			v = { v.number / 100., true };
		}
		if (take('^')) {
			const auto power = unary(depth + 1).number;
			if (!std::isfinite(power)
				|| (v.number == 0. && power <= 0.)
				|| (v.number < 0. && std::trunc(power) != power)) {
				return {};
			}
			v = { std::pow(v.number, power) };
		}
		return v;
	}
	Value primary(int depth) {
		if (take('(')) {
			const auto v = sum(depth + 1);
			return take(')') ? v : Value();
		}
		if (take(u'π')) {
			return { std::acos(-1.) };
		}
		if (take(u'√')) {
			const auto arg = unary(depth + 1).number;
			return { (arg >= 0.) ? std::sqrt(arg) : kInvalid };
		}
		const auto start = _position;
		while (_position < _input.size() && _input.at(_position).isLetter()) {
			++_position;
		}
		if (_position != start) {
			const auto name = _input.mid(start, _position - start);
			if (name == u"pi"_q) {
				return { std::acos(-1.) };
			} else if (name == u"e"_q) {
				return { std::exp(1.) };
			} else if (!take('(')) {
				return {};
			}
			const auto arg = sum(depth + 1).number;
			if (!std::isfinite(arg) || !take(')')) {
				return {};
			} else if (name == u"sqrt"_q && arg >= 0.) {
				return { std::sqrt(arg) };
			} else if (name == u"abs"_q) {
				return { std::abs(arg) };
			} else if (name == u"round"_q) {
				return { std::round(arg) };
			}
			return {};
		}
		auto dot = false;
		while (_position < _input.size()) {
			const auto ch = _input.at(_position);
			if (ch == '.' && !dot) {
				dot = true;
			} else if (!ch.isDigit()) {
				break;
			}
			++_position;
		}
		if (start == _position) {
			return {};
		}
		if (_position < _input.size() && _input.at(_position) == 'e') {
			++_position;
			if (_position < _input.size()
				&& (_input.at(_position) == '+' || _input.at(_position) == '-')) {
				++_position;
			}
			while (_position < _input.size() && _input.at(_position).isDigit()) {
				++_position;
			}
		}
		auto ok = false;
		const auto number = _input.mid(start, _position - start).toDouble(&ok);
		return { ok ? number : kInvalid };
	}

	const QString &_input;
	qsizetype _position = 0;

};

[[nodiscard]] QString Number(double value, bool comma, int precision = 13) {
	if (value == 0.) {
		return u"0"_q;
	}
	auto text = QString::number(value, 'g', precision);
	if (comma) {
		text.replace('.', ',');
	}
	return text;
}

[[nodiscard]] double Expression(QString text) {
	static const auto of = QRegularExpression(uR"(%\s*(от|of)\s*)"_q);
	text.replace(of, u"%*"_q);
	text.replace(u'×', '*');
	text.replace(u'÷', '/');
	text.replace(u'−', '-');
	text.replace(',', '.');
	return Arithmetic(text).parse();
}

enum class Kind {
	Length,
	Mass,
	Time,
	Area,
	Volume,
	Temperature,
	Speed,
	Data,
};

struct Unit {
	Kind kind;
	double factor;
	double offset;
	QString label;
};

[[nodiscard]] const QHash<QString, Unit> &Units() {
	static const auto units = [] {
		auto result = QHash<QString, Unit>();
		const auto add = [&](
				Kind kind,
				double factor,
				const QString &names,
				double offset = 0.) {
			const auto list = names.split('|');
			const auto unit = Unit{ kind, factor, offset, list.front() };
			for (const auto &name : list) {
				result.insert(name.toLower(), unit);
			}
		};
		add(Kind::Length, 0.001, u"mm|мм|миллиметр|миллиметров"_q);
		add(Kind::Length, 0.01, u"cm|см|сантиметр|сантиметров"_q);
		add(Kind::Length, 1., u"m|м|meter|meters|метр|метра|метры|метров"_q);
		add(Kind::Length, 1000., u"km|км|kilometers|километр|километра|километры|километров"_q);
		add(Kind::Length, 0.0254, u"in|inch|inches|дюйм|дюйма|дюймы|дюймов"_q);
		add(Kind::Length, 0.3048, u"ft|foot|feet|фут|фута|футы|футов"_q);
		add(Kind::Length, 0.9144, u"yd|yard|yards|ярд|ярды|ярдов"_q);
		add(Kind::Length, 1609.344, u"mi|mile|miles|миля|мили|миль"_q);

		add(Kind::Mass, 0.001, u"mg|мг"_q);
		add(Kind::Mass, 1., u"g|г|гр|gram|grams|грамм|грамма|граммы|граммов"_q);
		add(Kind::Mass, 1000., u"kg|кг|kilogram|kilograms|килограмм|килограммы|килограммов"_q);
		add(Kind::Mass, 1.e6, u"t|т|tonne|tonnes|тонна|тонны|тонн"_q);
		add(Kind::Mass, 453.59237, u"lb|lbs|pound|pounds|фунт|фунта|фунты|фунтов"_q);
		add(Kind::Mass, 28.349523125, u"oz|ounce|ounces|унция|унции|унций"_q);

		add(Kind::Time, 0.001, u"ms|мс"_q);
		add(Kind::Time, 1., u"s|sec|second|seconds|с|сек|секунда|секунды|секунд"_q);
		add(Kind::Time, 60., u"min|minute|minutes|мин|минута|минуты|минут"_q);
		add(Kind::Time, 3600., u"h|hr|hour|hours|ч|час|часа|часы|часов"_q);
		add(Kind::Time, 86400., u"d|day|days|д|день|дня|дни|дней|сутки|суток"_q);
		add(Kind::Time, 604800., u"wk|week|weeks|нед|неделя|недели|недель"_q);

		add(Kind::Area, 0.0001, u"cm²|cm2|см²|см2"_q);
		add(Kind::Area, 1., u"m²|m2|м²|м2"_q);
		add(Kind::Area, 1.e4, u"ha|га|гектар|гектары|гектаров"_q);
		add(Kind::Area, 1.e6, u"km²|km2|км²|км2"_q);
		add(Kind::Area, 0.09290304, u"ft²|ft2"_q);
		add(Kind::Volume, 0.001, u"ml|мл|см³|см3|cm³|cm3"_q);
		add(Kind::Volume, 1., u"L|л|liter|liters|литр|литра|литры|литров"_q);
		add(Kind::Volume, 1000., u"m³|m3|м³|м3"_q);
		add(Kind::Volume, 3.785411784, u"US gal|gal|галлон"_q);

		add(Kind::Temperature, 1., u"°C|c|celsius|°с|цельсий"_q);
		add(Kind::Temperature, 5. / 9., u"°F|f|fahrenheit|фаренгейт"_q, -32.);
		add(Kind::Temperature, 1., u"K|к|kelvin|кельвин"_q, -273.15);
		add(Kind::Speed, 1., u"m/s|м/с"_q);
		add(Kind::Speed, 1. / 3.6, u"km/h|км/ч|kph|kmh"_q);
		add(Kind::Speed, 0.44704, u"mph|mi/h"_q);

		add(Kind::Data, 0.125, u"bit|bits|бит|бита|битов"_q);
		add(Kind::Data, 1., u"B|byte|bytes|б|байт|байта|байты|байтов"_q);
		add(Kind::Data, 1.e3, u"KB|кб"_q);
		add(Kind::Data, 1.e6, u"MB|мб"_q);
		add(Kind::Data, 1.e9, u"GB|гб"_q);
		add(Kind::Data, 1.e12, u"TB|тб"_q);
		add(Kind::Data, 1024., u"KiB|киб"_q);
		add(Kind::Data, 1048576., u"MiB|миб"_q);
		add(Kind::Data, 1073741824., u"GiB|гиб"_q);
		add(Kind::Data, 1099511627776., u"TiB|тиб"_q);
		return result;
	}();
	return units;
}

[[nodiscard]] Result ConvertUnits(
		double value,
		const Unit &from,
		const Unit &to,
		bool comma) {
	if (from.kind != to.kind) {
		return {};
	}
	const auto base = (value + from.offset) * from.factor;
	if (from.kind == Kind::Temperature && base < -273.15 - 1.e-10) {
		return {};
	}
	auto converted = base / to.factor - to.offset;
	if (!std::isfinite(converted)) {
		return {};
	}
	if (from.kind == Kind::Temperature && std::abs(converted) < 1.e-12) {
		converted = 0.;
	}
	return { State::Ready, Number(converted, comma) + ' ' + to.label };
}

[[nodiscard]] QTimeZone Zone(const QString &name) {
	static const auto offset = QRegularExpression(
		uR"(^(?:utc|gmt)(?:([+-])([0-9]{1,2})(?::?([0-9]{2}))?)?$)"_q);
	const auto key = name.toLower();
	const auto match = offset.match(key);
	if (match.hasMatch()) {
		const auto hour = match.captured(2).toInt();
		const auto minute = match.captured(3).toInt();
		const auto seconds = (hour * 60 + minute) * 60;
		if (minute >= 60 || seconds > 14 * 3600) {
			return {};
		}
		return QTimeZone(match.captured(1) == u"-"_q ? -seconds : seconds);
	}
	static const auto locations = QHash<QString, QByteArray>{
		{ u"z"_q, "UTC" },
		{ u"msk"_q, "Europe/Moscow" },
		{ u"мск"_q, "Europe/Moscow" },
		{ u"москва"_q, "Europe/Moscow" },
		{ u"moscow"_q, "Europe/Moscow" },
		{ u"екб"_q, "Asia/Yekaterinburg" },
		{ u"екатеринбург"_q, "Asia/Yekaterinburg" },
		{ u"новосибирск"_q, "Asia/Novosibirsk" },
		{ u"владивосток"_q, "Asia/Vladivostok" },
		{ u"токио"_q, "Asia/Tokyo" },
		{ u"tokyo"_q, "Asia/Tokyo" },
		{ u"дубай"_q, "Asia/Dubai" },
		{ u"dubai"_q, "Asia/Dubai" },
		{ u"пекин"_q, "Asia/Shanghai" },
		{ u"beijing"_q, "Asia/Shanghai" },
		{ u"алматы"_q, "Asia/Almaty" },
		{ u"ташкент"_q, "Asia/Tashkent" },
		{ u"лондон"_q, "Europe/London" },
		{ u"london"_q, "Europe/London" },
		{ u"париж"_q, "Europe/Paris" },
		{ u"paris"_q, "Europe/Paris" },
		{ u"берлин"_q, "Europe/Berlin" },
		{ u"berlin"_q, "Europe/Berlin" },
		{ u"стамбул"_q, "Europe/Istanbul" },
		{ u"istanbul"_q, "Europe/Istanbul" },
		{ u"минск"_q, "Europe/Minsk" },
		{ u"нью-йорк"_q, "America/New_York" },
		{ u"new york"_q, "America/New_York" },
		{ u"лос-анджелес"_q, "America/Los_Angeles" },
		{ u"los angeles"_q, "America/Los_Angeles" },
		{ u"сан-франциско"_q, "America/Los_Angeles" },
		{ u"san francisco"_q, "America/Los_Angeles" },
		{ u"сидней"_q, "Australia/Sydney" },
		{ u"sydney"_q, "Australia/Sydney" },
	};
	if (const auto i = locations.constFind(key); i != locations.cend()) {
		return QTimeZone(*i);
	}
	// Permit explicit IANA names, but never arbitrary paths or POSIX rules.
	static const auto iana = QRegularExpression(
		uR"(^[A-Za-z]+(?:/[A-Za-z0-9_+-]+){1,2}$)"_q);
	return iana.match(name).hasMatch()
		? QTimeZone(name.toLatin1())
		: QTimeZone();
}

[[nodiscard]] Result ConvertTime(const QString &left, const QString &right) {
	static const auto pattern = QRegularExpression(
		uR"(^(?:([0-9]{4}-[0-9]{2}-[0-9]{2}|[0-9]{2}\.[0-9]{2}\.[0-9]{4})\s+)?([0-9]{1,2}):([0-9]{2})\s+(.+)$)"_q);
	const auto match = pattern.match(left);
	if (!match.hasMatch()) {
		return {};
	}
	const auto from = Zone(match.captured(4));
	const auto to = Zone(right);
	if (!from.isValid() || !to.isValid()) {
		return {};
	}
	const auto day = match.captured(1);
	const auto date = day.isEmpty()
		? QDateTime::currentDateTimeUtc().toTimeZone(from).date()
		: QDate::fromString(day, day.contains('.') ? u"dd.MM.yyyy"_q : u"yyyy-MM-dd"_q);
	const auto time = QTime(match.captured(2).toInt(), match.captured(3).toInt());
	if (!date.isValid() || !time.isValid()) {
		return {};
	}
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
	const auto local = QDateTime(date, time, from, QDateTime::TransitionResolution::Reject);
#else
	const auto local = QDateTime(date, time, from);
#endif
	if (!local.isValid() || local.date() != date || local.time() != time) {
		return {};
	}
	const auto converted = local.toTimeZone(to);
	if (!converted.isValid()) {
		return {};
	}
	const auto includeDate = !day.isEmpty() || converted.date() != date;
	return {
		State::Ready,
		converted.toString(includeDate ? u"yyyy-MM-dd HH:mm"_q : u"HH:mm"_q)
			+ ' ' + right,
	};
}

[[nodiscard]] QString Currency(const QString &name, const Rates &rates) {
	static const auto aliases = QHash<QString, QString>{
		{ u"₽"_q, u"RUB"_q }, { u"р"_q, u"RUB"_q },
		{ u"руб"_q, u"RUB"_q }, { u"рубль"_q, u"RUB"_q },
		{ u"рубля"_q, u"RUB"_q }, { u"рубли"_q, u"RUB"_q },
		{ u"рублей"_q, u"RUB"_q },
		{ u"$"_q, u"USD"_q }, { u"доллар"_q, u"USD"_q },
		{ u"доллара"_q, u"USD"_q }, { u"долларов"_q, u"USD"_q },
		{ u"доллары"_q, u"USD"_q },
		{ u"€"_q, u"EUR"_q }, { u"евро"_q, u"EUR"_q },
		{ u"£"_q, u"GBP"_q },
		{ u"тенге"_q, u"KZT"_q }, { u"₸"_q, u"KZT"_q },
		{ u"юань"_q, u"CNY"_q }, { u"юани"_q, u"CNY"_q },
		{ u"юаней"_q, u"CNY"_q },
	};
	const auto alias = aliases.constFind(name.toLower());
	if (alias != aliases.cend()) {
		return *alias;
	}
	const auto code = name.toUpper();
	static const auto known = u"AED AMD AUD AZN BDT BGN BHD BOB BRL BYN CAD "
		u"CHF CNY CUP CZK DKK DZD EGP ETB EUR GBP GEL HKD HUF IDR INR IRR "
		u"JPY KGS KRW KZT MDL MMK MNT NGN NOK NZD OMR PLN QAR RON RSD RUB "
		u"SAR SEK SGD THB TJS TMT TRY UAH USD UZS VND XDR ZAR"_q.split(' ');
	return (known.contains(code) || rates.rublesPerUnit.contains(code))
		? code
		: QString();
}

[[nodiscard]] Result ConvertCurrency(
		double value,
		const QString &from,
		const QString &to,
		bool comma,
		const Rates &rates) {
	const auto source = Currency(from, rates);
	const auto target = Currency(to, rates);
	if (source.isEmpty() || target.isEmpty() || source == target) {
		return {};
	}
	if (!rates.date.isValid()) {
		return { State::NeedRates, {}, true };
	}
	const auto a = rates.rublesPerUnit.value(source);
	const auto b = rates.rublesPerUnit.value(target);
	if (!(a > 0.) || !(b > 0.)) {
		return { State::NoQuote, {}, true };
	}
	const auto result = value * a / b;
	if (!std::isfinite(result)) {
		return {};
	}
	return { State::Ready, Number(result, comma, 10) + ' ' + target, true };
}

[[nodiscard]] bool ReadRate(QXmlStreamReader &xml, Rates &rates) {
	auto code = QString();
	auto nominal = 0;
	auto value = 0.;
	while (xml.readNextStartElement()) {
		if (xml.name() == u"CharCode") {
			code = xml.readElementText().trimmed();
		} else if (xml.name() == u"Nominal") {
			nominal = xml.readElementText().trimmed().toInt();
		} else if (xml.name() == u"Value") {
			value = xml.readElementText().trimmed().replace(',', '.').toDouble();
		} else {
			xml.skipCurrentElement();
		}
	}
	static const auto iso = QRegularExpression(u"^[A-Z]{3}$"_q);
	if (xml.hasError() || !iso.match(code).hasMatch()
		|| rates.rublesPerUnit.contains(code)
		|| nominal <= 0 || !std::isfinite(value) || !(value > 0.)) {
		return false;
	}
	rates.rublesPerUnit.insert(code, value / nominal);
	return true;
}

[[nodiscard]] Result Convert(
		const QString &left,
		const QString &right,
		const Rates &rates) {
	if (left.contains(':')) {
		return ConvertTime(left, right);
	}
	static const auto parts = QRegularExpression(
		uR"(^(?:([$€£₽₸]|[a-zA-Z]{3}(?=\s|[0-9]))\s*(.+)|(.+?)\s*(US gal|[a-zA-Zа-яА-ЯёЁ°$€£₽₸/]+[²³23]?))$)"_q);
	const auto match = parts.match(left);
	if (!match.hasMatch()) {
		return {};
	}
	const auto prefix = !match.captured(1).isEmpty();
	const auto from = match.captured(prefix ? 1 : 4);
	const auto input = match.captured(prefix ? 2 : 3);
	const auto number = Expression(input.toLower());
	if (!std::isfinite(number)) {
		return {};
	}
	const auto comma = input.contains(',');
	const auto &units = Units();
	const auto a = units.constFind(from.toLower());
	const auto b = units.constFind(right.toLower());
	if (a != units.cend() && b != units.cend()) {
		return ConvertUnits(number, *a, *b, comma);
	}
	return ConvertCurrency(number, from, right, comma, rates);
}

} // namespace

Rates ParseRates(const QByteArray &xml) {
	if (xml.isEmpty() || xml.size() > kMaxRateBytes || xml.contains("<!")) {
		return {};
	}
	// The daily feed declares Windows-1251. Only ASCII tags, currency codes,
	// dates and numeric fields are used, so no external codec is needed.
	auto source = QString::fromLatin1(xml);
	if (source.startsWith(u"<?xml"_q)) {
		const auto end = source.indexOf(u"?>"_q);
		if (end < 0 || end > 256) {
			return {};
		}
		source.remove(0, end + 2);
	}
	auto stream = QXmlStreamReader(source);
	if (!stream.readNextStartElement() || stream.name() != u"ValCurs") {
		return {};
	}
	auto rates = Rates();
	rates.date = QDate::fromString(
		stream.attributes().value(u"Date"_q).toString(),
		u"dd.MM.yyyy"_q);
	if (!rates.date.isValid()) {
		return {};
	}
	rates.rublesPerUnit.insert(u"RUB"_q, 1.);
	while (stream.readNextStartElement()) {
		if (stream.name() == u"Valute") {
			if (!ReadRate(stream, rates)) {
				return {};
			}
		} else {
			stream.skipCurrentElement();
		}
	}
	while (!stream.atEnd()) {
		stream.readNext();
	}
	if (stream.hasError()
		|| !rates.rublesPerUnit.contains(u"USD"_q)
		|| !rates.rublesPerUnit.contains(u"EUR"_q)) {
		return {};
	}
	return rates;
}

Result Evaluate(const QString &input, const Rates &rates) {
	if (input.isEmpty() || input.size() > kMaxInput
		|| input.contains('\n') || input.contains('\r')
		|| input.contains(QChar::ParagraphSeparator)
		|| input.contains(QChar::LineSeparator)) {
		return {};
	}
	auto text = input.trimmed();
	const auto explicitMode = text.startsWith('=') || text.endsWith('=');
	if (text == u"="_q) {
		return { State::Examples };
	}
	if (text.startsWith('=')) {
		text.remove(0, 1);
	}
	if (text.endsWith('=')) {
		text.chop(1);
	}
	text = text.trimmed();
	if (!explicitMode) {
		static const auto named = QRegularExpression(
			uR"(^(?:sqrt\(|abs\(|round\(|[a-z]{3}\s*[0-9]))"_q,
			QRegularExpression::CaseInsensitiveOption);
		if (text.isEmpty() || (!text.front().isDigit()
			&& !u"(-√π$€£₽₸"_q.contains(text.front())
			&& !named.match(text).hasMatch())) {
			return {};
		}
	}
	const auto invalid = Result{ explicitMode ? State::Invalid : State::Empty };
	static const auto split = QRegularExpression(
		uR"(\s+(?:в|to)\s+|\s*(?:->|→)\s*)"_q,
		QRegularExpression::CaseInsensitiveOption);
	static const auto in = QRegularExpression(
		uR"(\s+in\s+)"_q,
		QRegularExpression::CaseInsensitiveOption);
	auto separator = split.match(text);
	if (!separator.hasMatch()) {
		separator = in.match(text);
	}
	if (separator.hasMatch()) {
		const auto result = Convert(
			text.left(separator.capturedStart()).trimmed(),
			text.mid(separator.capturedEnd()).trimmed(),
			rates);
		return result.state == State::Empty ? invalid : result;
	}
	if (!explicitMode) {
		// Avoid suggesting a calculation for a bare number, date or percentage.
		static const auto marker = QRegularExpression(
			uR"([+*xXхХ×÷^√(]|%\s*(?:от|of)|[\d)]\s+[-−/]\s+[\d(]|^\d+(?:[.,]\d+)?\s*[-−/]\s*\d+(?:[.,]\d+)?%?$)"_q);
		if (!marker.match(text).hasMatch()) {
			return {};
		}
	}
	const auto number = Expression(text.toLower());
	if (!std::isfinite(number)) {
		return invalid;
	}
	return { State::Ready, Number(number, text.contains(',')) };
}

} // namespace Netgram::Calculator
