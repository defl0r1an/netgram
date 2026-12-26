import re
from pathlib import Path
from session_private_sources import read_session_private_sources


SOURCE_DIR = Path(__file__).resolve().parents[1]
DIAGNOSTICS_H = SOURCE_DIR / "mtproto" / "proxy" / "diagnostics.h"
DIAGNOSTICS_CPP = SOURCE_DIR / "mtproto" / "proxy" / "diagnostics.cpp"
RUNTIME_CPP = SOURCE_DIR / "mtproto" / "runtime" / "runtime_environment.cpp"


def read(path):
    assert path.exists(), f"missing expected source file: {path}"
    return path.read_text(encoding="utf-8")


def function_body(source, signature):
    start = source.index(signature)
    brace = source.index("{", start)
    depth = 0
    for i in range(brace, len(source)):
        if source[i] == "{":
            depth += 1
        elif source[i] == "}":
            depth -= 1
            if depth == 0:
                return source[brace:i + 1]
    raise AssertionError(f"body not found: {signature}")


def mtp_phases():
    header = read(DIAGNOSTICS_H)
    enum = header[header.index("enum class ProxyDiagnosticsPhase"):]
    enum = enum[:enum.index("}")]
    return [name for name in re.findall(r"\bMtp\w+", enum)]


def test_every_mtp_phase_is_declared_emitted_and_formatted():
    phases = mtp_phases()
    # The whole point of MTP-source diagnostics is a release-visible view
    # of the session lifecycle; a phase that is declared but never emitted
    # (or never named in the formatter) is a silent hole - exactly how
    # mtp_key_destroyed was missing while the enum value existed.
    assert len(phases) >= 12
    session = read_session_private_sources()
    diagnostics = read(DIAGNOSTICS_CPP)
    for phase in phases:
        assert f"ProxyDiagnosticsPhase::{phase}" in session, (
            f"{phase} is never emitted from session_private.cpp")
        assert f"ProxyDiagnosticsPhase::{phase}" in diagnostics, (
            f"{phase} is not handled in diagnostics.cpp")


def test_mtp_events_use_the_dedicated_source_channel():
    session = read_session_private_sources()
    body = function_body(session, "void SessionPrivate::logMtprotoEvent(")
    direct = function_body(body, "if (proxy.type == ProxyData::Type::None)")
    proxied = function_body(body, "ReportProxyEvent(_runtime,")
    # MTP lifecycle events must land on the MTP source so they are on in
    # release builds alongside the MTProxy transport events, not gated
    # behind debug logging.
    assert "WriteProxyDiagnosticsLine(_runtime," in direct
    assert ".source = ProxyDiagnosticsSource::MTP" in direct
    for event in (direct, proxied):
        assert ".phase = phase" in event
        assert ".dc = mtprotoLogDc()" in event

    diagnostics = read(DIAGNOSTICS_CPP)
    source = function_body(diagnostics, "ProxyDiagnosticsSource SourceForReport(")
    assert (
        "IsMtpDiagnosticsPhase(report.phase) ? ProxyDiagnosticsSource::MTP"
    ) in " ".join(source.split())
    phases = function_body(diagnostics, "bool IsMtpDiagnosticsPhase(")
    assert "return true;" in phases
    for phase in mtp_phases():
        assert f"case ProxyDiagnosticsPhase::{phase}:" in phases.split("return true;", 1)[0]
    runtime = function_body(read(RUNTIME_CPP), "_descriptor.diagnostics.reportProxyEvent =")
    assert ".source = SourceForReport(report)" in runtime
    assert ".dc = std::move(report.dc)" in runtime


def test_key_lifecycle_events_are_logged():
    session = read_session_private_sources()

    def body(name):
        return function_body(session, "void " + name + "(")

    assert "_transport.connectToServer(afterConfig);" in body("SessionPrivate::connectToServer")
    assert "_messageHandler.handleReceived();" in body("SessionPrivate::handleReceived")
    receive = body("SessionMessageHandler::handleReceived")
    assert "_transport.noteMtprotoPayloadReceived();" in receive
    assert "owner->waitReceivedFailed();" in function_body(session, "waitForReceivedTimer(")
    for handler, phase in (
            ("SessionPrivate::destroyTemporaryKey", "MtpKeyDestroyed"),
            ("SessionTransport::connectToServer", "MtpConnecting"),
            ("SessionTransport::noteMtprotoPayloadReceived", "MtpFirstDataReceived"),
            ("SessionTransport::waitReceivedFailed", "MtpReceiveTimeout")):
        pattern = r"logMtprotoEvent\(\s*ProxyDiagnosticsPhase::" + phase + ","
        assert re.search(pattern, body(handler)), phase
