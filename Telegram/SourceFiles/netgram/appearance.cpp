/*
This file is part of netgram, based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "netgram/appearance.h"

#include "core/file_utilities.h"
#include "lang/lang_keys.h"
#include "settings.h"
#include "settings/settings_builder.h"
#include "ui/abstract_button.h"
#include "ui/filter_icons.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/style/style_core_icon.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "window/window_session_controller.h"
#include "styles/style_chat_helpers.h"
#include "styles/style_dialogs.h"
#include "styles/style_info.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"

#include <QtCore/QBuffer>
#include <QtCore/QDateTime>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QMap>
#include <QtCore/QPointer>
#include <QtCore/QSaveFile>
#include <QtCore/QTimer>
#include <QtCore/QtEndian>
#include <QtGui/QImageReader>
#include <QtGui/QPainterPath>
#include <QtWidgets/QApplication>
#include <algorithm>
#include <optional>
#include <vector>

namespace Netgram::Appearance {
namespace {

// Packs carry only fixed-size, raw alpha masks. No filenames or user-supplied
// image decoders are involved when a pack is loaded or restored on startup.
constexpr auto kSide = 64;
constexpr auto kArea = kSide * kSide;
constexpr auto kMaxPack = 512 * 1024;
constexpr auto kMaxPng = 256 * 1024;
constexpr quint32 kMaxImageSide = 512;
using Pack = QMap<QString, QByteArray>;

struct Glyph {
	QString key;
	tr::phrase<> title;
	std::vector<const style::icon*> icons;
};

struct Group {
	tr::phrase<> title;
	std::vector<Glyph> entries;
};

[[nodiscard]] Glyph Folder(
		const QString &key,
		tr::phrase<> title,
		Ui::FilterIcon type) {
	const auto &icons = Ui::LookupFilterIcon(type);
	return { key, title, {
		icons.normal.get(),
		icons.active.get(),
		icons.tabs.get(),
		icons.userpic.get(),
	} };
}

[[nodiscard]] const std::vector<Group> &Catalog() {
	static const auto result = std::vector<Group>{
		{ tr::lng_netgram_appearance_chat, {
			{ u"chat.menu"_q, tr::lng_netgram_appearance_chat_menu,
				{ &st::dialogsMenuToggle.icon, &st::dialogsMenuToggle.iconOver } },
			{ u"chat.search"_q, tr::lng_netgram_appearance_chat_search,
				{ &st::topBarSearch.icon, &st::topBarSearch.iconOver, &st::menuIconSearch } },
			{ u"chat.call"_q, tr::lng_netgram_appearance_chat_call,
				{ &st::topBarCall.icon, &st::topBarCall.iconOver } },
			{ u"chat.info"_q, tr::lng_netgram_appearance_chat_info,
				{ &st::topBarInfo.icon, &st::topBarInfo.iconOver, &st::topBarInfoActive } },
			{ u"chat.attach"_q, tr::lng_netgram_appearance_chat_attach,
				{ &st::historyAttach.icon, &st::historyAttach.iconOver } },
			{ u"chat.emoji"_q, tr::lng_netgram_appearance_chat_emoji,
				{ &st::historyAttachEmojiInner.icon, &st::historyAttachEmojiInner.iconOver,
					&st::historyAttachEmoji.inner.icon, &st::historyAttachEmoji.inner.iconOver,
					&st::historyAttachEmojiActive } },
			{ u"chat.send"_q, tr::lng_netgram_appearance_chat_send,
				{ &st::historySendIcon, &st::historySendIconOver,
					&st::historySend.inner.icon, &st::historySend.inner.iconOver } },
			{ u"chat.save"_q, tr::lng_netgram_appearance_chat_save,
				{ &st::historyEditSaveIcon, &st::historyEditSaveIconOver } },
		} },
		{ tr::lng_netgram_appearance_menu, {
			{ u"menu.profile"_q, tr::lng_netgram_appearance_menu_profile,
				{ &st::menuIconProfile } },
			{ u"menu.saved"_q, tr::lng_netgram_appearance_menu_saved,
				{ &st::menuIconSavedMessages } },
			{ u"menu.contacts"_q, tr::lng_netgram_appearance_menu_contacts,
				{ &st::menuIconUserShow } },
			{ u"menu.phone"_q, tr::lng_netgram_appearance_menu_phone,
				{ &st::menuIconPhone } },
			{ u"menu.group"_q, tr::lng_netgram_appearance_menu_group,
				{ &st::menuIconGroups } },
			{ u"menu.channel"_q, tr::lng_netgram_appearance_menu_channel,
				{ &st::menuIconChannel } },
			{ u"menu.news"_q, tr::lng_netgram_appearance_menu_news,
				{ &st::menuIconNews } },
			{ u"menu.settings"_q, tr::lng_netgram_appearance_menu_settings,
				{ &st::menuIconSettings } },
			{ u"menu.night"_q, tr::lng_netgram_appearance_menu_night,
				{ &st::menuIconNightMode } },
			{ u"menu.palette"_q, tr::lng_netgram_appearance_menu_palette,
				{ &st::menuIconPalette } },
			{ u"menu.archive"_q, tr::lng_netgram_appearance_menu_archive,
				{ &st::menuIconArchive, &st::menuIconArchiveOpen } },
			{ u"menu.unarchive"_q, tr::lng_netgram_appearance_menu_unarchive,
				{ &st::menuIconUnarchive } },
			{ u"menu.reply"_q, tr::lng_netgram_appearance_menu_reply,
				{ &st::menuIconReply } },
			{ u"menu.forward"_q, tr::lng_netgram_appearance_menu_forward,
				{ &st::menuIconForward } },
			{ u"menu.edit"_q, tr::lng_netgram_appearance_menu_edit,
				{ &st::menuIconEdit } },
			{ u"menu.delete"_q, tr::lng_netgram_appearance_menu_delete,
				{ &st::menuIconDelete } },
			{ u"menu.pin"_q, tr::lng_netgram_appearance_menu_pin,
				{ &st::menuIconPin } },
			{ u"menu.unpin"_q, tr::lng_netgram_appearance_menu_unpin,
				{ &st::menuIconUnpin } },
			{ u"menu.copy"_q, tr::lng_netgram_appearance_menu_copy,
				{ &st::menuIconCopy } },
			{ u"menu.link"_q, tr::lng_netgram_appearance_menu_link,
				{ &st::menuIconLink } },
			{ u"menu.mute"_q, tr::lng_netgram_appearance_menu_mute,
				{ &st::menuIconMute } },
			{ u"menu.unmute"_q, tr::lng_netgram_appearance_menu_unmute,
				{ &st::menuIconUnmute } },
			{ u"menu.share"_q, tr::lng_netgram_appearance_menu_share,
				{ &st::menuIconShare } },
			{ u"menu.download"_q, tr::lng_netgram_appearance_menu_download,
				{ &st::menuIconDownload } },
		} },
		{ tr::lng_netgram_appearance_folder, {
			Folder(u"folder.all"_q, tr::lng_netgram_appearance_folder_all, Ui::FilterIcon::All),
			Folder(u"folder.private"_q, tr::lng_netgram_appearance_folder_private, Ui::FilterIcon::Private),
			Folder(u"folder.groups"_q, tr::lng_netgram_appearance_folder_groups, Ui::FilterIcon::Groups),
			Folder(u"folder.channels"_q, tr::lng_netgram_appearance_folder_channels, Ui::FilterIcon::Channels),
			Folder(u"folder.bots"_q, tr::lng_netgram_appearance_folder_bots, Ui::FilterIcon::Bots),
			Folder(u"folder.unread"_q, tr::lng_netgram_appearance_folder_unread, Ui::FilterIcon::Unread),
			Folder(u"folder.unmuted"_q, tr::lng_netgram_appearance_folder_unmuted, Ui::FilterIcon::Unmuted),
			Folder(u"folder.custom"_q, tr::lng_netgram_appearance_folder_custom, Ui::FilterIcon::Custom),
			Folder(u"folder.cat"_q, tr::lng_netgram_appearance_folder_cat, Ui::FilterIcon::Cat),
			Folder(u"folder.book"_q, tr::lng_netgram_appearance_folder_book, Ui::FilterIcon::Book),
			Folder(u"folder.money"_q, tr::lng_netgram_appearance_folder_money, Ui::FilterIcon::Money),
			Folder(u"folder.game"_q, tr::lng_netgram_appearance_folder_game, Ui::FilterIcon::Game),
			Folder(u"folder.light"_q, tr::lng_netgram_appearance_folder_light, Ui::FilterIcon::Light),
			Folder(u"folder.like"_q, tr::lng_netgram_appearance_folder_like, Ui::FilterIcon::Like),
			Folder(u"folder.note"_q, tr::lng_netgram_appearance_folder_note, Ui::FilterIcon::Note),
			Folder(u"folder.palette"_q, tr::lng_netgram_appearance_folder_palette, Ui::FilterIcon::Palette),
			Folder(u"folder.travel"_q, tr::lng_netgram_appearance_folder_travel, Ui::FilterIcon::Travel),
			Folder(u"folder.sport"_q, tr::lng_netgram_appearance_folder_sport, Ui::FilterIcon::Sport),
			Folder(u"folder.favorite"_q, tr::lng_netgram_appearance_folder_favorite, Ui::FilterIcon::Favorite),
			Folder(u"folder.study"_q, tr::lng_netgram_appearance_folder_study, Ui::FilterIcon::Study),
			Folder(u"folder.airplane"_q, tr::lng_netgram_appearance_folder_airplane, Ui::FilterIcon::Airplane),
			Folder(u"folder.crown"_q, tr::lng_netgram_appearance_folder_crown, Ui::FilterIcon::Crown),
			Folder(u"folder.flower"_q, tr::lng_netgram_appearance_folder_flower, Ui::FilterIcon::Flower),
			Folder(u"folder.home"_q, tr::lng_netgram_appearance_folder_home, Ui::FilterIcon::Home),
			Folder(u"folder.love"_q, tr::lng_netgram_appearance_folder_love, Ui::FilterIcon::Love),
			Folder(u"folder.mask"_q, tr::lng_netgram_appearance_folder_mask, Ui::FilterIcon::Mask),
			Folder(u"folder.party"_q, tr::lng_netgram_appearance_folder_party, Ui::FilterIcon::Party),
			Folder(u"folder.trade"_q, tr::lng_netgram_appearance_folder_trade, Ui::FilterIcon::Trade),
			Folder(u"folder.work"_q, tr::lng_netgram_appearance_folder_work, Ui::FilterIcon::Work),
			Folder(u"folder.setup"_q, tr::lng_netgram_appearance_folder_setup, Ui::FilterIcon::Setup),
			Folder(u"folder.edit"_q, tr::lng_netgram_appearance_folder_edit, Ui::FilterIcon::Edit),
		} },
	};
	return result;
}

[[nodiscard]] bool KnownKey(const QString &key) {
	for (const auto &group : Catalog()) {
		for (const auto &entry : group.entries) {
			if (entry.key == key) {
				return true;
			}
		}
	}
	return false;
}

[[nodiscard]] bool ValidAlpha(const QByteArray &alpha) {
	if (alpha.size() != kArea) {
		return false;
	}
	auto visible = 0;
	auto clear = 0;
	for (const auto byte : alpha) {
		visible += (uchar(byte) >= 128);
		clear += (uchar(byte) <= 32);
	}
	return visible >= 16 && clear >= 16;
}

[[nodiscard]] QByteArray Encode(const Pack &pack) {
	if (pack.isEmpty()) {
		return {};
	}
	auto icons = QJsonObject();
	for (auto i = pack.cbegin(); i != pack.cend(); ++i) {
		icons.insert(i.key(), QString::fromLatin1(i.value().toBase64()));
	}
	return QJsonDocument(QJsonObject{
		{ u"format"_q, u"netgram-icons-v1"_q },
		{ u"icons"_q, icons },
	}).toJson(QJsonDocument::Compact);
}

[[nodiscard]] std::optional<Pack> Decode(const QByteArray &bytes) {
	if (bytes.isEmpty() || bytes.size() > kMaxPack) {
		return std::nullopt;
	}
	const auto root = QJsonDocument::fromJson(bytes).object();
	const auto icons = root.value(u"icons"_q).toObject();
	if (root.size() != 2
		|| root.value(u"format"_q).toString() != u"netgram-icons-v1"_q
		|| icons.isEmpty()
		|| icons.size() > kMaxPack / kArea) {
		return std::nullopt;
	}
	auto result = Pack();
	for (auto i = icons.constBegin(); i != icons.constEnd(); ++i) {
		const auto key = i.key();
		const auto value = i.value().toString().toLatin1();
		if (key.size() > 40
			|| value.size() != 4 * ((kArea + 2) / 3)
			|| !KnownKey(key)) {
			return std::nullopt;
		}
		auto alpha = QByteArray::fromBase64(
			value,
			QByteArray::AbortOnBase64DecodingErrors);
		if (!ValidAlpha(alpha) || alpha.toBase64() != value) {
			return std::nullopt;
		}
		result.insert(key, std::move(alpha));
	}
	return result;
}

[[nodiscard]] QByteArray ReadFile(const QString &path, int limit) {
	const auto info = QFileInfo(path);
	auto file = QFile(path);
	if (!info.isFile() || info.isSymLink() || info.size() > limit
		|| !file.open(QIODevice::ReadOnly)) {
		return {};
	}
	auto bytes = file.read(limit + 1);
	return (bytes.size() > limit || file.error() != QFileDevice::NoError)
		? QByteArray()
		: bytes;
}

[[nodiscard]] bool WriteFile(const QString &path, const QByteArray &data) {
	if (QFileInfo(path).isSymLink()) {
		return false;
	}
	if (data.isEmpty()) {
		return !QFileInfo::exists(path) || QFile::remove(path);
	}
	auto file = QSaveFile(path);
	return file.open(QIODevice::WriteOnly)
		&& file.write(data) == data.size()
		&& file.commit();
}

[[nodiscard]] QImage Mask(const QByteArray &alpha) {
	Expects(alpha.size() == kArea);
	auto result = QImage(kSide, kSide, QImage::Format_ARGB32_Premultiplied);
	for (auto y = 0; y != kSide; ++y) {
		const auto row = reinterpret_cast<QRgb*>(result.scanLine(y));
		for (auto x = 0; x != kSide; ++x) {
			const auto a = uchar(alpha.at(y * kSide + x));
			row[x] = qRgba(a, a, a, a);
		}
	}
	return result;
}

[[nodiscard]] QByteArray Alpha(const QImage &source) {
	if (source.isNull() || !source.hasAlphaChannel()) {
		return {};
	}
	const auto fitted = source.scaled(
		kSide,
		kSide,
		Qt::KeepAspectRatio,
		Qt::SmoothTransformation
	).convertToFormat(QImage::Format_ARGB32_Premultiplied);
	const auto x0 = (kSide - fitted.width()) / 2;
	const auto y0 = (kSide - fitted.height()) / 2;
	auto result = QByteArray(kArea, char(0));
	for (auto y = 0; y != fitted.height(); ++y) {
		const auto row = reinterpret_cast<const QRgb*>(fitted.constScanLine(y));
		for (auto x = 0; x != fitted.width(); ++x) {
			result[(y0 + y) * kSide + x0 + x] = char(qAlpha(row[x]));
		}
	}
	return result;
}

// Strip ancillary chunks (including compressed metadata) before decoding
// a single, explicitly chosen PNG. Refuse animated files and large canvases.
[[nodiscard]] QByteArray ReadPng(const QByteArray &bytes) {
	const auto header = QByteArray::fromHex("89504e470d0a1a0a");
	if (bytes.size() > kMaxPng || !bytes.startsWith(header)) {
		return {};
	}
	auto image = header;
	auto done = false;
	for (auto pos = header.size(); pos + 12 <= bytes.size();) {
		const auto data = bytes.constData() + pos;
		const auto count = qFromBigEndian<quint32>(data);
		if (count > quint32(bytes.size() - pos - 12)) {
			return {};
		}
		const auto type = bytes.mid(pos + 4, 4);
		if (pos == header.size()) {
			if (type != "IHDR" || count != 13) {
				return {};
			}
			const auto w = qFromBigEndian<quint32>(data + 8);
			const auto h = qFromBigEndian<quint32>(data + 12);
			if (!w || !h || w > kMaxImageSide || h > kMaxImageSide) {
				return {};
			}
		} else if (type == "IHDR" || type == "acTL") {
			return {};
		}
		if (type == "IHDR" || type == "IDAT" || type == "IEND"
			|| type == "PLTE" || type == "tRNS") {
			image.append(data, count + 12);
		} else if (!(type.at(0) & 0x20)) {
			return {};
		}
		pos += count + 12;
		if (type == "IEND") {
			done = (count == 0) && (pos == bytes.size());
			break;
		}
	}
	if (!done) {
		return {};
	}
	auto input = QBuffer(&image);
	if (!input.open(QIODevice::ReadOnly)) {
		return {};
	}
	auto reader = QImageReader(&input, "png");
	reader.setAutoDetectImageFormat(false);
	return Alpha(reader.read());
}

[[nodiscard]] QString PackPath() {
	return cWorkingDir() + u"tdata/appearance.netgram-icons"_q;
}

[[nodiscard]] QString SnowPath() {
	return cWorkingDir() + u"tdata/appearance-snow-until"_q;
}

struct Preferences final : QObject {
	Preferences() : QObject(qApp) {
		deadline.setSingleShot(true);
		connect(&deadline, &QTimer::timeout, this, [=] { refreshSnow(); });
		connect(qApp, &QGuiApplication::applicationStateChanged, this, [=] {
			refreshSnow();
		});
	}

	void refreshSnow() {
		deadline.stop();
		const auto now = QDateTime::currentDateTime();
		if (!until.isValid() || until != SnowLastDay(now.date())) {
			if (until.isValid()) {
				QFile::remove(SnowPath());
				until = QDate();
			}
			snow = false;
			return;
		}
		// Local civil time, not an assumed 24-hour day. Recheck on resume.
		const auto expires = until.addDays(1).startOfDay();
		const auto ms = now.msecsTo(expires);
		deadline.start(int(std::clamp<qint64>(ms + 100, 1000, 6 * 3600000)));
		snow = true;
	}

	[[nodiscard]] bool toggleSnow(bool enabled) {
		const auto day = enabled ? SnowLastDay(QDate::currentDate()) : QDate();
		if (!WriteFile(SnowPath(), day.toString(Qt::ISODate).toLatin1())) {
			return false;
		}
		until = day;
		refreshSnow();
		return true;
	}

	Pack pack;
	rpl::variable<bool> custom = false;
	rpl::variable<bool> snow = false;
	QDate until;
	QTimer deadline;
};

[[nodiscard]] Preferences &State() {
	static const auto result = new Preferences();
	return *result;
}

void Apply(Pack pack) {
	auto overrides = std::vector<std::pair<
		const style::internal::IconMask*,
		QImage>>();
	for (const auto &group : Catalog()) {
		for (const auto &entry : group.entries) {
			const auto i = pack.constFind(entry.key);
			if (i == pack.constEnd()) {
				continue;
			}
			const auto image = Mask(i.value());
			for (const auto icon : entry.icons) {
				if (const auto mask = icon->singleMask()) {
					overrides.emplace_back(mask, image);
				}
			}
		}
	}
	style::internal::SetIconOverrides(std::move(overrides));
	State().pack = std::move(pack);
	State().custom = !State().pack.isEmpty();
	for (const auto widget : QApplication::topLevelWidgets()) {
		if (widget->isVisible()) {
			widget->update();
		}
	}
}

[[nodiscard]] Pack OutlineSample() {
	auto result = Pack();
	const auto draw = [&](const QString &key, const auto &paint) {
		auto icon = QImage(kSide, kSide, QImage::Format_ARGB32_Premultiplied);
		icon.fill(Qt::transparent);
		{
			auto p = QPainter(&icon);
			p.setRenderHint(QPainter::Antialiasing);
			p.setPen(QPen(Qt::white, 4., Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
			paint(p);
		}
		result.insert(key, Alpha(icon));
	};
	draw(u"chat.menu"_q, [](QPainter &p) {
		for (const auto x : { 8, 36 }) {
			for (const auto y : { 8, 36 }) {
				p.drawRoundedRect(QRectF(x, y, 20, 20), 6, 6);
			}
		}
	});
	draw(u"chat.search"_q, [](QPainter &p) {
		p.drawEllipse(QRectF(8, 8, 36, 36));
		p.drawLine(39, 39, 56, 56);
		p.drawArc(QRectF(16, 16, 20, 20), 90 * 16, 90 * 16);
	});
	draw(u"chat.send"_q, [](QPainter &p) {
		auto path = QPainterPath(QPointF(6, 30));
		path.lineTo(57, 7);
		path.lineTo(38, 57);
		path.lineTo(27, 38);
		path.closeSubpath();
		p.drawPath(path);
		p.drawLine(27, 38, 43, 22);
	});
	draw(u"chat.emoji"_q, [](QPainter &p) {
		p.drawRoundedRect(QRectF(7, 7, 50, 50), 17, 17);
		p.drawLine(22, 23, 22, 27);
		p.drawLine(42, 23, 42, 27);
		p.drawArc(QRectF(20, 23, 24, 21), 205 * 16, 130 * 16);
	});
	draw(u"menu.saved"_q, [](QPainter &p) {
		auto path = QPainterPath(QPointF(13, 55));
		path.lineTo(13, 15);
		path.quadTo(13, 7, 21, 7);
		path.lineTo(43, 7);
		path.quadTo(51, 7, 51, 15);
		path.lineTo(51, 55);
		path.lineTo(32, 43);
		path.closeSubpath();
		p.drawPath(path);
		p.drawLine(25, 21, 39, 21);
	});
	draw(u"menu.settings"_q, [](QPainter &p) {
		for (const auto y : { 13, 32, 51 }) {
			const auto x = (y == 32) ? 42 : 22;
			p.drawLine(7, y, x - 6, y);
			p.drawLine(x + 6, y, 57, y);
			p.drawEllipse(QPoint(x, y), 6, 6);
		}
	});
	draw(u"folder.all"_q, [](QPainter &p) {
		auto path = QPainterPath(QPointF(9, 53));
		path.lineTo(13, 42);
		path.quadTo(6, 37, 6, 28);
		path.cubicTo(6, 0, 58, 0, 58, 28);
		path.quadTo(58, 50, 29, 49);
		path.closeSubpath();
		p.drawPath(path);
		p.drawLine(21, 23, 43, 23);
		p.drawLine(21, 34, 34, 34);
	});
	draw(u"folder.custom"_q, [](QPainter &p) {
		auto path = QPainterPath(QPointF(7, 25));
		path.lineTo(7, 16);
		path.quadTo(7, 11, 12, 11);
		path.lineTo(26, 11);
		path.lineTo(32, 17);
		path.lineTo(50, 17);
		path.quadTo(57, 17, 57, 25);
		p.drawPath(path);
		p.drawRoundedRect(QRectF(7, 25, 50, 28), 6, 6);
		p.drawLine(27, 35, 37, 35);
	});
	return result;
}

struct Editor {
	Pack draft;
	rpl::event_stream<> changes;
};

[[nodiscard]] QByteArray SelectedBytes(
		const FileDialog::OpenResult &result,
		int limit) {
	if (!result.remoteContent.isEmpty()) {
		return (result.remoteContent.size() <= limit)
			? result.remoteContent
			: QByteArray();
	}
	return result.paths.isEmpty()
		? QByteArray()
		: ReadFile(result.paths.front(), limit);
}

void ChoosePng(
		not_null<Ui::GenericBox*> box,
		not_null<Editor*> editor,
		const QString &key) {
	FileDialog::GetOpenPath(
		QPointer<QWidget>(box.get()),
		tr::lng_netgram_appearance_png(tr::now),
		u"PNG (*.png)"_q,
		crl::guard(box.get(), [=](FileDialog::OpenResult &&result) {
			auto alpha = ReadPng(SelectedBytes(result, kMaxPng));
			if (!ValidAlpha(alpha)) {
				box->showToast(tr::lng_netgram_appearance_bad_png(tr::now));
				return;
			}
			editor->draft.insert(key, std::move(alpha));
			editor->changes.fire({});
		}));
}

void Import(
		not_null<Ui::GenericBox*> box,
		not_null<Editor*> editor) {
	FileDialog::GetOpenPath(
		QPointer<QWidget>(box.get()),
		tr::lng_netgram_appearance_import(tr::now),
		u"netgram (*.netgram-icons)"_q,
		crl::guard(box.get(), [=](FileDialog::OpenResult &&result) {
			auto parsed = Decode(SelectedBytes(result, kMaxPack));
			if (!parsed) {
				box->showToast(tr::lng_netgram_appearance_invalid(tr::now));
				return;
			}
			editor->draft = std::move(*parsed);
			editor->changes.fire({});
			box->showToast(tr::lng_netgram_appearance_loaded(tr::now));
		}));
}

void Export(
		not_null<Ui::GenericBox*> box,
		not_null<Editor*> editor) {
	const auto data = Encode(editor->draft);
	if (data.isEmpty()) {
		box->showToast(tr::lng_netgram_appearance_empty(tr::now));
		return;
	}
	FileDialog::GetWritePath(
		QPointer<QWidget>(box.get()),
		tr::lng_netgram_appearance_export(tr::now),
		u"netgram (*.netgram-icons)"_q,
		u"icons.netgram-icons"_q,
		crl::guard(box.get(), [=](QString &&path) {
			if (path.isEmpty()) {
				return;
			}
			if (!path.endsWith(u".netgram-icons"_q, Qt::CaseInsensitive)) {
				path += u".netgram-icons"_q;
				if (QFileInfo::exists(path)) {
					box->showToast(tr::lng_netgram_appearance_write_error(tr::now));
					return;
				}
			}
			if (QFileInfo(path) == QFileInfo(PackPath())
				|| !WriteFile(path, data)) {
				box->showToast(tr::lng_netgram_appearance_write_error(tr::now));
				return;
			}
			box->showToast(tr::lng_netgram_appearance_saved(tr::now));
		}));
}

class IconGrid final : public Ui::RpWidget {
public:
	explicit IconGrid(QWidget *parent) : RpWidget(parent) {
	}

	Ui::AbstractButton *addButton() {
		const auto button = Ui::CreateChild<Ui::AbstractButton>(this);
		_buttons.push_back(button);
		return button;
	}

protected:
	int resizeGetHeight(int newWidth) override {
		if (newWidth <= 0) {
			return 0;
		}
		const auto columns = std::clamp(newWidth / style::ConvertScale(40), 1, 8);
		const auto rowHeight = std::min(newWidth / columns, style::ConvertScale(48));
		const auto count = int(_buttons.size());
		for (auto i = 0; i != count; ++i) {
			const auto column = i % columns;
			const auto left = (column * newWidth) / columns;
			const auto right = ((column + 1) * newWidth) / columns;
			_buttons[i]->setGeometryToLeft(
				left,
				(i / columns) * rowHeight,
				right - left,
				rowHeight,
				newWidth);
		}
		return ((count + columns - 1) / columns) * rowHeight;
	}

private:
	std::vector<Ui::AbstractButton*> _buttons;
};

void AddGrid(
		not_null<Ui::GenericBox*> box,
		not_null<Editor*> editor,
		const Group &group) {
	box->addRow(object_ptr<Ui::FlatLabel>(
		box,
		group.title(),
		st::settingsExperimentalTitle));
	auto grid = object_ptr<IconGrid>(box);
	for (const auto &entry : group.entries) {
		const auto key = entry.key;
		const auto original = style::internal::OriginalIconMask(
			entry.icons.front()->singleMask());
		const auto button = grid->addButton();
		button->setAccessibleName(entry.title(tr::now));
		button->setToolTip(entry.title(tr::now));
		button->setAcceptBoth();
		button->setPointerCursor(true);
		button->setFocusPolicy(Qt::StrongFocus);
		button->clicks() | rpl::on_next([=](Qt::MouseButton which) {
			if (which == Qt::RightButton) {
				editor->draft.remove(key);
				editor->changes.fire({});
			} else if (which == Qt::LeftButton) {
				ChoosePng(box, editor, key);
			}
		}, button->lifetime());

		const auto preview = button->lifetime().make_state<QImage>();
		const auto update = [=] {
			const auto i = editor->draft.constFind(key);
			*preview = (i == editor->draft.constEnd()) ? original : Mask(i.value());
			button->update();
		};
		update();
		editor->changes.events() | rpl::on_next(update, button->lifetime());
		button->paintRequest() | rpl::on_next([=] {
			const auto custom = editor->draft.contains(key);
			const auto hovered = button->isOver() || button->hasFocus();
			const auto fg = custom ? st::windowFgActive->c : st::windowFg->c;
			auto p = QPainter(button);
			p.setRenderHint(QPainter::Antialiasing);
			p.setRenderHint(QPainter::SmoothPixmapTransform);
			if (custom || hovered) {
				const auto padding = style::ConvertScale(2);
				const auto radius = style::ConvertScale(8);
				if (button->hasFocus()) {
					p.setPen(QPen(fg, style::ConvertScale(2)));
				} else {
					p.setPen(Qt::NoPen);
				}
				p.setBrush(custom ? st::windowBgActive->c : st::windowBgOver->c);
				p.drawRoundedRect(
					button->rect().adjusted(padding, padding, -padding, -padding),
					radius,
					radius);
			}
			if (!preview->isNull()) {
				const auto side = std::min(button->width(), button->height());
				const auto targetSide = button->isDown() ? 22 : 25;
				const auto limit = std::min(side * 2 / 3, style::ConvertScale(targetSide));
				const auto size = preview->size().scaled(
					QSize(limit, limit),
					Qt::KeepAspectRatio);
				auto target = QRect(QPoint(), size);
				target.moveCenter(button->rect().center());
				p.drawImage(target, style::colorizeImage(*preview, fg));
			}
		}, button->lifetime());
		button->show();
	}
	box->addRow(std::move(grid));
}

void EditorBox(not_null<Ui::GenericBox*> box) {
	const auto editor = box->lifetime().make_state<Editor>();
	editor->draft = State().pack;

	box->setWidth(style::ConvertScale(468));
	box->setTitle(tr::lng_netgram_appearance_pack());
	box->addRow(object_ptr<Ui::FlatLabel>(
		box,
		tr::lng_netgram_appearance_help(),
		st::boxLabel));
	const auto action = [=](tr::phrase<> title, Fn<void()> callback) {
		const auto button = box->addRow(
			object_ptr<Ui::SettingsButton>(box, title(), st::settingsButtonNoIcon),
			style::margins());
		button->setClickedCallback(std::move(callback));
	};
	action(tr::lng_netgram_appearance_import, [=] { Import(box, editor); });
	action(tr::lng_netgram_appearance_sample, [=] {
		editor->draft = OutlineSample();
		editor->changes.fire({});
		box->showToast(tr::lng_netgram_appearance_loaded(tr::now));
	});
	for (const auto &group : Catalog()) {
		AddGrid(box, editor, group);
	}
	action(tr::lng_netgram_appearance_export, [=] { Export(box, editor); });
	action(tr::lng_netgram_appearance_clear, [=] {
		editor->draft.clear();
		editor->changes.fire({});
	});
	box->addRow(object_ptr<Ui::FlatLabel>(
		box,
		tr::lng_netgram_appearance_preview(),
		st::boxLabel));

	box->addButton(tr::lng_settings_save(), [=] {
		if (!InstallPack(Encode(editor->draft))) {
			box->showToast(tr::lng_netgram_appearance_write_error(tr::now));
			return;
		}
		box->closeBox();
	});
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
}

} // namespace

QByteArray CurrentPack() {
	return Encode(State().pack);
}

QByteArray SamplePack() {
	return Encode(OutlineSample());
}

bool InstallPack(const QByteArray &serialized) {
	auto pack = Pack();
	if (!serialized.isEmpty()) {
		auto parsed = Decode(serialized);
		if (!parsed) {
			return false;
		}
		pack = std::move(*parsed);
	}
	if (!WriteFile(PackPath(), Encode(pack))) {
		return false;
	}
	Apply(std::move(pack));
	return true;
}

QDate SnowLastDay(QDate today) {
	const auto january = QDate(today.year(), 1, 14);
	return (today <= january) ? january : january.addYears(1);
}

void NotifySystemTimeChanged() {
	// Coalesce broadcasts to multiple windows. Recheck outside the native event.
	auto &timer = State().deadline;
	if (timer.isActive()) {
		timer.start(1);
	}
}

rpl::producer<bool> SnowEnabledValue() {
	return State().snow.value();
}

void Initialize() {
	auto &state = State();
	state.until = QDate::fromString(
		QString::fromLatin1(ReadFile(SnowPath(), 10)),
		Qt::ISODate);
	state.refreshSnow();
	if (auto pack = Decode(ReadFile(PackPath(), kMaxPack))) {
		Apply(std::move(*pack));
	}
}

void Build(Settings::Builder::SectionBuilder &builder) {
	const auto controller = builder.controller();
	builder.addSubsectionTitle(tr::lng_netgram_appearance_title());
	builder.addButton({
		.id = u"netgram/appearance/icons"_q,
		.title = tr::lng_netgram_appearance_pack(),
		.st = &st::settingsButtonNoIcon,
		.label = State().custom.value() | rpl::map([](bool custom) {
			return custom
				? tr::lng_netgram_appearance_custom(tr::now)
				: tr::lng_netgram_appearance_stock(tr::now);
		}),
		.onClick = [=] { controller->show(Box(EditorBox)); },
	});
	const auto snow = builder.addButton({
		.id = u"netgram/appearance/snow"_q,
		.title = tr::lng_netgram_appearance_snow(),
		.st = &st::settingsButtonNoIcon,
		.onClick = [=] {
			if (!State().toggleSnow(!State().snow.current())) {
				controller->showToast(tr::lng_netgram_appearance_write_error(tr::now));
			}
		},
	});
	if (snow) {
		snow->toggleOn(SnowEnabledValue(), true);
	}
	builder.addSkip();
	builder.addDividerText(tr::lng_netgram_appearance_snow_note());
	builder.addSkip();
}

} // namespace Netgram::Appearance
