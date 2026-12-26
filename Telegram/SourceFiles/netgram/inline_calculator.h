#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QDate>
#include <QtCore/QHash>
#include <QtCore/QString>

namespace Netgram::Calculator {

inline constexpr auto kMaxInput = 192;
inline constexpr auto kMaxRateBytes = 128 * 1024;

struct Rates {
	QDate date;
	QHash<QString, double> rublesPerUnit;
};

enum class State {
	Empty,
	Examples,
	Invalid,
	Ready,
	NeedRates,
	NoQuote,
};

struct Result {
	State state = State::Empty;
	QString text;
	bool currency = false;
};

// Parsing is independent of the UI, network and per-account state.
[[nodiscard]] Rates ParseRates(const QByteArray &xml);
[[nodiscard]] Result Evaluate(const QString &input, const Rates &rates = {});

} // namespace Netgram::Calculator
