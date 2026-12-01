#!/usr/bin/env python3
"""USB hot-plug in QEMU: a bare xHCI controller, then devices are added and removed at run time through QMP (device_add / device_del) while the desktop runs.
usage: test-usb-hotplug.py LOG QMP_SOCKET"""
import os, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qemu_input
LOG, SOCK = sys.argv[1], sys.argv[2]
bad = 0
def ok(c, m):
    global bad
    print(("ok:   " if c else "FAIL: ") + m); bad += (not c)
def count(t):
    try: return open(LOG, errors="replace").read().replace("\r", "").count(t)
    except OSError: return 0
def wait(t, before, what, timeout=40):
    end = time.time() + timeout
    while time.time() < end:
        if count(t) > before: ok(True, what); return True
        time.sleep(0.2)
    ok(False, "timed out: " + what); return False
end = time.time() + 150
while count("compositor: running at") == 0 and time.time() < end: time.sleep(0.5)
ok(count("compositor: running at 800x600, input devices: 0") == 1, "the desktop runs with a controller and no device yet")
q = qemu_input.Qemu(SOCK); time.sleep(1)
def plug(driver, id_, ready):
    b = count(ready); q.cmd("device_add", driver=driver, bus="xhci.0", id=id_); wait(ready, b, f"plugging in {driver} at run time: {ready}")
def unplug(id_, gone):
    b = count(gone); q.cmd("device_del", id=id_); wait(gone, b, f"unplugging {id_}: {gone}")
plug("usb-tablet", "t1", "HID device ready: tablet")
plug("usb-kbd", "k1", "HID device ready: keyboard")
b = count("compositor: focus FIELD"); q.move(450, 260); time.sleep(.3); q.button(True); time.sleep(.3); q.button(False); wait("compositor: focus FIELD", b, "the hot-plugged tablet clicks FIELD")
b = count("compositor: line: hot"); q.type("hot"); q.tap("ret"); wait("compositor: line: hot", b, "the hot-plugged keyboard types into it")
q.key("shift", True); time.sleep(.3)                                                                      # a key is held when the keyboard goes away: it must not stay stuck
unplug("k1", "HID device removed: keyboard")
b = count("compositor: line:")
try: q.type("zz"); q.tap("ret"); refused = False
except RuntimeError: refused = True                                                                       # QEMU itself has no keyboard to send to any more
time.sleep(2)
ok(count("compositor: line:") == b, "after unplugging, typing produces nothing" + (" (QEMU has no keyboard to deliver to)" if refused else ""))
plug("usb-kbd", "k2", "HID device ready: keyboard")
try: q.key("shift", False)
except RuntimeError: pass
q.type("back"); q.tap("ret")
end = time.time() + 20
while time.time() < end and count("compositor: line: back") == 0 and count("compositor: line: BACK") == 0: time.sleep(.3)
ok(count("compositor: line: back") == 1, "the replugged keyboard types again, and the shift that was held at removal did not stay stuck (lower case)")
unplug("t1", "HID device removed: tablet")
ok(count("FAILED") == 0 and count("compositor: USB: configure") == 0, "no errors were reported")
print("USB hot-plug test " + ("FAILED" if bad else "passed")); sys.exit(1 if bad else 0)
