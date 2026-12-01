#include "mtproto/proxy/pathtest/pathtest_core.h"
#include <iostream>
#include <cstdlib>
using namespace Netgram::PathTest;
void Require(bool ok, const char *why) { if (!ok) { std::cerr << why << "\n"; std::exit(1); } }
int main() {
  Require(Sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA256 vector");
  Require(HostId(" EXAMPLE.COM ", 443) == HostId("example.com", 443), "canonical masked id");
  const auto secret = std::string("0123456789abcdef0123456789abcdef");
  Require(SafeToken(secret) == "redacted", "hex secret redaction");
  const auto host = MakeHost("private.example",443,"wss",kRoleTarget,"selected");
  auto masked = Report("test","2026-12-01",false,{}, {host});
  masked.add(MakeAttempt(0,host.id,kRoleTarget,"wss","qt",kStepRealClient,1,1,kServerHello,1,1,secret,secret));
  Require(masked.toText().find("private.example") == std::string::npos, "text hides hosts");
  Require(masked.toJsonl().find("private.example") == std::string::npos, "JSON hides hosts");
  Require(masked.toText().find(secret) == std::string::npos, "text hides secret fields");
  Require(masked.toJsonl().find(secret) == std::string::npos, "JSON hides secret fields");
  auto named = Report("test","2026-12-01",true,{}, {host});
  Require(named.toText().find("private.example") != std::string::npos, "explicit real names");
  Require(Judge(true,{},false)==kVerdictDnsFailed,"DNS verdict");
  auto attempt=MakeAttempt(0,host.id,kRoleTarget,"wss","qt",kStepRealClient,1,1,kConnectFailed,0,-1,"","");
  Require(Judge(false,{attempt},false)==kVerdictTcpBlocked,"TCP verdict");
  attempt.result=kSilent;
  Require(Judge(false,{attempt},false)==kVerdictSilentAfterTcp,"silent TLS verdict");
  attempt.result=kServerHello;
  Require(Judge(false,{attempt},false)==kVerdictOk,"answered handshake verdict");
  std::cout << "Path core privacy and classification: PASS\n";
  return 0;
}
