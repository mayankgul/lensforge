# LensForge — Vision & Roadmap

> An open-source, hardware-independent IP camera framework, built with modern C++ for portability, interoperability and reliability. Developed on macOS and Linux, with embedded Linux as the primary deployment target.

This is a living design and progress document. The architecture and platform support below are targets, not claims of implemented functionality.

## 1. Goals

- **Portable:** support macOS, generic Linux cameras, Raspberry Pi and Rockchip through interchangeable backends; enable community ports.
- **Hardware-free development:** develop and test the complete camera stack without specialized hardware using mock and synthetic camera backends.
- **Interoperable:** provide WS-Discovery, ONVIF, RTSP/RTP and a documented HTTP management API with a web UI.
- **Efficient:** use hardware acceleration where available, encode once per configured stream, and bound memory and queues.
- **Extensible:** support optional recording, playback, analytics, events and browser live view without coupling them to hardware.
- **Reliable and secure:** acknowledge configuration changes, recover from failures, enforce authentication and least privilege.
- **Contributor-friendly:** document interfaces, automate regression tests and require physical validation before claiming board support.

## 2. Architecture

Start with a modular monolith. Keep interfaces independent of process boundaries so media isolation via IPC can be added later if justified. Keep OS-specific and vendor-specific code out of the portable core.

```mermaid
flowchart TD
    NVR["NVR / VMS"] --> DISC["WS-Discovery"]
    NVR --> ONVIF["ONVIF adapter"]
    WEB["Browser / API client"] --> HTTP["HTTP API / Web UI"]
    DISC --> APP["Application services"]
    ONVIF --> APP
    HTTP --> APP
    APP --> CORE["Domain models / rules / capabilities"]
    APP --> PORTS["Abstract ports"]
    PORTS --> CFG["Configuration / persistence"]
    PORTS --> SYS["Optional macOS / Linux platform services"]
    PORTS --> MEDIA["Media engine"]
    MEDIA --> HAL["Media backend interface"]
    HAL --> MOCK["Mock / fault injection"]
    HAL --> GST["GStreamer reference backend"]
    GST --> SYN["Synthetic / file input"]
    GST --> MAC["macOS / AVFoundation"]
    GST --> V4L["Linux / V4L2"]
    HAL --> LIB["libcamera / Raspberry Pi"]
    HAL --> RK["Native Rockchip SDK"]
    MEDIA --> EVENTS["Event broker"]
    EVENTS --> ONVIF
    EVENTS --> HTTP
```

## 3. Media flow

Keep continuous media delivery separate from request-response control. Hardware-specific capture and encoding may be implemented as one integrated pipeline.

```mermaid
flowchart LR
    SRC["Camera / synthetic / file source"] --> PIPE["Capture / ISP"]
    PIPE --> ENC["Encode per stream"]
    PIPE -.-> AI["Optional analytics"]
    AI --> EVT["Events"]
    ENC --> HUB["Encoded media distributor"]
    HUB --> RTSP["RTSP / RTP"]
    HUB --> REC["Recording"]
    HUB --> LIVE["WebRTC / MSE"]
    PIPE -.-> SNAP["Snapshots"]
```

Each media consumer has a bounded queue and an independent overload policy. A slow client or storage failure must not indefinitely stall capture.

## 4. Configuration flow

```mermaid
sequenceDiagram
    participant C as ONVIF / HTTP
    participant A as Application service
    participant S as Configuration store
    participant M as Media backend
    C->>A: Request configuration change
    A->>A: Authorize and validate capabilities
    A->>S: Record pending revision
    A->>M: Apply settings with revision
    alt Applied successfully
        M-->>A: Acknowledge applied state
        A->>S: Commit applied revision
        A-->>C: Success
    else Rejected or timed out
        M-->>A: Failure or unknown state
        A->>S: Record failure / pending recovery
        A-->>C: Error
    end
```

Maintain desired and applied state separately; preserve a last-known-good configuration and reconcile uncertain outcomes after restart.

## 5. Initial technical direction

| Area               | Proposed choice                                                                                                         |
| ------------------ | ----------------------------------------------------------------------------------------------------------------------- |
| Language / build   | C++23, modern CMake, Ninja; Apple Clang / LLVM on macOS, GCC / Clang on Linux                                           |
| Development        | Native macOS first; Ubuntu machine for Linux, LAN discovery and soak tests                                              |
| Test backends      | Pure C++ mock for deterministic tests and fault injection; GStreamer `videotestsrc` and file input for actual media     |
| Real camera inputs | GStreamer AVFoundation / VideoToolbox where available on macOS; GStreamer / V4L2 on Linux                               |
| Embedded ports     | Raspberry Pi via libcamera and a suitable encoder; native Rockchip SDK where required; validate toolchains and hardware |
| Protocols          | ONVIF Profile T target, WS-Discovery, RTSP, HTTP                                                                        |
| Deployment         | Single daemon initially; optional isolated media process via Unix sockets / protobuf                                    |
| Quality            | Unit, integration and backend-contract tests; GitHub Actions on macOS, Linux x86-64 and ARM64                           |
| Licensing          | Decide project license and audit dependency / SDK redistribution terms before publishing                                |

### Hardware-free testing strategy

```mermaid
flowchart TD
    DEV["Native macOS development"] --> MOCK["Mock: rules and failure handling"]
    DEV --> SYN["Synthetic / file: end-to-end virtual IP camera"]
    DEV --> CAM["Mac webcam: real capture"]
    DEV --> CI["CI: macOS, Linux x86-64 / ARM64"]
    DEV --> LNX["Ubuntu machine / optional Linux VM"]
    LNX --> VIRT["Vivid / VIMC: Linux camera API tests"]
    LNX --> LAN["LAN multicast, protocol and soak tests"]
    CI --> HW["Future physical board / community validation"]
    VIRT --> HW
    LAN --> HW
```

- Use native macOS for everyday builds, debugging and end-to-end virtual camera tests.
- Use the available Ubuntu machine for Linux integration and LAN discovery. Add UTM or Docker only when useful; QEMU is optional for CPU/OS emulation, not camera hardware simulation.
- Use Vivid and VIMC where available to test V4L2 and libcamera integration. Simulation and ARM CI cannot validate real sensors, ISPs, hardware encoders or board performance.

Here is the flow that we will follow for testing:

```mermaid
flowchart TD
    DEV[macOS Development] --> GIT[Git Commit / Push]
    GIT --> CI[GitHub Actions]
    CI --> MAC[macOS ARM64 - Clang]
    CI --> LINUX[Linux x86-64 - GCC]
    CI --> ARM[Linux ARM64 - GCC]
    MAC --> TEST[CTest / Catch2]
    LINUX --> TEST
    ARM --> TEST
    TEST --> RESULT{All tests pass?}
    RESULT -->|Yes| PASS[Build validated]
    RESULT -->|No| FIX[Investigate failure]
    FIX --> DEV
```

### Target platform status

| Platform                         | Initial status                                |
| -------------------------------- | --------------------------------------------- |
| macOS / Linux synthetic camera   | Primary development targets — planned         |
| macOS webcam / Linux USB camera  | Planned                                       |
| Linux ARM64                      | Planned CI validation                         |
| Raspberry Pi 4/5, LuckFox RV1106 | Planned; physical hardware validation pending |
| Other boards                     | Community-driven                              |

## 6. Progress checklist

Check off milestones only when their acceptance criteria have been demonstrated.

### Phase 1 — Foundation

- [ ] Establish license, CMake targets, C++23 compiler baseline and macOS/Linux CI.
- [ ] Define portable domain models, capabilities and backend contracts.
- [ ] Implement a mock backend and deterministic unit / failure-injection tests.

### Phase 2 — Virtual camera and media

- [ ] Run a GStreamer synthetic camera on macOS without physical hardware.
- [ ] Stream H.264 via RTSP; verify playback in VLC on macOS and Linux.
- [ ] Add file-based media input and bounded shared media distribution.

### Phase 3 — Minimum viable IP camera

- [ ] Discover the virtual camera and retrieve its stream URI via ONVIF.
- [ ] Read and change supported settings via authenticated HTTP API and basic web UI.
- [ ] Verify configuration persistence and explicit apply results.
- [ ] Validate real LAN discovery and protocol interoperability on Ubuntu.

### Phase 4 — Portability

- [ ] Support macOS webcam and Linux V4L2 input; test with Vivid / VIMC where available.
- [ ] Pass Linux ARM64 builds and tests; evaluate ARM32 cross-build feasibility.
- [ ] Pass common backend-contract tests; document how to add a new platform.
- [ ] Validate Raspberry Pi capture, encoding and controls with physical hardware or community testers.
- [ ] Verify RV1106 toolchain feasibility, implement native Rockchip backend and obtain physical validation.

### Phase 5 — Interoperability and features

- [ ] Complete applicable ONVIF Profile T requirements and test with NVRs.
- [ ] Add browser live view, events, recording and playback.
- [ ] Add optional analytics; evaluate Profiles G and M as relevant.

### Phase 6 — Hardening

- [ ] Validate bounded resource usage, recovery, security and long-running stability.
- [ ] Measure hardware performance and introduce process isolation only where useful.
- [ ] Publish a documented, reproducible release with an accurate platform support matrix.

Board-specific validation is not a prerequisite for releasing the virtual or generic camera implementation.

## 7. Design guardrails

- Keep protocol types, OS-specific APIs and vendor SDK headers outside the portable domain core.
- Advertise only capabilities actually supported by the backend and enabled services.
- Reuse mature libraries; avoid custom protocols and premature abstraction.
- Prefer RAII, explicit ownership, testable interfaces and bounded concurrency.
- Keep firmware and OS administration optional; do not require root for ordinary camera operation.
- Keep mock and synthetic backends available throughout development; test real hardware before advertising board compatibility.

**First milestone:** a discoverable, configurable virtual ONVIF IP camera running natively on macOS, with reliable RTSP streaming and a reproducible Linux build. Embedded hardware and advanced features follow as the foundation matures.
