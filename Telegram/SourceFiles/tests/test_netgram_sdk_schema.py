"""Check SDK wire compatibility using offline packets from the client TL schema."""
import importlib.util
from pathlib import Path
import struct
import unittest


SOURCE = Path(__file__).resolve().parents[1]
SDK = SOURCE / "netgram/plugins/python"
spec = importlib.util.spec_from_file_location("netgram_test_tl", SDK / "tl_runtime.py")
tl = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tl)
rpc = tl.TLRPC


def words(*values):
    return struct.pack(f"<{len(values)}I", *values)


VECTOR = 0x1CB5C415
EMPTY = words(VECTOR, 0)
TRUE = 0x997275B5
FALSE = 0xBC799737


class SdkSchemaTests(unittest.TestCase):
    def test_packaged_schema_matches_client(self):
        bundled = SDK / "tl/api.tl"
        client = SOURCE / "mtproto/scheme/api.tl"
        self.assertEqual([Path(p) for p in tl._scheme_paths()], [bundled])
        self.assertTrue(bundled.read_text(encoding="utf-8") == client.read_text(encoding="utf-8"),
                        "Sync the bundled SDK schema with mtproto/scheme/api.tl")

    def test_dialogs_with_and_without_topics(self):
        request = rpc.TL_messages_getDialogs(
            exclude_pinned=True, folder_id=0, offset_peer=rpc.TL_inputPeerEmpty(), limit=20)
        self.assertEqual(tl.serialize(request), words(0xA0F4CB4F, 3, 0, 0, 0, 0x7F3B18EA, 20, 0, 0))
        result = tl.result_type(request)
        self.assertEqual(result, "messages.Dialogs")
        packet = words(0x2DFDD993, 0) + EMPTY * 3 + words(VECTOR, 1, 0xD3BC4B7A, 42, 0)
        dialogs = tl.deserialize(packet, result)
        self.assertIsInstance(dialogs, rpc.TL_messages_dialogs)
        self.assertIsNone(dialogs.topics)
        self.assertEqual(dialogs.users.get(0).id, 42)
        packet = words(0xD1747044, 1, 63, VECTOR, 1, 0x023F109B, 101) + EMPTY * 4
        page = tl.deserialize(packet, result)
        self.assertIsInstance(page, rpc.TL_messages_dialogsSlice)
        self.assertEqual(page.count, 63)
        self.assertEqual(page.topics[0].id, 101)
        self.assertEqual(tl.serialize(page), packet)

    def test_forum_topics_flags_and_long_ids(self):
        icon = (1 << 40) + 9
        request = rpc.TL_messages_getForumTopics(
            peer=rpc.TL_inputPeerSelf(), q="tg", icon_emoji_id=icon, closed=False, limit=25)
        expected = (words(0xC68C219A, 7, 0x7DA07EC9) + b"\x02tg\x00"
                    + struct.pack("<q", icon) + words(FALSE, 0, 0, 0, 25))
        self.assertEqual(tl.serialize(request), expected)
        self.assertIs(tl.deserialize(expected).closed, False)
        packet = (words(0xA9CE6E95, 3, VECTOR, 1) + struct.pack("<q", icon)
                  + words(1, VECTOR, 1, 0x023F109B, 102) + EMPTY * 3 + words(123))
        page = tl.deserialize(packet, tl.result_type(request))
        self.assertIsInstance(page, rpc.TL_messages_forumTopics)
        self.assertTrue(page.order_by_create_date)
        self.assertEqual(page.top_icons, [icon])
        self.assertEqual(page.topics[0].id, 102)
        self.assertEqual(page.pts, 123)
        self.assertEqual(tl.serialize(page), packet)

    def test_channel_flags(self):
        channel = rpc.TL_inputChannel(channel_id=3000000001, access_hash=-5)
        for enabled in (False, True):
            with self.subTest(for_news=enabled):
                request = rpc.TL_channels_joinChannel(channel=channel, for_news=enabled)
                expected = words(0x416CB50C, int(enabled), 0xF35AEC28) + struct.pack("<qq", 3000000001, -5)
                self.assertEqual(tl.serialize(request), expected)

    def test_bool_response_keeps_tl_class_and_nested_values_are_python_bools(self):
        for constructor, cls, value in ((TRUE, rpc.TL_boolTrue, True), (FALSE, rpc.TL_boolFalse, False)):
            with self.subTest(value=value):
                payload = words(constructor)
                result = tl.result_type(rpc.TL_messages_setTyping())
                reply = tl.deserialize(payload, result)
                self.assertIsInstance(reply, cls)
                self.assertIs(bool(reply), value)
                self.assertEqual(tl.serialize(reply), payload)
                self.assertIs(tl.deserialize(payload), value)
                request = rpc.TL_account_updateStatus(offline=reply)
                self.assertIs(tl.deserialize(tl.serialize(request)).offline, value)
        vector = tl.deserialize(words(VECTOR, 2, FALSE, TRUE), "Vector<Bool>")
        self.assertIs(vector.objects[0], False)
        self.assertIs(vector.objects[1], True)

    def test_layer_239_providers_and_collectible_username(self):
        providers = rpc.TL_agent_getProviders(hash=123)
        self.assertEqual(tl.serialize(providers), words(0xCE0E7413, 123, 0))
        result = tl.deserialize(words(0x43F756AD), tl.result_type(providers))
        self.assertIsInstance(result, rpc.TL_agent_providersNotModified)
        req = rpc.TL_fragment_assignUsername(peer=rpc.TL_inputPeerSelf(), username="example")
        packet = words(0x62C97DE4, 1, 0x7DA07EC9) + b"\x07example"
        self.assertEqual(tl.serialize(req), packet)
        self.assertEqual(tl.deserialize(packet).username, "example")
        result = tl.deserialize(words(0x5097FA34), tl.result_type(req))
        self.assertIsInstance(result, rpc.TL_fragment_assignUsernameResultAssigned)

    def test_invalid_constructors_and_truncation_are_rejected(self):
        for data, result in ((words(0x01020304), "Bool"), (words(0x01020304), "messages.Dialogs"),
                             (words(VECTOR, 1, 0x01020304), "Vector<Bool>"),
                             (words(0xD1747044, 1, 2), "messages.Dialogs"), (b"\x00", "Bool")):
            with self.subTest(data=data, result=result), self.assertRaises(ValueError):
                tl.deserialize(data, result)


if __name__ == "__main__":
    unittest.main()
