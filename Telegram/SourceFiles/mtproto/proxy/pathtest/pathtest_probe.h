#pragma once
#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <atomic>
#include <cstdint>
#include <string>
namespace MTP::details { struct WssRoute; }
namespace Netgram::PathTest {
struct ProbeResult {
 std::string cls = "silent";
 int64_t tcpMs = -1;
 int64_t ttfbMs = -1;
 int64_t totalMs = 0;
 std::string app;
 std::string detail;
};
[[nodiscard]] const char *ClassifyFirstBytes(const QByteArray &head);
[[nodiscard]] std::string Token(const QString &text);
[[nodiscard]] ProbeResult ProbeTcp(const QString &address, int port, int timeoutMs, const std::atomic<bool> &cancelled);
[[nodiscard]] ProbeResult ProbeRawHello(const QString &address, int port, const QByteArray &hello, int timeoutMs, const std::atomic<bool> &cancelled);
[[nodiscard]] ProbeResult ProbePlatformTls(const QString &address, int port, const QString &sni, int timeoutMs, const std::atomic<bool> &cancelled);
[[nodiscard]] ProbeResult ProbeWss(const MTP::details::WssRoute &route, const QString &address, int port, int timeoutMs, const std::atomic<bool> &cancelled);
} // namespace Netgram::PathTest
