/*
This file is part of netgram, based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <rpl/producer.h>
#include <QtCore/QByteArray>
#include <QtCore/QDate>

namespace Settings::Builder {
class SectionBuilder;
} // namespace Settings::Builder

namespace Netgram::Appearance {

void Build(Settings::Builder::SectionBuilder &builder);
void Initialize();
void NotifySystemTimeChanged();

// An empty pack restores the bundled icons.
[[nodiscard]] QByteArray CurrentPack();
[[nodiscard]] QByteArray SamplePack();
[[nodiscard]] bool InstallPack(const QByteArray &serialized);

[[nodiscard]] QDate SnowLastDay(QDate today);
[[nodiscard]] rpl::producer<bool> SnowEnabledValue();

} // namespace Netgram::Appearance
