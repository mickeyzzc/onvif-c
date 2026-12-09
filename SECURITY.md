# Security Policy

Report vulnerabilities through the repository's private GitHub security
advisories, not a public issue.

## Supported versions

The latest tag and `main`.

## Security posture

onvif-c is a minimal device library for ESP32 cameras. It serves
unauthenticated SOAP on the LAN **by design**: the trust boundary is the
network (see the firmware family's contract).

| Surface | Default | Rationale |
|---|---|---|
| SOAP authentication | Open (`auth_password == NULL`); set the callback to require WS-Security UsernameToken | MCU footprint first; the LAN is the boundary |
| WS-Security | UsernameToken PasswordDigest only; PasswordText is opt-in (`auth_allow_password_text`) and insecure without TLS | Digest does not put the password on the wire |
| HTTP Basic / Digest, TLS | Not implemented | Scope decision for a minimal MCU library; terminate TLS on a fronting proxy if needed |
| Events / discovery | Same open-by-default boundary | |

## Scope

In scope: SOAP/XML request parsing, the pull-point events ring, WS-Discovery
and the WS-Security verifier. Out of scope: network isolation, credential
storage and TLS termination (the firmware/integrator owns those).
