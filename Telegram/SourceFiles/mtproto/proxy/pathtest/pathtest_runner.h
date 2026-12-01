#pragma once
#include <QtCore/QString>
#include <functional>
namespace Netgram::PathTest {
struct RunOptions {
 bool realNames = false;
 bool allServers = false;
};
[[nodiscard]] bool Running();
bool Start(RunOptions options, std::function<void(int)> progress, std::function<void(QString)> done);
void Cancel();
[[nodiscard]] QString LogsFolder();
} // namespace Netgram::PathTest
