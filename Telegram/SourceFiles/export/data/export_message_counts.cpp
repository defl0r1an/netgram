/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "export/data/export_message_counts.h"

#include "export/export_settings.h"

namespace Export::Data {

MessagePage InspectMessagePage(
		const MTPmessages_Messages &result,
		const Settings &settings) {
	auto page = MessagePage();
	result.match([&](const MTPDmessages_messagesNotModified &) {
		page.exact = false;
	}, [&](const auto &data) {
		const auto &list = data.vmessages().v;
		page.size = int(list.size());
		if constexpr (MTPDmessages_messages::Is<decltype(data)>()) {
			page.total = page.size;
			page.complete = true;
		} else {
			page.total = data.vcount().v;
			page.exact = !data.is_inexact() && page.total >= page.size;
			page.offset = data.voffset_id_offset().value_or(-1);
		}
		if (!settings.hasDateLimits()) {
			return;
		}
		for (const auto &message : list) {
			message.match([&](const MTPDmessageEmpty &) {
				page.exact = false;
			}, [&](const auto &fields) {
				const auto date = fields.vdate().v;
				if (!page.newestId) {
					page.newestId = fields.vid().v;
					page.newest = date;
				}
				if (date <= 0 || (page.oldest && date > page.oldest)) {
					page.ordered = false;
					page.exact = false;
				}
				page.oldest = date;
				if (settings.singlePeerDateRange.contains(date)) {
					++page.included;
				}
			});
		}
	});
	return page;
}

RangeCount CountFirstPage(
		const MessagePage &page,
		const Settings &settings,
		bool filtered) {
	if (!page.exact) {
		return {};
	} else if (filtered) {
		return { (page.included == page.size && !page.complete)
			? page.total
			: -1 };
	} else if (!page.size || page.complete) {
		return { page.included };
	} else if (page.oldest < settings.singlePeerDateRange.from) {
		return {};
	}
	const auto till = settings.singlePeerDateRange.till;
	if (till && page.newest >= till) {
		return { page.included };
	}
	const auto lower = (settings.singlePeerDateRange.from > 1)
		? page.offset
		: page.total;
	if (lower < page.size || lower > page.total) {
		return {};
	}
	return { lower, till > 0 && lower > page.size };
}

int CountToDate(
		const MessagePage &upper,
		const Settings &settings,
		int total,
		int lower,
		int minimum,
		int topMessageId) {
	if (!upper.exact
		|| upper.total != total
		|| upper.size != 1
		|| upper.included != 1
		|| upper.newest >= settings.singlePeerDateRange.till) {
		return -1;
	}
	const auto offset = (upper.offset < 0 && upper.newestId == topMessageId)
		? 0
		: upper.offset;
	return (offset >= 0 && offset <= lower - minimum)
		? (lower - offset)
		: -1;
}

} // namespace Export::Data
