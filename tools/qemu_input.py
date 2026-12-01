#!/usr/bin/env python3
"""Inject keyboard and pointer events into a running QEMU through QMP (`-qmp unix:SOCKET,server,nowait`, see CALDERA_QMP in tools/run-qemu-arm64.sh) and take
screendumps. The events enter QEMU's input layer exactly as a person's would, so the guest sees them through its virtio-input devices (keyboard, tablet).
Used by tools/test-input.sh; importable (`import qemu_input`). usage: qemu_input.py SOCKET shot OUT.ppm"""
import json, socket, sys, time

# printable ASCII -> (qcode, needs shift), US layout. QEMU translates qcodes to Linux key codes itself, which makes it an independent oracle for the guest's keymap.
QCODE = {}
for c in "abcdefghijklmnopqrstuvwxyz":
    QCODE[c] = (c, False); QCODE[c.upper()] = (c, True)
for c, shifted in zip("1234567890", "!@#$%^&*()"):
    QCODE[c] = (c, False); QCODE[shifted] = (c, True)
for plain, shifted, name in [("-", "_", "minus"), ("=", "+", "equal"), ("[", "{", "bracket_left"), ("]", "}", "bracket_right"), ("\\", "|", "backslash"), (";", ":", "semicolon"),
                             ("'", '"', "apostrophe"), ("`", "~", "grave_accent"), (",", "<", "comma"), (".", ">", "dot"), ("/", "?", "slash")]:
    QCODE[plain] = (name, False); QCODE[shifted] = (name, True)
QCODE[" "] = ("spc", False); QCODE["\n"] = ("ret", False)

class Qemu:
    def __init__(self, path, timeout=20):
        self.s = socket.socket(socket.AF_UNIX); self.s.settimeout(timeout); self.s.connect(path); self.buf = b""
        self._read_obj()                                    # greeting
        self.cmd("qmp_capabilities")
    def _read_obj(self):
        while True:
            try:
                obj, end = json.JSONDecoder().raw_decode(self.buf.decode()); self.buf = self.buf[len(self.buf.decode()[:end].encode()):].lstrip(); return obj
            except ValueError:
                chunk = self.s.recv(65536)
                if not chunk: raise ConnectionError("QEMU closed the QMP socket (it exited or crashed)")           # a dead QEMU must not make a test spin forever
                self.buf += chunk
    def cmd(self, name, **args):
        self.s.sendall(json.dumps({"execute": name, **({"arguments": args} if args else {})}).encode() + b"\n")
        while True:
            r = self._read_obj()
            if "return" in r: return r["return"]
            if "error" in r: raise RuntimeError(r["error"])
    def events(self, evs): self.cmd("input-send-event", events=evs)
    def move(self, x, y, w=800, h=600):                    # absolute tablet axes run 0..32767 across the whole screen
        # ceil, so the guest's floor(v * (w - 1) / 32767) lands on exactly the pixel asked for
        cx = -(-x * 32767 // (w - 1)); cy = -(-y * 32767 // (h - 1))
        self.events([{"type": "abs", "data": {"axis": "x", "value": cx}}, {"type": "abs", "data": {"axis": "y", "value": cy}}])
    def rel(self, dx, dy): self.events([{"type": "rel", "data": {"axis": "x", "value": dx}}, {"type": "rel", "data": {"axis": "y", "value": dy}}])
    def button(self, down, name="left"): self.events([{"type": "btn", "data": {"button": name, "down": down}}])
    def key(self, qcode, down): self.events([{"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": qcode}}}])
    def tap(self, qcode, *mods):
        for m in mods: self.key(m, True)
        self.key(qcode, True); self.key(qcode, False)
        for m in reversed(mods): self.key(m, False)
    def type(self, text, pause=0.02):
        for ch in text:
            q, shift = QCODE[ch]
            self.tap(q, *(["shift"] if shift else [])); time.sleep(pause)
    def drag(self, x0, y0, x1, y1, steps=12, pause=0.05, w=800, h=600):
        self.move(x0, y0, w, h); time.sleep(max(pause, 0.2)); self.button(True); time.sleep(pause)      # the pointer must have arrived before the press: the press comes from another device (the relative mouse) and the compositor reads devices in turn, see HANDOFF: a pointer move that follows a click too closely was seen to be lost, so tests leave a settle time after clicks
        for i in range(1, steps + 1): self.move(x0 + (x1 - x0) * i // steps, y0 + (y1 - y0) * i // steps, w, h); time.sleep(pause)
        self.button(False)
    def wheel(self, up=True, n=1):                          # the scroll wheel: QEMU models it as a pair of button events
        for _ in range(n): self.button(True, "wheel-up" if up else "wheel-down"); self.button(False, "wheel-up" if up else "wheel-down"); time.sleep(0.05)
    def screendump(self, path): self.cmd("screendump", filename=path)

if __name__ == "__main__":
    q = Qemu(sys.argv[1])
    if sys.argv[2] == "shot": q.screendump(sys.argv[3])
