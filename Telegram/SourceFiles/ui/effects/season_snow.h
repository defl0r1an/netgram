/*
This file is part of netgram, based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/basic_types.h"

#include <rpl/producer.h>
#include <QtCore/QRect>

namespace Ui {

class RpWidget;

void AttachSeasonSnow(
	not_null<RpWidget*> parent,
	rpl::producer<bool> enabled,
	rpl::producer<QRect> bounds,
	rpl::producer<bool> visible);

} // namespace Ui
