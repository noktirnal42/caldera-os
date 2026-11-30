# Security policy

Caldera OS is early, experimental software that has only run in QEMU. Do not use it to protect anything that matters yet.

## Reporting a vulnerability
Please report security problems **privately** through GitHub: *Security* tab -> *Report a vulnerability* (private security advisory). Do not open a public issue for an unfixed vulnerability.

Include what you saw, how to reproduce it (commit hash, how it was run), and the impact you expect. You will get an acknowledgement as soon as a maintainer sees it; there is no service-level promise at this stage of the project.

## What is in scope
The kernel, the user-space programs in `user/`, the update client and its manifest/signature handling (`user/update.c`, `kernel/update_manifest.c`, `kernel/crypto/`), the network stack, and the build and release tooling.

## Cryptography
Primitives are implemented from the RFCs and cross-checked against independent implementations in the test suite. They have **not** been independently audited. Do not rely on them for production secrets. Update manifests are Ed25519-signed; the release signing key never lives in this repository.
