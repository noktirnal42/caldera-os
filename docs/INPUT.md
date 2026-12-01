# Input and the live desktop

**Status: working in QEMU.** Keyboard, absolute pointer (tablet) and relative pointer (mouse) through virtio-input; a compositor that drives the window manager from them. Not for real hardware yet (that needs USB HID: xHCI + the HID class driver).

## Path of an event
`virtio-input device` -> `virtio_input.c` (polled queue of 8-byte Linux events) -> `input_core.c` (decode: scaling, buttons, layout) -> `compositor.c` (window manager, text) -> back buffer -> framebuffer.

- **Devices** (`tools/run-qemu-arm64.sh`): a keyboard and a tablet by default, `CALDERA_MOUSE=1` adds a relative mouse, `CALDERA_NO_INPUT=1` none. With none the boot-time static preview stays on screen.
- **Absolute pointers** report a range per axis in their configuration space (QEMU: 0-32767); `input_core` maps it exactly onto the screen. **Relative pointers** accumulate and clamp. A device that sends `BTN_TOUCH` (touchscreens, many touchpads) gets a left click.
- **Keys**: US layout, shift and caps lock; modifiers are tracked from the held-key set. Ctrl/Alt/Meta combinations are not text. **Key repeat**: a held repeatable key repeats after 400 ms, then every 50 ms (`INPUT_REPEAT_DELAY_MS`/`INPUT_REPEAT_INTERVAL_MS`, `input_tick` called each frame), with current modifiers; hardware `value==2` repeats are also forwarded. No other layouts; no repeat-rate configuration.
- **Desktop behaviour** (`compositor.h`): click focuses and raises; drag a title bar to move; drag the lower-right corner to resize; the close box closes; dock tiles 1, 2 and 7 open or raise Vault, Field and Climate; Alt-Tab cycles focus; FIELD takes typed text (Enter commits a line, which is also logged to the serial console as `compositor: line: ...`). Notable events are logged as `CALDERA ARM64: compositor: moved VAULT 124,170`, which is what the QEMU test reads.

## Verifying it yourself
```
zsh tools/test-input.sh        # boots with keyboard+tablet+mouse, injects events via QMP, checks the log and screendumps (build/input/*.png)
python3 tools/qemu_input.py SOCKET shot out.ppm   # against a QEMU started with CALDERA_QMP=SOCKET
```
`tools/qemu_input.py` is a small QMP client: `Qemu(path).move/ button/ drag/ key/ type/ screendump`. Absolute coordinates are rounded up so the guest's floor lands on the requested pixel.

## USB HID (QEMU)
`CALDERA_USB=1` adds an xHCI controller with a USB keyboard and tablet (`CALDERA_USB=mouse` also a mouse); `tools/test-usb.sh` runs the whole injected-input test over USB (with `CALDERA_NO_INPUT=1`, so no virtio-input is present). `xhci.c` resets the controller, resets and addresses each root-port device, reads its descriptors, sets the boot protocol and keeps 15 report buffers in flight per interrupt endpoint; `usb_hid.c` turns reports into input events. Reports from all devices go through one queue so a mouse button release is never overtaken by a later tablet move. Limits: root ports only (no hubs), no hot-plug, polled, at most 4 HID devices, absolute pointers recognised by a logical maximum of 0x7FFF in the report descriptor and assumed to use QEMU's report layout, no SuperSpeed-specific handling, no cache maintenance for non-coherent DMA.

## Known limits
No multi-touch, gestures, pointer acceleration, IME, clipboard, drag and drop, or hot-plug. Only FIELD takes input; other windows show sample content. The cursor is a software sprite drawn on the framebuffer (no vsync, no hardware cursor). The compositor runs in the kernel as a task: moving it to a user-space service needs shared memory and an input/window IPC protocol, which the process model does not have yet.
