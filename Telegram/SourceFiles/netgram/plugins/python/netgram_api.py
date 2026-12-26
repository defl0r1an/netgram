"""Netgram 1.5 desktop API. No permission prompts or implicit grants."""
import json
import math
import _extera

_SCOPES = {
    "messages.read": "history_read",
    "folders.read": "folders_read",
    "player.read": "player_read",
    "player.control": "player_control",
    "composer.read": "compose_read",
    "composer.write": "compose_write",
    "ui.filter": "ui_filter",
    "media.filter": "media_filter",
    "files.events": "file_events",
    "messages.outgoing": "outgoing_filter",
}
TEXT_FIELDS = frozenset({"chat_title", "chat_subtitle", "dialog_name", "dialog_preview",
                         "message_text", "copy_text", "member_tag", "topic_title"})
MEDIA_FIELDS = frozenset({"webpage", "photo", "sticker", "animation", "file", "poll", "gift"})


def allowed(scope):
    check = getattr(_extera, "scope_allowed", None)
    return bool(scope in _SCOPES and check and check(_SCOPES[scope]))


def player():
    return json.loads(_extera.player_state()) if allowed("player.read") else {}


def playback(action, value=0):
    if action not in ("play", "pause", "toggle", "next", "prev", "stop", "seek"):
        raise ValueError("Unsupported player action")
    if not allowed("player.control"):
        return False
    value = float(value)
    if not math.isfinite(value) or (action == "seek" and not 0 <= value <= 1):
        raise ValueError("Invalid playback position")
    return _extera.player_action(action, value) is not False


def folders():
    return json.loads(_extera.dialog_filters()) if allowed("folders.read") else []


def chats():
    return json.loads(_extera.dialogs_list()) if allowed("folders.read") else []


def draft():
    return _extera.compose_get() if allowed("composer.read") else None


def set_draft(text, *, append=False):
    if not isinstance(text, str) or len(text) > 32768 or "\x00" in text:
        raise ValueError("Invalid draft")
    if not allowed("composer.write"):
        return False
    return _extera.compose_set(text, int(append)) is not False
