#pragma once

#include "mtproto/runtime/proxy_data.h"

#include <QtNetwork/QNetworkProxy>
#include <optional>

namespace Netgram::Transport {

// Control operations run on the main thread. Route lookup also runs on MTP threads.
void Init();
void Select(const MTP::ProxyData &proxy);
void EnableWarp(bool enabled);
bool WarpEnabled();
QString Status();
std::optional<QNetworkProxy> ActiveRoute();
QNetworkProxy Route(const MTP::ProxyData &proxy);

} // namespace Netgram::Transport
