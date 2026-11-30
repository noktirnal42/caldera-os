#!/usr/bin/env python3
"""Ask a running QEMU to quit cleanly through its monitor socket (usage: qemu_quit.py SOCKET). Needed so that QEMU writes its emulated
FAT directory (fat:rw:) back to the host."""
import socket, sys, time
s = socket.socket(socket.AF_UNIX)
try:
    s.connect(sys.argv[1]); time.sleep(0.3); s.recv(4096); s.sendall(b"quit\n"); time.sleep(1.5)
except OSError:
    pass
