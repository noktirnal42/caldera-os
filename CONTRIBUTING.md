# Contributing to Caldera OS

Thank you for looking. Caldera is a from-scratch operating system (not Linux-based, see `docs/IDENTITY.md`), so the bar for correctness is high and the way we work is deliberate.

## Before you start
- Read `README.md`, `docs/ROADMAP.md` (what exists and what does not), `docs/IDENTITY.md` (rules that keep Caldera its own) and `HANDOFF.md`.
- Open an issue first for anything bigger than a small fix, so the design can be discussed before code is written.
- Look for issues labelled `good first issue`.

## Ground rules
1. **No Linux code or ABI, no GPL code** in the kernel or base system. Permissive code may be vendored with its licence file.
2. **Every change is verified, and says how.** Add or extend a test; run the checks listed in the pull-request template. We use host tests with sanitizers, QEMU boot tests, independent oracles (for example Python's `cryptography` for crypto) and **mutation checks**: break the code on purpose and confirm a test fails.
3. **Be honest in docs and commit messages** about what was and was not verified. The roadmap lists limits; do not hide them.
4. **No secrets, personal data or private keys** in commits (a release signing seed must never be committed).
5. Keep commits focused; write the message as what changed and why. Use your GitHub noreply address if you do not want your email public.

## How to build and test
```
zsh tools/build-arm64.sh              # kernel, loader, user programs, disk image
zsh tools/test-arm64-memory.sh        # host test suite
zsh tools/run-qemu-arm64.sh           # boot under QEMU; expect 17 "test passed" lines and no FAILED
```
See the wiki "Getting started" page for prerequisites (Apple Silicon macOS, LLVM, QEMU, mtools).

## Pull requests
Branch from `main`, keep the change small, fill in the template, and make sure CI passes. A maintainer will review; expect questions about edge cases and failure modes.

## Licence
By contributing you agree that your contribution is licensed under the Apache License 2.0 (see `LICENSE`).

## Conduct
Be kind and professional; see `CODE_OF_CONDUCT.md`.
