/* User-triggered path diagnostics, adapted to netgram's production transport. */
#include "mtproto/proxy/open_transport.h"
#include "mtproto/proxy/pathtest/pathtest_runner.h"
#include "mtproto/proxy/pathtest/pathtest_core.h"
#include "mtproto/proxy/pathtest/pathtest_probe.h"
#include "mtproto/proxy/mtproxy/client_hello_builder.h"
#include "mtproto/proxy/mtproxy/client_hello_profile.h"
#include "mtproto/proxy/wss/socket.h"
#include "core/application.h"
#include "mtproto/proxy/native/zsg_warp.h"
#include "core/core_settings.h"
#include "core/version.h"
#include "settings.h"
#include <crl/crl.h>
#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QRandomGenerator>
#include <QtCore/QSaveFile>
#include <QtCore/QThread>
#include <QtCore/QTimer>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QHostInfo>
#include <algorithm>
#include <atomic>
#include <memory>

namespace Netgram::PathTest {
namespace {
constexpr auto kTimeoutMs = 5000;
constexpr auto kAttempts = 12;
struct Target {
 QString host;
 QString sni;
 int port = 443;
 std::string kind;
 MTP::ProxyTlsProfile profile = MTP::ProxyTlsProfile::Auto;
 std::optional<MTP::details::WssRoute> wss;
 bool fakeTls = false;
};
struct State { std::atomic<bool> cancelled = false; };
std::shared_ptr<State> g_state;
bool g_running = false; // Main thread only, including completion.

std::vector<Target> Targets(bool all) {
 auto result = std::vector<Target>();
 auto &settings = Core::App().settings();
 const auto &proxySettings = settings.proxy();
 const auto profile = MTP::details::EffectiveClientHelloProfile(settings.proxyStealthOptions().tlsProfile);
 const auto add = [&](const MTP::ProxyData &proxy) {
  if (proxy.host.isEmpty() || !proxy.port) return;
  if (std::any_of(result.begin(), result.end(), [&](const Target &t) {
   return t.host.compare(proxy.host, Qt::CaseInsensitive) == 0 && t.port == proxy.port;
  })) return;
  auto target = Target(); target.host = proxy.host; target.port = proxy.port;
  target.sni = proxy.host; target.kind = "tcp_only"; target.profile = profile;
  if (proxy.type == MTP::ProxyData::Type::Mtproto) {
   // Decode only the public cover domain, never copy or decode the 16-byte account/proxy key.
   const auto &encoded = proxy.password;
   if (encoded.startsWith(QStringLiteral("ee"), Qt::CaseInsensitive)
    && encoded.size() > 34 && (encoded.size() % 2 == 0)) {
    const auto suffix = encoded.mid(34).toLatin1();
    const auto hex = std::all_of(suffix.begin(), suffix.end(), [](char c) {
     return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    });
    if (hex) { target.sni = QString::fromUtf8(QByteArray::fromHex(suffix)); target.fakeTls = !target.sni.isEmpty(); }
   }
   target.kind = target.fakeTls ? "faketls" : "mtproto_tcp_only";
  }
  result.push_back(std::move(target));
 };
 if (all) { for (const auto &proxy : proxySettings.list()) add(proxy); }
 else if (proxySettings.isEnabled()) { add(proxySettings.selected()); }
 // A system proxy or an enabled but invalid proxy must not silently become a direct WSS probe.
 if ((all || proxySettings.isDisabled()) && result.empty()) {
  const auto options = settings.proxyStealthOptions();
  auto route = MTP::details::WssCustomRoute(options);
  if (!route && options.transport == MTP::ProxyTransport::Wss) route = MTP::details::WssOfficialRoute(2);
  if (route && !route->direct) {
   auto target = Target(); target.host = route->relayHost; target.port = route->relayPort;
   target.sni = route->domain; target.kind = "wss"; target.wss = std::move(route);
   result.push_back(std::move(target));
  }
 }
 return result;
}

QString Resolve(const QString &host, const State &state) {
 auto address = QHostAddress();
 if (address.setAddress(host)) return address.toString();
 auto loop = QEventLoop(); auto timer = QTimer(); auto elapsed = QElapsedTimer();
 auto answer = QString(); elapsed.start(); timer.setInterval(50);
 const auto id = QHostInfo::lookupHost(host, &loop, [&](const QHostInfo &info) {
  if (info.error() == QHostInfo::NoError) {
   for (const auto &entry : info.addresses()) {
    if (answer.isEmpty() || entry.protocol() == QAbstractSocket::IPv4Protocol) answer = entry.toString();
    if (entry.protocol() == QAbstractSocket::IPv4Protocol) break;
   }
  }
  loop.quit();
 });
 QObject::connect(&timer, &QTimer::timeout, &loop, [&] {
  if (state.cancelled || elapsed.elapsed() >= kTimeoutMs) loop.quit();
 });
 timer.start(); loop.exec(); QHostInfo::abortHostLookup(id);
 return answer;
}

void Pause(int ms, const State &state) {
 for (auto waited = 0; waited < ms && !state.cancelled; waited += 50) QThread::msleep(50);
}
bool Write(const QString &path, const std::string &text) {
 auto file = QSaveFile(path);
 return file.open(QIODevice::WriteOnly)
  && file.write(text.data(), qint64(text.size())) == qint64(text.size()) && file.commit();
}

void Run(const std::shared_ptr<State> &state, std::vector<Target> targets, RunOptions options,
 const std::function<void(int)> &progress, const std::function<void(QString)> &done) {
 const auto started = QDateTime::currentDateTime(); auto clock = QElapsedTimer(); clock.start();
 auto hosts = std::vector<Host>();
 for (const auto &target : targets) hosts.push_back(MakeHost(target.host.toStdString(), target.port, target.kind, kRoleTarget, "selected_path"));
 const auto name = QStringLiteral("path-test-") + started.toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"));
 auto report = Report(name.toStdString(), started.toString(Qt::ISODate).toStdString(), options.realNames,
  {{"app", "netgram"}, {"app_version", AppVersionStr}, {"probe_scope", options.allServers ? "all_servers" : "selected_only"},
   {"probe_code", "production_qt_wss_and_faketls_builders"}, {"faketls_key", "random_not_the_secret"},
   {"faketls_psk_fragmentation", "none_in_probe"}, {"controls", "none"},
   {"limitations", "tcp_only_for_non_tls_proxies_no_account_login_no_dc_auth"}}, hosts);
 auto completed = 0;
 const auto total = std::max(1, int(targets.size()) * (2 + 2 * kAttempts));
 const auto notify = [&] {
  ++completed;
  if (progress) crl::on_main([=] { progress(std::min(99, completed * 100 / total)); });
 };
 for (auto index = 0; index < int(targets.size()) && !state->cancelled; ++index) {
  if (index) Pause(10000 + int(QRandomGenerator::global()->bounded(10001)), *state);
  if (state->cancelled) break;
  const auto &target = targets[index]; const auto &host = hosts[index];
  const auto add = [&](const char *step, int attempt, const std::string &profile, const ProbeResult &r) {
   report.add(MakeAttempt(clock.elapsed(), host.id, kRoleTarget, target.kind, profile, step,
    attempt, attempt ? kAttempts : 0, r.cls, r.totalMs, r.tcpMs, r.app, r.detail));
   notify();
  };
  const auto dnsAt = clock.elapsed(); const auto address = Resolve(target.host, *state);
  if (state->cancelled) break;
  report.add(MakeAttempt(dnsAt, host.id, kRoleTarget, target.kind, "platform", kStepDns,
   0, 0, address.isEmpty() ? kFailed : kOk, clock.elapsed()-dnsAt, -1, "", address.isEmpty() ? "no_address" : "resolved"));
  notify(); if (address.isEmpty()) continue;
  add(kStepTcp, 0, "platform", ProbeTcp(address, target.port, kTimeoutMs, state->cancelled));
  if (state->cancelled || (!target.wss && !target.fakeTls)) continue;
  for (auto attempt = 1; attempt <= kAttempts && !state->cancelled; ++attempt) {
   auto result = ProbeResult();
   auto profile = std::string("qt_wss");
   if (target.wss) result = ProbeWss(*target.wss, address, target.port, kTimeoutMs, state->cancelled);
   else {
    profile = MTP::details::ClientHelloProfile(target.profile).id;
    auto key = QByteArray(16, Qt::Uninitialized);
    for (auto &ch : key) ch = char(QRandomGenerator::global()->generate() & 0xff);
    const auto domain = target.sni.toUtf8();
    const auto hello = MTP::details::PrepareClientHello(MTP::details::PrepareClientHelloRules(target.profile),
     bytes::make_span(domain), bytes::make_span(key), target.profile, std::nullopt);
    if (hello.data.isEmpty()) { result.cls = kOther; result.detail = "hello_build_failed"; }
    else result = ProbeRawHello(address, target.port, hello.data, kTimeoutMs, state->cancelled);
   }
   if (state->cancelled) break;
   add(kStepRealClient, attempt, profile, result);
   add(kStepPlatformTls, attempt, "qt_ssl", ProbePlatformTls(address, target.port, target.sni, kTimeoutMs, state->cancelled));
   Pause(1500, *state);
  }
 }
 report.setFinishedNote(state->cancelled ? "cancelled" : "complete");
 const auto folder = LogsFolder(); const auto path = folder + '/' + name;
 const auto written = Write(path + QStringLiteral(".txt"), report.toText())
  && Write(path + QStringLiteral(".jsonl"), report.toJsonl());
 crl::on_main([=] {
  g_running = false; g_state.reset();
  if (progress) progress(100);
  if (done) done(written ? path + QStringLiteral(".txt") : QString());
 });
}
} // namespace
bool Running() { return g_running; }
void Cancel() { if (g_state) g_state->cancelled = true; }
QString LogsFolder() {
 const auto folder = cWorkingDir() + QStringLiteral("tdata/pathtest");
 QDir().mkpath(folder); return folder;
}
bool Start(RunOptions options, std::function<void(int)> progress, std::function<void(QString)> done) {
 if (g_running) return false;
#ifdef NETGRAM_OPEN_TRANSPORT
 if (Netgram::Transport::ActiveRoute()) { if (done) done(QString()); return false; }
#endif
 if (Zsg::Warp::Enabled()) { if (done) done(QString()); return false; }
 auto targets = Targets(options.allServers);
 if (targets.empty()) { if (done) done(QString()); return false; }
 g_running = true; g_state = std::make_shared<State>(); const auto state = g_state;
 auto thread = QThread::create([=, targets = std::move(targets)]() mutable {
  Run(state, std::move(targets), options, progress, done);
 });
 QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
 QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, thread, [=] {
  state->cancelled = true; thread->wait(6000);
 }, Qt::DirectConnection);
 thread->start(); return true;
}
} // namespace Netgram::PathTest
