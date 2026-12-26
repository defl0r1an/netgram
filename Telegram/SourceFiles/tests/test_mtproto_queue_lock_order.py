from pathlib import Path
from session_private_sources import SESSION_PRIVATE_SOURCES


SOURCE_DIR = Path(__file__).resolve().parents[1]
SESSION_H = SOURCE_DIR / "mtproto" / "session" / "session.h"
SESSION_CPP = SOURCE_DIR / "mtproto" / "session" / "session.cpp"
SEND_CPP = SOURCE_DIR / "mtproto" / "session" / "private" / "send.cpp"
RECEIVE_CPP = SOURCE_DIR / "mtproto" / "session" / "private" / "receive.cpp"


def read(path):
    assert path.exists(), f"missing expected source file: {path}"
    return path.read_text(encoding="utf-8")


def function_body(source, signature):
    start = source.index(signature)
    brace = source.index("{", start)
    depth = 0
    for index in range(brace, len(source)):
        char = source[index]
        if char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
            if depth == 0:
                return source[brace + 1:index]
    raise AssertionError(f"function body not found: {signature}")


def private_sources():
    return "\n".join(read(path) for path in SESSION_PRIVATE_SOURCES)


def test_session_data_owns_cross_queue_transfer_api():
    header = read(SESSION_H)
    source = read(SESSION_CPP)

    for symbol in (
            "struct ToSendBatch",
            "struct SentRequest",
            "takeToSendBatch(",
            "takeSentRequest(",
            "takeAllSentRequests(",
            "takeToSendRequest(",
            "enqueueToSend(",
            "enqueueResentRequest(",
            "removeToSend(",
            "removeSent(",
            "hasToSend("):
        assert symbol in header

    for method in (
            "SessionData::takeToSendBatch(",
            "SessionData::takeSentRequest(",
            "SessionData::takeAllSentRequests(",
            "SessionData::takeToSendRequest(",
            "SessionData::enqueueToSend(",
            "SessionData::enqueueResentRequest(",
            "SessionData::removeToSend(",
            "SessionData::removeSent(",
            "SessionData::hasToSend("):
        assert method in source


def test_session_private_no_longer_reaches_into_to_send_queue():
    sources = private_sources()

    assert "toSendMutex()" not in sources
    assert "toSendMap()" not in sources


def test_resending_lookup_uses_one_read_only_snapshot_before_ack():
    lookup = function_body(read(SESSION_CPP), "SessionData::findResendingRequest(")
    assert lookup.count("QReadLocker lock(&_toSendLock);") == 1
    assert lookup.index("QReadLocker") < lookup.index("for (") < lookup.index("_toSend.find(resendingId)")
    assert "matches(i->second)" in lookup
    assert "_toSend.erase" not in lookup and "_toSend.remove" not in lookup
    body = function_body(read(RECEIVE_CPP), "SessionMessageHandler::handleDestroyAuthKeyAnswer(")
    assert body.index("haveSentMutex()") < body.index("findResendingRequest(") < body.index("requestsAcked(")
    assert "IsDestroyAuthKeyRequest);" in body
    assert "sentMsgId = queued->first;" in body
    assert "requestId = queued->second;" in body


def test_cross_queue_paths_do_not_depend_on_manual_unlocks():
    send = read(SEND_CPP)
    receive = read(RECEIVE_CPP)
    bodies = {
        "tryToSend": function_body(send, "void SessionPrivate::tryToSend("),
        "requestsAcked": function_body(
            receive,
            "void SessionMessageHandler::requestsAcked("),
        "resend": function_body(receive, "void SessionMessageHandler::resend("),
        "resendAll": function_body(
            receive,
            "void SessionMessageHandler::resendAll("),
    }

    assert "takeToSendBatch(" in bodies["tryToSend"]
    assert "takeToSendRequest(" in bodies["requestsAcked"]
    assert "takeSentRequest(" in bodies["resend"]
    assert "takeAllSentRequests(" in bodies["resendAll"]

    for name, body in bodies.items():
        assert ".unlock()" not in body, name
