# Caldera Agent Control

**Status: architecture proposal; no agent service implemented yet.**

Caldera can be operated by coding agents while it runs, but the agent protocol should not be embedded directly into the bootloader or kernel. MCP is most useful as a user-space interoperability layer; the kernel should remain a small, typed, auditable control substrate.

## Proposed layers

### Recovery loader

The loader may accept a signed recovery manifest containing narrowly defined actions such as selecting a boot profile, collecting a memory map, or launching a recovery image. It must not expose a general network listener or arbitrary write primitive.

### Kernel control ABI

The kernel owns a versioned control ABI with operations such as:

- read CPU, memory, interrupt, and scheduler state;
- inspect process and address-space metadata;
- request a controlled process stop/resume;
- query device and framebuffer state;
- submit a bounded kernel-debug request in development builds;
- create an auditable transaction for approved storage or recovery work.

The ABI uses typed messages and capability handles. It is not JSON and does not depend on a web runtime.

### Native agent service

The Caldera init/service layer can start an `agentd`-style native service. It authenticates a host agent, negotiates capabilities, records an audit trail, and translates MCP tools into the native control ABI. The service can expose transport adapters for virtio-serial, vsock, and authenticated local IPC.

## Capability levels

| Level | Scope | Default |
| --- | --- | --- |
| 0 | health, logs, version, read-only telemetry | enabled after pairing |
| 1 | windows, input, app launch, compositor inspection | user-approved |
| 2 | filesystem transactions and settings changes | user-approved, audited |
| 3 | devices, processes, scheduler diagnostics | development or explicit admin session |
| 4 | kernel debugging and memory mutation | recovery/development image only |

## Safety requirements

- Pairing keys and scoped capabilities; no anonymous control.
- Read-only default and explicit confirmation for destructive operations.
- Audit history with request, capability, result, and caller identity.
- Transaction boundaries and rollback for filesystem/settings mutations.
- Watchdog and session expiry so a disconnected agent cannot hold privileged state forever.
- Secure-boot-compatible signed recovery directives.
- Separate production and development policies.
- No direct arbitrary kernel-memory writes in a normal production boot.

## Why not MCP inside the kernel?

An MCP parser, transport stack, authentication logic, and tool registry would add code, memory pressure, and attack surface to the most privileged layer. Keeping MCP in a native service preserves interoperability while allowing the kernel ABI to remain deterministic, small, and testable.
