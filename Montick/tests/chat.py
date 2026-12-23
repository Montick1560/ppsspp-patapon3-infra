"""Run from the fork root with the path to the native infra_server.py."""
import ctypes as c
import hashlib
import importlib.util
from pathlib import Path
import socket
import sys
import tempfile
import threading
import time

spec = importlib.util.spec_from_file_location("infra_server", sys.argv[1])
server = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = server
spec.loader.exec_module(server)
dll = c.CDLL(str(Path("Lab/MontickInfra.dll").resolve()))
line = c.CFUNCTYPE(None, c.c_void_p, c.c_char_p, c.c_int64)
chat = dll.MontickChat
chat.argtypes = [c.c_int, c.c_char_p, line, c.c_void_p, c.POINTER(c.c_int)]
state = (c.c_int * 3)()
address = b"tcp://127.0.0.1:9998"
mac = bytes.fromhex("aabbccddeeff")

def read(room=0, send=None):
    lines = []
    chat((state[2] or -1) if room == 1 else room, send, line(lambda _, s, t: lines.append(s.decode())), None, state)
    return lines

def wait_for(text, room=0):
    for _ in range(150):
        lines = read(room)
        if any(text in s for s in lines):
            return lines
        time.sleep(.05)
    raise AssertionError((text, lines, list(state)))

srv = server.Server("127.0.0.1", 9998, 0, max_per_addr=16, logger=lambda msg: None)
threading.Thread(target=srv.serve, daemon=True).start()
with tempfile.TemporaryDirectory() as folder:
    identity = Path(folder) / "chat.id"
    def start():
        dll.MontickProfile(b"PLAYER", str(identity).encode(), address, 0)
        dll.Start(0x2000000, 0x09000000, mac)
    start()
    other = server.TestClient(9998)
    other.ok("login", online_id="OTHER", chat=1, chat_console="bbbb00000002", ident="b"*64)
    other.ok("chat_send", channel="global", text="historia")
    wait_for("historia")
    assert not state[2]
    read(1, b"not in room")
    assert not any("not in room" in s for s in read())
    srv.chat_gap = 10
    read(0, "espa\u00f1ol".encode())
    assert other.event(lambda e: e.get("text") == "espa\u00f1ol")["channel"] == "global"
    read(0, b"slow down")
    wait_for("Wait")
    srv.chat_gap = 0
    ident = hashlib.blake2b(address, key=identity.read_bytes().split()[0], digest_size=32).hexdigest()
    player = server.TestClient(9998)
    player.ok("login", online_id="PLAYER", console=mac.hex(), ident=ident)
    first = player.ok("create", max_slot=4, flag_attr=0x04000000, ints=server.GAME_INTS, bins=[], member_bins=[])
    for _ in range(150):
        read(1)
        if state[2]:
            break
        time.sleep(.05)
    assert state[2]
    teammate = server.TestClient(9998)
    teammate.ok("login", online_id="TEAM", console="cccc00000003", ident="c"*64)
    teammate.ok("join", room_id=first["room"]["id"])
    peer = server.TestClient(9998)
    peer.ok("login", online_id="TEAM", chat=1, chat_console="cccc00000003", ident="c"*64)
    old_token = state[2]
    read(1, b"private")
    wait_for("private", 1)
    assert peer.event(lambda e: e.get("text") == "private")["channel"] == "room"
    peer.ok("chat_send", channel="room", text="reply from teammate")
    assert sum("reply from teammate" in line for line in wait_for("reply from teammate", 1)) == 1
    peer.close()
    teammate.close()
    assert not other.ok("chat_history")["room"]
    assert not any(e.get("text") == "private" for e in other.events)
    player.ok("leave", room_id=first["room"]["id"])
    player.ok("create", max_slot=4, flag_attr=0x04000000, ints=server.GAME_INTS, bins=[], member_bins=[])
    read(1, b"stale draft")
    wait_for("Room changed", 1)
    assert not any("private" in s or "stale draft" in s for s in read(1))
    chat(old_token, b"old room draft", line(lambda *_: None), None, state)
    assert state[0] == -1, "draft must stay bound to original room"
    read(1, ("\u00f1" * 121).encode())
    assert state[0] == -1, "overlong draft must be retained"
    wait_for("120", 1)
    read(1, ("\u00f1" * 120).encode())
    wait_for("\u00f1" * 120, 1)
    read(1, b"second room")
    wait_for("second room", 1)
    player.close()
    for _ in range(150):
        lines = read(1)
        if not state[2]:
            break
        time.sleep(.05)
    assert not state[2] and not any("private" in s for s in lines)
    client = next(c for c in list(srv.conns.values()) if c.chat and c.online_id == "PLAYER")
    client.sock.shutdown(socket.SHUT_RDWR)
    other.ok("chat_send", channel="global", text="reconnected")
    wait_for("reconnected")
    dll.MontickReset()
    start()
    assert sum("espa\u00f1ol" in s for s in wait_for("espa\u00f1ol")) == 1
    dll.MontickReset()
    login = srv.op_login
    def legacy_login(conn, msg):
        reply = login(conn, msg)
        reply.pop("chat", None)
        return reply
    srv.op_login = legacy_login
    start()
    wait_for("Chat unsupported")
    dll.MontickReset()
    other.close()
    print("PASS bidirectional room delivery, history, UTF-8, rate, room isolation, switch, leave, reconnect, restart, unsupported server")
