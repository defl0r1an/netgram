#pragma once

class PeerData;
class HistoryItem;

namespace Ui {
class VerticalLayout;
class BoxContent;
class PopupMenu;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Netgram::Plugins {

void FillPluginsList(
	not_null<Ui::VerticalLayout*> container,
	not_null<Window::SessionController*> controller);

void ShowPluginSettings(
	not_null<Window::SessionController*> controller,
	const QString &id);

void PaintPuzzle(QPainter &p, QRectF rect, QColor color);
void ShowSourceBox(
	not_null<Window::SessionController*> controller,
	const QString &path);
void ShowBoxInPluginsWindow(
	not_null<Window::SessionController*> controller,
	object_ptr<Ui::BoxContent> box);

void ShowUnknownSourcesWarning(
	not_null<Window::SessionController*> controller,
	Fn<void(bool)> done,
	bool singleFile = false,
	bool fromCatalog = false);
void ShowInstallBox(
	not_null<Window::SessionController*> controller,
	const QString &path,
	bool trusted,
	const QByteArray &catalogHash = {},
	const QString &catalogId = {});

void ChooseAndInstall(not_null<Window::SessionController*> controller);
void ShowPluginsWindow(not_null<Window::SessionController*> controller);
void ShowPortBox(
	not_null<Window::SessionController*> controller,
	const QString &path);

struct PortBarState {
	QString name;
	QString status;
	float64 progress = 0.;
	bool active = false;
	bool finished = false;
	bool failed = false;
};

[[nodiscard]] rpl::producer<PortBarState> PortBarValue();
void OpenPortTask(not_null<Window::SessionController*> controller);
void ShowPortSetupBox(
	not_null<Window::SessionController*> controller,
	const QString &path);
void ShowPermissionAlert(
	not_null<Window::SessionController*> controller,
	const QJsonObject &data,
	Fn<void(QJsonValue)> answer);

void AddChatMenuItems(
	const Fn<void(QString, Fn<void()>)> &add,
	not_null<PeerData*> peer);

void AddProfileMenuItems(
	const Fn<void(QString, Fn<void()>)> &add,
	not_null<PeerData*> peer);
void AddDrawerMenuItems(const Fn<void(QString, Fn<void()>)> &add);
void AddMessageMenuItems(
	not_null<Ui::PopupMenu*> menu,
	not_null<HistoryItem*> item);

} // namespace Netgram::Plugins
