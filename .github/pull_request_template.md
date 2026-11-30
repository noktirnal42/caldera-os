## What and why

## How it was checked
- [ ] host tests (`zsh tools/test-arm64-memory.sh`)
- [ ] QEMU boot (`zsh tools/run-qemu-arm64.sh`: expected passes, 0 failures)
- [ ] network / web server tests if networking changed (`tools/test-net.sh`, `tools/test-httpd.sh`)
- [ ] docs and `CHANGELOG.md` updated

## Not verified / known gaps
