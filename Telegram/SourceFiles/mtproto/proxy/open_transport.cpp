#include "mtproto/proxy/open_transport.h"

#include "core/application.h"
#include "mtproto/proxy/native/zsg_warp.h"
#include "settings.h"
#include "mtproto/proxy/pathtest/pathtest_runner.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QProcess>
#include <QtCore/QSaveFile>
#include <QtCore/QSettings>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtCore/QUuid>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <mutex>
#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <vector>
#include <utility>
#include <wincrypt.h>

namespace Netgram::Transport {
namespace {

struct Controller {
	MTP::ProxyData selected;
	QProcess *process = nullptr;
	HANDLE job = nullptr;
	QString status;
	bool warp = false;
	bool initialized = false;
	bool http2 = false;
	bool failed = false;
	quint64 generation = 0;
};

Controller state;
std::mutex routeMutex;
QNetworkProxy publishedRoute;
MTP::ProxyData publishedSelection;
bool publishedWarp = false;

QString Storage(const QString &name) {
	return cWorkingDir() + u"tdata/netgram-network/"_q + name;
}

void Publish(QNetworkProxy route) {
	const std::lock_guard lock(routeMutex);
	publishedSelection = state.selected;
	publishedWarp = state.warp;
	publishedRoute = std::move(route);
}

void Stop() {
	++state.generation;
	Publish(Zsg::Warp::BlockedProxy());
	if (state.job) {
		CloseHandle(state.job);
		state.job = nullptr;
	}
	if (auto p = std::exchange(state.process, nullptr)) {
		QObject::disconnect(p, nullptr, nullptr, nullptr);
		p->kill();
		p->deleteLater();
	}
}

QByteArray Protect(const QByteArray &bytes, bool seal) {
	DATA_BLOB in{ DWORD(bytes.size()), reinterpret_cast<BYTE *>(const_cast<char *>(bytes.constData())) };
	DATA_BLOB out{};
	const auto ok = seal
		? CryptProtectData(&in, L"netgram MASQUE", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)
		: CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out);
	if (!ok) return {};
	auto result = QByteArray(reinterpret_cast<const char *>(out.pbData), out.cbData);
	SecureZeroMemory(out.pbData, out.cbData);
	LocalFree(out.pbData);
	return result;
}

bool AttachJob(qint64 pid) {
	auto job = CreateJobObjectW(nullptr, nullptr);
	if (!job) return false;
	JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
	limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
	const auto child = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, DWORD(pid));
	const auto ok = child && SetInformationJobObject(job, JobObjectExtendedLimitInformation,
		&limits, sizeof(limits)) && AssignProcessToJobObject(job, child);
	if (child) CloseHandle(child);
	if (ok) state.job = job;
	else CloseHandle(job);
	return ok;
}

void Start(bool allowRegistration);

void Fail() {
	Stop();
	state.failed = true;
	state.status = u"Ошибка подключения. Прямой маршрут заблокирован."_q;
	Core::App().restartProxyConnections();
	const auto gen = state.generation;
	QTimer::singleShot(30000, QCoreApplication::instance(), [=] {
		if (gen == state.generation && state.initialized) Start(false);
	});
}



bool OwnsListener(qint64 pid, quint16 port) {
	ULONG size = 0;
	if (GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET,
			TCP_TABLE_OWNER_PID_LISTENER, 0) != ERROR_INSUFFICIENT_BUFFER) return false;
	std::vector<BYTE> buffer(size);
	if (GetExtendedTcpTable(buffer.data(), &size, FALSE, AF_INET,
			TCP_TABLE_OWNER_PID_LISTENER, 0) != NO_ERROR) return false;
	const auto table = reinterpret_cast<const MIB_TCPTABLE_OWNER_PID *>(buffer.data());
	for (DWORD i = 0; i != table->dwNumEntries; ++i) {
		const auto &row = table->table[i];
		if (row.dwOwningPid == DWORD(pid) && row.dwLocalPort == htons(port)
			&& row.dwLocalAddr == htonl(INADDR_LOOPBACK)) return true;
	}
	return false;
}

void RetryTransport() {
	if (state.warp && !state.http2) {
		state.http2 = true;
		Start(false);
	} else {
		Fail();
	}
}

void Probe(QProcess *process, const QNetworkProxy &route, quint64 generation) {
	auto timer = new QTimer(process);
	auto elapsed = QElapsedTimer();
	elapsed.start();
	QObject::connect(timer, &QTimer::timeout, timer, [=] {
		if (state.generation != generation) return;
		if (!OwnsListener(process->processId(), route.port())) {
			if (elapsed.elapsed() >= 10000) RetryTransport();
			return;
		}
		timer->stop();
		auto manager = new QNetworkAccessManager(process);
		manager->setProxy(route);
		auto request = QNetworkRequest(QUrl(state.warp
			? u"https://www.cloudflare.com/cdn-cgi/trace"_q
			: u"https://telegram.org/"_q));
		request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
			QNetworkRequest::ManualRedirectPolicy);
		request.setTransferTimeout(12000);
		const auto reply = state.warp ? manager->get(request) : manager->head(request);
		QTimer::singleShot(15000, reply, [=] { if (reply->isRunning()) reply->abort(); });
		QObject::connect(reply, &QNetworkReply::readyRead, reply, [=] {
			if (reply->bytesAvailable() > 8192) reply->abort();
		});
		QObject::connect(reply, &QNetworkReply::finished, process, [=] {
			manager->deleteLater();
			if (generation != state.generation) return;
			const auto code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
			const auto trace = reply->read(8192).split('\n');
			const auto success = reply->error() == QNetworkReply::NoError
				&& code >= 200 && code < 400
				&& (!state.warp || trace.contains("warp=on") || trace.contains("warp=plus"))
				&& OwnsListener(process->processId(), route.port());
			if (!success) { RetryTransport(); return; }
			Publish(route);
			state.status = state.warp
				? (state.http2 ? u"WARP: MASQUE HTTP/2"_q : u"WARP: MASQUE HTTP/3"_q)
				: u"Naive: соединение проверено"_q;
			Core::App().restartProxyConnections();
		});
	});
	timer->start(200);
}

void Start(bool allowRegistration) {
	Stop();
	state.failed = false;
	if (!state.warp && state.selected.type != MTP::ProxyData::Type::Naive) return;
	if (state.warp && state.selected.type != MTP::ProxyData::Type::None
		&& state.selected.type != MTP::ProxyData::Type::Mtproto) {
		state.status = u"Для WARP отключите выбранный прокси."_q;
		return;
	}
	const auto name = state.warp ? u"warp"_q : u"naive"_q;
	const auto path = QCoreApplication::applicationDirPath() + u"/transports/"_q + name + u".exe"_q;
	QFile exe(path);
	QCryptographicHash hash(QCryptographicHash::Sha256);
	if (!exe.open(QIODevice::ReadOnly) || !hash.addData(&exe)
		|| hash.result().toHex() != (state.warp ? NETGRAM_WARP_HASH : NETGRAM_NAIVE_HASH)) {
		Fail();
		return;
	}
	QTcpServer reservation;
	reservation.setProxy(QNetworkProxy::NoProxy);
	if (!reservation.listen(QHostAddress::LocalHost, 0)) { Fail(); return; }
	const auto port = reservation.serverPort();
	const auto token = [] { return QUuid::createUuid().toString(QUuid::Id128); };
	const auto user = token(), password = token();
	const auto route = QNetworkProxy(QNetworkProxy::Socks5Proxy, u"127.0.0.1"_q, port, user, password);
	auto config = QJsonObject();
	bool registering = false;
	const auto accountPath = Storage(u"masque.dat"_q);
	if (state.warp) {
		QFile saved(accountPath);
		if (saved.exists()) {
			if (!saved.open(QIODevice::ReadOnly) || saved.size() > 131072) { Fail(); return; }
			const auto account = QJsonDocument::fromJson(Protect(saved.readAll(), false)).object();
			if (account.isEmpty()) { Fail(); return; }
			config = {{"operation", "connect"}, {"account", account}, {"port", int(port)},
				{"user", user}, {"password", password}, {"http2", state.http2}};
		} else if (allowRegistration) {
			registering = true;
			config = {{"operation", "register"}, {"accept_tos", true}};
		} else { Fail(); return; }
	} else {
		QUrl upstream;
		upstream.setScheme(u"https"_q);
		upstream.setHost(state.selected.host);
		upstream.setPort(state.selected.port);
		upstream.setUserName(state.selected.user);
		upstream.setPassword(state.selected.password);
		if (!upstream.isValid() || upstream.host().isEmpty()) { Fail(); return; }
		const auto listen = u"socks://%1:%2@127.0.0.1:%3"_q.arg(user, password).arg(port);
		config = {{"listen", listen}, {"proxy", upstream.toString(QUrl::FullyEncoded)}};
	}
	auto p = state.process = new QProcess(QCoreApplication::instance());
	p->setProgram(path);
	p->setWorkingDirectory(QFileInfo(path).absolutePath());
	if (!state.warp) p->setArguments({ u"--netgram-stdin"_q });
	auto env = QProcessEnvironment();
	for (const auto key : { "SystemRoot", "WINDIR", "TEMP", "TMP", "LOCALAPPDATA" }) {
		env.insert(QString::fromLatin1(key), qEnvironmentVariable(key));
	}
	p->setProcessEnvironment(env);
	p->setStandardErrorFile(QProcess::nullDevice());
	if (!registering) {
		p->setStandardOutputFile(QProcess::nullDevice());
	} else {
		const auto gen = state.generation;
		QObject::connect(p, &QProcess::readyReadStandardOutput, p, [=] {
			if (gen == state.generation && p->bytesAvailable() > 65536) Fail();
		});
		QTimer::singleShot(45000, p, [=] {
			if (gen == state.generation) Fail();
		});
	}
	const auto gen = state.generation;
	QObject::connect(p, &QProcess::started, p, [=] {
		if (gen != state.generation) return;
		if (!AttachJob(p->processId())) { Fail(); return; }
		const auto data = QJsonDocument(config).toJson(QJsonDocument::Compact);
		if (p->write(data) != data.size()) { Fail(); return; }
		p->closeWriteChannel();
		if (!registering) {
			Probe(p, route, gen);
		}
	});
	QObject::connect(p, &QProcess::errorOccurred, p, [=](QProcess::ProcessError) {
		if (gen != state.generation) return;
		if (registering) Fail(); else RetryTransport();
	});
	QObject::connect(p, &QProcess::finished, p, [=](int code, QProcess::ExitStatus exit) {
		if (gen != state.generation) return;
		if (!registering) { RetryTransport(); return; }
		if (code || exit != QProcess::NormalExit || p->bytesAvailable() > 65536) {
			Fail(); return;
		}
		const auto bytes = p->readAllStandardOutput();
		if (QJsonDocument::fromJson(bytes).object().value(u"private_key"_q).toString().isEmpty()) {
			Fail(); return;
		}
		const auto sealed = Protect(bytes, true);
		QSaveFile saved(accountPath);
		if (sealed.isEmpty() || !saved.open(QIODevice::WriteOnly)
			|| saved.write(sealed) != sealed.size() || !saved.commit()) { Fail(); return; }
		Start(false);
	});
	state.status = registering ? u"Регистрация устройства Cloudflare…"_q
		: state.warp ? u"Подключение через WARP (MASQUE)…"_q : u"Подключение через Naive…"_q;
	reservation.close();
	p->start();
}

} // namespace

void Init() {
	QDir().mkpath(Storage(QString()));
	QSettings settings(Storage(u"transport.ini"_q), QSettings::IniFormat);
	state.warp = settings.value(u"warp"_q, false).toBool();
	state.http2 = false;
	state.initialized = true;
	Publish(Zsg::Warp::BlockedProxy());
	QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, [] {
		state.initialized = false;
		Stop();
	});
}

void Select(const MTP::ProxyData &proxy) {
	if (!state.initialized) return;
	if (state.selected != proxy) {
		state.selected = proxy;
		if (proxy.type == MTP::ProxyData::Type::Naive) Netgram::PathTest::Cancel();
		Start(false);
	} else if (state.warp && !state.process && !state.failed
			&& proxy.type == MTP::ProxyData::Type::None) {
		Start(false);
	}
}

void EnableWarp(bool enabled) {
	if (state.warp == enabled) return;
	state.warp = enabled;
	if (enabled) Netgram::PathTest::Cancel();
	state.http2 = false;
	QSettings settings(Storage(u"transport.ini"_q), QSettings::IniFormat);
	settings.setValue(u"warp"_q, enabled);
	Start(enabled);
	Core::App().restartProxyConnections();
}

std::optional<QNetworkProxy> ActiveRoute() {
	const std::lock_guard lock(routeMutex);
	if (publishedWarp || publishedSelection.type == MTP::ProxyData::Type::Naive) {
		return publishedRoute;
	}
	return std::nullopt;
}

bool WarpEnabled() {
	const std::lock_guard lock(routeMutex);
	return publishedWarp;
}

QString Status() { return state.warp ? state.status : u"Выключен"_q; }

QNetworkProxy Route(const MTP::ProxyData &proxy) {
	const std::lock_guard lock(routeMutex);
	if (publishedWarp && (proxy.type == MTP::ProxyData::Type::None
		|| proxy.type == MTP::ProxyData::Type::Mtproto)) return publishedRoute;
	if (!publishedWarp && proxy.type == MTP::ProxyData::Type::Naive
		&& proxy == publishedSelection) return publishedRoute;
	return Zsg::Warp::BlockedProxy();
}

} // namespace Netgram::Transport
