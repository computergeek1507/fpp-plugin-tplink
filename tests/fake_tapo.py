#!/usr/bin/env python3
"""A fake Tapo device for the plugin's tests.

The KLAP side (hashes, key derivation, AES, sequence numbers) is python-kasa's
own code, so the plugin's C++ client is checked against the reference
implementation rather than against itself. Needs python-kasa installed.

The device behind it is a small model: a plug with a relay and an LED, three
strip outlets, and a colour bulb's hue/saturation/brightness. Tests steer it
and read what it saw over plain JSON at /test/*.

It also answers the old Kasa protocol (XOR on TCP) on PORT+1, with the same
IOT command handling, for tests of plugs that still use port 9999.

Usage: fake_tapo.py PORT
"""

import hashlib
import json
import secrets
import socketserver
import struct
import sys
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

from kasa.credentials import Credentials
from kasa.transports.xortransport import XorEncryption
from kasa.transports.klaptransport import (
    KlapEncryptionSession,
    KlapTransport,
    KlapTransportV2,
)

LOCK = threading.Lock()


def fresh_state():
    return {
        # How the device behaves
        "username": "user@example.com",
        "password": "s3cret!$ \"quoted\"",
        "version": 2,             # 2 = Tapo (SHA hashes), 1 = Kasa KLAP (MD5)
        "fail_next_403": 0,       # answer this many requests with HTTP 403
        "fail_next_code": 0,      # answer the next request with this error_code
        "chunked": False,         # send replies with Transfer-Encoding: chunked
        "iot_only": False,        # a Kasa device (EP40 on newer firmware) that does
                                  # KLAP but only knows the old IOT commands
        "smart_only": False,      # a Tapo device: IOT requests get a SMART error
        # What the device saw
        "handshakes": 0,
        "requests": [],
        # The device
        "device_on": False,
        "led_rule": "always",
        "children": {
            "child-aaa": {"position": 1, "device_on": False},
            "child-bbb": {"position": 2, "device_on": False},
            "child-ccc": {"position": 3, "device_on": False},
        },
        "iot_children": {"80063B00": False, "80063B01": False},  # EP40 outlets
        "led_off": 0,
        "hue": 0,
        "saturation": 0,
        "brightness": 100,
        "color_temp": 0,
        "transition_period": -1,
    }


STATE = fresh_state()
SESSIONS = {}  # cookie -> {"local", "remote", "auth", "session", "confirmed"}


def transport():
    return KlapTransportV2 if STATE["version"] == 2 else KlapTransport


def handle_smart(req):
    method = req.get("method")
    params = req.get("params") or {}
    if method == "get_device_info":
        return {k: STATE[k] for k in ("device_on", "hue", "saturation", "brightness", "color_temp")}
    if method == "set_device_info":
        for key in ("device_on", "hue", "saturation", "brightness", "color_temp"):
            if key in params:
                STATE[key] = params[key]
        return {}
    if method == "get_led_info":
        return {"led_rule": STATE["led_rule"], "led_status": STATE["led_rule"] != "never",
                "night_mode": {"night_mode_type": "unknown", "sunrise_offset": 0}}
    if method == "set_led_info":
        if "night_mode" not in params:
            raise ValueError(-1008)
        STATE["led_rule"] = params["led_rule"]
        return {}
    if method == "get_child_device_list":
        # Deliberately not in position order.
        order = ["child-ccc", "child-aaa", "child-bbb"]
        return {
            "child_device_list": [
                {"device_id": cid, "position": STATE["children"][cid]["position"],
                 "device_on": STATE["children"][cid]["device_on"]}
                for cid in order
            ],
            "start_index": 0,
            "sum": 3,
        }
    if method == "control_child":
        child = STATE["children"].get(params.get("device_id"))
        inner = params.get("requestData") or {}
        if child is None:
            return {"responseData": {"error_code": -1008}}
        if inner.get("method") == "set_device_info":
            child["device_on"] = inner.get("params", {}).get("device_on", child["device_on"])
            return {"responseData": {"error_code": 0, "result": {}}}
        return {"responseData": {"error_code": -1002}}
    raise ValueError(-1002)


LIGHTING = "smartlife.iot.smartbulb.lightingservice"


def is_iot(req):
    return "system" in req or LIGHTING in req


def handle_iot(req):
    """The old Kasa command set, as Kasa devices that moved to KLAP still speak it."""
    if LIGHTING in req:
        state = req[LIGHTING].get("transition_light_state", {})
        if "on_off" in state:
            STATE["device_on"] = bool(state["on_off"])
        for key in ("hue", "saturation", "brightness", "color_temp"):
            if key in state:
                STATE[key] = state[key]
        if "transition_period" in state:
            STATE["transition_period"] = state["transition_period"]
        return {LIGHTING: {"transition_light_state": {"on_off": 1 if STATE["device_on"] else 0, "err_code": 0}}}
    system = req["system"]
    child_ids = (req.get("context") or {}).get("child_ids")
    if "get_sysinfo" in system:
        info = {"alias": "Kasa on KLAP", "model": "HS100(US)", "deviceId": "DEV123",
                "relay_state": 1 if STATE["device_on"] else 0, "led_off": STATE["led_off"], "err_code": 0}
        if STATE["iot_only"]:
            info["model"] = "EP40(US)"
            info["children"] = [{"id": cid, "state": 1 if on else 0, "alias": "Outlet"}
                                for cid, on in STATE["iot_children"].items()]
            info["child_num"] = len(info["children"])
        return {"system": {"get_sysinfo": info}}
    if "set_relay_state" in system:
        on = bool(system["set_relay_state"]["state"])
        if child_ids:
            for cid in child_ids:
                if cid not in STATE["iot_children"]:
                    return {"system": {"set_relay_state": {"err_code": -14, "err_msg": "entry not exist"}}}
                STATE["iot_children"][cid] = on
        else:
            STATE["device_on"] = on
        return {"system": {"set_relay_state": {"err_code": 0}}}
    if "set_led_off" in system:
        STATE["led_off"] = system["set_led_off"]["off"]
        return {"system": {"set_led_off": {"err_code": 0}}}
    return {"system": {"err_code": -1}}


def handle_not_iot(req):
    """What an IOT-only device makes of a SMART request: every top-level key is
    an unknown module to it."""
    return {key: {"err_code": -1, "err_msg": "module not support"} for key in req}


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *args):
        pass

    def reply(self, status, body=b"", cookies=None, content_type="application/octet-stream"):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        if cookies:
            self.send_header("Set-Cookie", cookies)
        if STATE["chunked"] and body and self.path.startswith("/app/"):
            self.send_header("Transfer-Encoding", "chunked")
            self.send_header("Connection", "close")
            self.end_headers()
            half = len(body) // 2
            for piece in (body[:half], body[half:]):
                if piece:
                    self.wfile.write(b"%x\r\n" % len(piece) + piece + b"\r\n")
            self.wfile.write(b"0\r\n\r\n")
        else:
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(body)
        self.close_connection = True

    def cookie(self):
        for part in (self.headers.get("Cookie") or "").split(";"):
            name, _, value = part.strip().partition("=")
            if name == "TP_SESSIONID":
                return value
        return None

    def do_GET(self):
        with LOCK:
            if self.path == "/test/state":
                self.reply(200, json.dumps(STATE).encode(), content_type="application/json")
                return
        self.reply(404)

    def do_POST(self):
        length = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(length)
        url = urlparse(self.path)
        with LOCK:
            if url.path == "/test/reset":
                STATE.clear()
                STATE.update(fresh_state())
                SESSIONS.clear()
                self.reply(200, b"{}", content_type="application/json")
            elif url.path == "/test/set":
                STATE.update(json.loads(body))
                self.reply(200, b"{}", content_type="application/json")
            elif url.path == "/test/expire":
                SESSIONS.clear()
                self.reply(200, b"{}", content_type="application/json")
            elif url.path == "/app/handshake1":
                self.handshake1(body)
            elif url.path == "/app/handshake2":
                self.handshake2(body)
            elif url.path == "/app/request":
                self.app_request(body, int(parse_qs(url.query)["seq"][0]))
            else:
                self.reply(404)

    def handshake1(self, local_seed):
        if len(local_seed) != 16:
            self.reply(400)
            return
        t = transport()
        auth = t.generate_auth_hash(Credentials(STATE["username"], STATE["password"]))
        remote = secrets.token_bytes(16)
        cookie = secrets.token_hex(8).upper()
        SESSIONS[cookie] = {"local": local_seed, "remote": remote, "auth": auth,
                            "session": None, "confirmed": False}
        STATE["handshakes"] += 1
        server_hash = t.handshake1_seed_auth_hash(local_seed, remote, auth)
        self.reply(200, remote + server_hash, cookies=f"TP_SESSIONID={cookie};TIMEOUT=86400")

    def handshake2(self, payload):
        s = SESSIONS.get(self.cookie())
        if s is None:
            self.reply(403)
            return
        t = transport()
        if payload != t.handshake2_seed_auth_hash(s["local"], s["remote"], s["auth"]):
            self.reply(403)
            return
        s["confirmed"] = True
        s["session"] = KlapEncryptionSession(s["local"], s["remote"], s["auth"])
        self.reply(200)

    def app_request(self, payload, seq):
        s = SESSIONS.get(self.cookie())
        if s is None or not s["confirmed"] or STATE["fail_next_403"] > 0:
            if STATE["fail_next_403"] > 0:
                STATE["fail_next_403"] -= 1
            self.reply(403)
            return
        session = s["session"]
        # The device expects the next sequence number and a valid signature.
        if seq != session._seq + 1:
            self.reply(403)
            return
        ciphertext = payload[32:]
        signature = hashlib.sha256(session._sig + seq.to_bytes(4, "big", signed=True) + ciphertext).digest()
        if signature != payload[:32]:
            self.reply(403)
            return
        session._seq = seq
        session._generate_cipher()
        req = json.loads(session.decrypt(payload))
        STATE["requests"].append(req)
        if is_iot(req) and STATE["smart_only"]:
            resp = {"error_code": -1003}  # JSON_FORMAT_ERROR, as a Tapo plug answers
        elif is_iot(req):
            resp = handle_iot(req)
        elif STATE["iot_only"]:
            resp = handle_not_iot(req)
        elif STATE["fail_next_code"]:
            resp = {"error_code": STATE["fail_next_code"]}
            STATE["fail_next_code"] = 0
        else:
            try:
                resp = {"error_code": 0, "result": handle_smart(req)}
            except ValueError as ex:
                resp = {"error_code": ex.args[0]}
        # Encrypt the reply with the same sequence number, as a device does.
        session._seq = seq - 1
        enc, _ = session.encrypt(json.dumps(resp).encode())
        self.reply(200, enc)


class LegacyHandler(socketserver.BaseRequestHandler):
    """The old Kasa protocol: 4-byte length, then XOR-encrypted JSON."""

    def handle(self):
        header = self.request.recv(4, socket_flags())
        if len(header) < 4:
            return
        (length,) = struct.unpack(">I", header)
        data = b""
        while len(data) < length:
            chunk = self.request.recv(length - len(data))
            if not chunk:
                return
            data += chunk
        with LOCK:
            req = json.loads(XorEncryption.decrypt(data))
            STATE["requests"].append(req)
            resp = handle_iot(req) if is_iot(req) else {"err_code": -1}
        self.request.sendall(XorEncryption.encrypt(json.dumps(resp)))


def socket_flags():
    import socket
    return socket.MSG_WAITALL


def main():
    port = int(sys.argv[1])
    server = ThreadingHTTPServer(("127.0.0.1", port), Handler)
    legacy = socketserver.ThreadingTCPServer(("127.0.0.1", port + 1), LegacyHandler)
    legacy.daemon_threads = True
    threading.Thread(target=legacy.serve_forever, daemon=True).start()
    print(f"fake Tapo device on 127.0.0.1:{port} (legacy Kasa on {port + 1})", flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
