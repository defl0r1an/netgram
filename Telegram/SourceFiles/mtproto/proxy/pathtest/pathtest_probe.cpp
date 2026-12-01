/* Connection diagnostics. Uses the production ClientHello and WSS request builders. */
#include "mtproto/proxy/pathtest/pathtest_probe.h"
#include "mtproto/proxy/pathtest/pathtest_core.h"
#include "mtproto/proxy/wss/socket.h"
#include <QtCore/QElapsedTimer>
#include <QtCore/QRandomGenerator>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QSslSocket>
#include <QtNetwork/QTcpSocket>
#include <algorithm>
namespace Netgram::PathTest {
namespace {
[[nodiscard]] std::string ConnectToken(QAbstractSocket::SocketError error) {
	switch (error) {
	case QAbstractSocket::ConnectionRefusedError: return "refused";
	case QAbstractSocket::SocketTimeoutError: return "tcp_timeout";
	case QAbstractSocket::HostNotFoundError: return "no_address";
	case QAbstractSocket::NetworkError: return "unreachable";
	default: return "connect_error";
	}
}

bool Stopped(const std::atomic<bool> &cancelled) { return cancelled.load(); }
bool Connected(QAbstractSocket &socket, QElapsedTimer &timer, int timeout, const std::atomic<bool> &cancelled) {
 while (!Stopped(cancelled) && timer.elapsed() < timeout) {
  if (socket.state() == QAbstractSocket::ConnectedState) return true;
  if (socket.state() == QAbstractSocket::UnconnectedState) return false;
  socket.waitForConnected(50);
 }
 return socket.state() == QAbstractSocket::ConnectedState && !Stopped(cancelled);
}
} // namespace
const char *ClassifyFirstBytes(const QByteArray &head) {
	if (head.isEmpty()) {
		return kOther;
	}
	const auto type = uint8_t(head[0]);
	// A TLS record starts with its type and the legacy version 0x03 0x0x.
	const auto tlsVersion = (head.size() < 2) || (uint8_t(head[1]) == 0x03);
	if (type == 0x16 && tlsVersion) {
		return kServerHello;
	} else if (type == 0x15 && tlsVersion) {
		return kAlert;
	}
	return kOther;
}

std::string Token(const QString &text) {
	auto out = std::string();
	for (const auto ch : text.toLower().toLatin1()) {
		auto c = ch;
		const auto ok = (c >= 'a' && c <= 'z')
			|| (c >= '0' && c <= '9')
			|| c == '.' || c == ':' || c == '=' || c == '-';
		if (!ok) {
			c = '_';
		}
		if (c == '_' && (out.empty() || out.back() == '_')) {
			continue;
		}
		out.push_back(c);
		if (out.size() >= 48) {
			break;
		}
	}
	while (!out.empty() && out.back() == '_') {
		out.pop_back();
	}
	return out;
}

ProbeResult ProbeTcp(
		const QString &address,
		int port,
		int timeoutMs, const std::atomic<bool> &cancelled) {
	auto result = ProbeResult();
	auto total = QElapsedTimer();
	total.start();
	auto tcp = QTcpSocket();
	tcp.setProxy(QNetworkProxy::NoProxy); // the probe dials the host itself, never through the app's proxy
	tcp.connectToHost(address, quint16(port));
	if (Connected(tcp, total, timeoutMs, cancelled)) {
		result.cls = kOk;
		result.tcpMs = total.elapsed();
	} else {
		result.cls = kConnectFailed;
		result.detail = ConnectToken(tcp.error());
	}
	result.totalMs = total.elapsed();
	return result;
}

ProbeResult ProbeRawHello(
		const QString &address,
		int port,
		const QByteArray &hello,
		int timeoutMs, const std::atomic<bool> &cancelled) {
	auto result = ProbeResult();
	auto total = QElapsedTimer();
	total.start();
	auto tcp = QTcpSocket();
	tcp.setProxy(QNetworkProxy::NoProxy); // the probe dials the host itself, never through the app's proxy
	tcp.connectToHost(address, quint16(port));
	if (!Connected(tcp, total, timeoutMs, cancelled)) {
		result.cls = kConnectFailed;
		result.detail = ConnectToken(tcp.error());
		result.totalMs = total.elapsed();
		return result;
	}
	result.tcpMs = total.elapsed();
	auto sinceTcp = QElapsedTimer();
	sinceTcp.start();
	tcp.write(hello);
	tcp.flush();
	while (!Stopped(cancelled) && total.elapsed() < timeoutMs) {
		const auto wait = int(std::min<qint64>(timeoutMs - total.elapsed(), 50));
		if (tcp.bytesAvailable() > 0 || tcp.waitForReadyRead(wait)) {
			if (tcp.bytesAvailable() > 0) {
				result.cls = ClassifyFirstBytes(tcp.peek(6));
				result.ttfbMs = sinceTcp.elapsed();
				result.totalMs = total.elapsed();
				return result;
			}
		}
		if (tcp.state() != QAbstractSocket::ConnectedState) {
			const auto reset = tcp.errorString().contains(QStringLiteral("reset"), Qt::CaseInsensitive);
			result.cls = reset ? kRst : kFin;
			result.ttfbMs = sinceTcp.elapsed();
			result.detail = "peer_closed";
			result.totalMs = total.elapsed();
			return result;
		}
	}
	result.cls = kSilent;
	result.detail = "no_answer";
	result.totalMs = total.elapsed();
	return result;
}

ProbeResult ProbePlatformTls(
		const QString &address,
		int port,
		const QString &sni,
		int timeoutMs, const std::atomic<bool> &cancelled) {
	auto result = ProbeResult();
	auto total = QElapsedTimer();
	total.start();
	auto socket = QSslSocket();
	socket.setProxy(QNetworkProxy::NoProxy);
	// Report certificate failures as TLS failures; never weaken the application trust policy.
	socket.setPeerVerifyMode(QSslSocket::VerifyPeer);
	socket.connectToHostEncrypted(address, quint16(port), sni);
	while (!Stopped(cancelled) && !socket.isEncrypted() && total.elapsed() < timeoutMs
  && socket.state() != QAbstractSocket::UnconnectedState) { socket.waitForEncrypted(50); }
 if (socket.isEncrypted() && !Stopped(cancelled)) {
		result.cls = kOk;
		result.ttfbMs = total.elapsed();
	} else if (socket.state() == QAbstractSocket::ConnectedState) {
		// TCP is up and TLS never completed within the time: the server is silent to this stack too.
		result.cls = kSilent;
		result.detail = "no_answer";
	} else if (socket.error() == QAbstractSocket::RemoteHostClosedError) {
		result.cls = kFin;
		result.detail = "peer_closed";
	} else if (socket.error() == QAbstractSocket::SslHandshakeFailedError) {
		result.cls = kAlert;
		result.detail = "tls_handshake_failed";
	} else {
		result.cls = kConnectFailed;
		result.detail = ConnectToken(socket.error());
	}
	result.totalMs = total.elapsed();
	return result;
}



ProbeResult ProbeWss(const MTP::details::WssRoute &route, const QString &address, int port,
 int timeoutMs, const std::atomic<bool> &cancelled) {
 auto result = ProbeResult();
 auto total = QElapsedTimer(); total.start();
 auto socket = QSslSocket(); socket.setProxy(QNetworkProxy::NoProxy);
 socket.setPeerVerifyMode(QSslSocket::VerifyPeer);
 socket.connectToHostEncrypted(address, quint16(port), route.domain);
 while (!cancelled && !socket.isEncrypted() && total.elapsed() < timeoutMs
  && socket.state() != QAbstractSocket::UnconnectedState) { socket.waitForEncrypted(50); }
 if (!socket.isEncrypted() || cancelled) {
  result.cls = socket.error() == QAbstractSocket::SslHandshakeFailedError ? kAlert : kConnectFailed;
  result.detail = cancelled ? "cancelled" : "tls_failed";
  result.totalMs = total.elapsed(); return result;
 }
 result.tcpMs = total.elapsed();
 auto random = QByteArray(16, Qt::Uninitialized);
 for (auto &ch : random) ch = char(QRandomGenerator::global()->generate() & 0xff);
 const auto key = QString::fromLatin1(random.toBase64());
 socket.write(MTP::details::WssUpgradeRequest(route, key)); socket.flush();
 auto header = QByteArray();
 while (!cancelled && total.elapsed() < timeoutMs && header.size() <= 16384) {
  if (socket.bytesAvailable() || socket.waitForReadyRead(50)) {
   header += socket.read(16385 - header.size());
   if (header.contains("\r\n\r\n")) break;
  }
  if (socket.state() != QAbstractSocket::ConnectedState) break;
 }
 result.ttfbMs = total.elapsed(); result.totalMs = total.elapsed();
 const auto end = header.indexOf("\r\n\r\n");
 const auto complete = (end >= 0);
 const auto status = header.startsWith("HTTP/1.1 101 ") || header.startsWith("HTTP/1.0 101 ");
 const auto accepted = complete && status && MTP::details::WssUpgradeAccepted(header.left(end), key);
 result.cls = accepted ? kServerHello : kOther;
 result.app = accepted ? "upgrade_ok" : (complete ? "upgrade_refused" : "timeout");
 result.detail = cancelled ? "cancelled" : (accepted ? "" : "wss_upgrade_failed");
 return result;
}
} // namespace Netgram::PathTest
