# Caldera Agent Application Bundle

**Status: planned; not implemented.**

Caldera will target a first-party agent workspace bundle containing:

- **Codex desktop**
- **Claude desktop**
- **OpenCode desktop**

The goal is for each app to be installed, configured, and ready to operate inside Caldera with the same user-facing workflows the user relies on on macOS, while preserving Caldera's native app and security model.

## Host audit snapshot

This is an existence-only, non-secret audit of the current Mac. It did not read keychain data, tokens, cookies, or configuration contents.

| Product | Current host evidence | Caldera implication |
| --- | --- | --- |
| Codex desktop | Embedded in `/Applications/ChatGPT.app`; bundled CLI at `/Applications/ChatGPT.app/Contents/Resources/codex-cli`; `/opt/homebrew/bin/codex` | Do not assume a standalone portable desktop binary; evaluate official distribution/API or build a native client |
| Claude desktop | `/Applications/Claude.app`, bundle ID `com.anthropic.claudefordesktop`, arm64 | Electron/macOS runtime and x86_64 VM target require a native port, supported runtime, or vendor build |
| OpenCode desktop | `/Applications/OpenCode.app`, bundle ID `ai.opencode.desktop`, arm64 | Same architecture/runtime constraint; source/license review required |

The current arm64 macOS binaries are not evidence that any of the three apps can run in Caldera's x86_64 VM. No redistribution or porting permission is assumed.

## Porting strategy

The exact strategy must be chosen per product after inspecting its official distribution and license:

1. Use a Caldera-compatible official distributable when the vendor provides one.
2. Port permitted source when the license and dependencies allow redistribution and modification.
3. Otherwise build a native Caldera client with equivalent workflows and official service/API integration.

Caldera must not copy proprietary app binaries, private frameworks, vendor credentials, or protected macOS application data without authorization. REA may be used for compatibility inspection and evidence gathering, but it does not change licensing or redistribution boundaries.

## Native integration contract

Each bundled app should integrate with:

- Strata window and workspace management;
- Vault file and project access;
- Caldera terminal and process sessions;
- Field for documentation and research;
- Climate accessibility, theme, motion, and privacy settings;
- secure credential storage and explicit authentication flows;
- the Caldera agent-control service and scoped MCP bridge;
- notifications, clipboard, drag-and-drop, and VM-aware host sharing.

## Configuration migration

The migration tool will separate portable preferences from secrets:

- Portable: theme, layout, workspace names, non-secret MCP endpoint definitions, editor preferences, prompt libraries, and approved project paths.
- Sensitive: access tokens, refresh tokens, cookies, SSH keys, and private certificates.

Sensitive material requires an explicit import or fresh sign-in. The migration report must list every item imported, skipped, transformed, or blocked. No macOS credential store is copied implicitly.

## Verification gates

For each app, the project must record:

- source or official package provenance;
- license and redistribution decision;
- Caldera package manifest and dependencies;
- first launch in QEMU;
- authentication/configuration status;
- file, terminal, window, and agent-control integration tests;
- offline/limited-network behavior;
- accessibility and reduced-motion behavior;
- exact limitations compared with the macOS experience.

## Host configuration roots to migrate by explicit user choice

The audit found these support roots by existence only:

- `~/Library/Application Support/Codex`
- `~/Library/Application Support/Claude`
- `~/Library/Application Support/Claude-3p`
- `~/.codex`
- `~/.config/opencode`
- `~/.local/share/opencode`
- `~/.opencode`

These are migration candidates, not copied data. A future importer must classify files, redact or skip secrets, and produce a user-readable import report.
