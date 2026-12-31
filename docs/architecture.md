# Architecture

[← Back to README](../README.md) · [Deployment](deployment.md) · [Configuration](configuration.md) · [Cameras & AI](cameras-and-ai.md) · [User guide](user-guide.md) · [Operations](operations.md)

---

## One process

```
                       ┌────────────────────────── smarthall (one C++20 process) ──────────────────────────┐
 browser ── HTTP ─────►│ cpp-httplib · routing · sessions/CSRF · Jinja-compatible templates · SQLite (WAL) │
                       │                                                                                   │
 IP cameras ── RTSP ──►│ vision::RtspCapture ─► camera session (one per camera) ─► gate / dining handlers ─► DB│
                       │  one shared connection     detect ─► track ─► recognise ─► confirm                │
                       │  per stream, VA-API GPU        │                    │                             │
                       │  decoding                      ▼                    ▼                             │
                       │                         vision::FaceEngine (shared by all cameras, thread-safe)    │
                       └───────────────────────────────────│───────────────────────────────────────────────┘
                                                           ▼
                                       DeepX DX-M1 NPU (DXRT)  ·  or the CPU fallback (ONNX Runtime)
```

| Layer | Implementation |
|---|---|
| Web | cpp-httplib thread pool (chunked MJPEG previews), Werkzeug-style routing and `url_for`, server-side sessions in SQLite, HttpOnly + SameSite cookies, CSRF tokens, scrypt / pbkdf2 password hashes |
| Templates | Built-in Jinja2-compatible engine (inheritance, macros, filters, autoescape) over `frontend/templates`, Bootstrap 5 design system |
| Database | SQLite (WAL, one connection per thread), `instance/smarthall.db` |
| Video | `vision::RtspCapture`: GStreamer `rtspsrc` → Intel **VA-API** GPU decoding (`vah264dec` / `vah265dec` + `vapostproc` scaling) → newest frame only. CPU decoding and FFmpeg are the fallbacks. Files, webcams and HTTP sources use `uridecodebin` / `v4l2src` |
| Faces | `vision::NpuFaceEngine`: **SCRFD-10G** (640×640) detection + **ArcFace w600k_r50** (InsightFace buffalo_l, INT8) recognition on the DX-M1 NPU. `vision::OnnxFaceEngine` runs the same models on the CPU where there is no NPU |
| Tracking | ByteTrack per camera. Identities live on face tracks, so ArcFace runs only for new tracks or tracks due for a re-check |
| Messaging | `services/messaging`: password reset codes by SMTP e-mail (through `curl`, the login is passed in a temporary 0600 netrc file, never on the command line) or an HTTP SMS gateway |

## Face recognition pipeline (per camera)

1. **Capture.** One RTSP connection per camera stream, shared by every camera entry that reads it, because cameras allow only a few viewers. Decoding runs on the iGPU. Streams wider than the chosen width are scaled on the GPU, so the CPU only converts the picture. The receiver keeps only the newest frame, so recognition never falls behind.
2. **Detect.** SCRFD on the NPU (≈15 ms per frame including its CPU tail), down to score 0.3 so that turned or blurred faces keep their track.
3. **Track.** ByteTrack (Kalman filter + Hungarian matching, two-stage association with the weak detections). A face that is hidden for up to `TRACK_LOST_S` gets its old track, and its name, back.
4. **Recognise.** ArcFace runs on the NPU only for tracks that need it: new tracks first, then tracks due for their re-check (`TRACK_REVERIFY_S`). All faces of a frame are submitted together and run in parallel on the NPU cores (≈12 ms per batch). With a face in every frame of 12 cameras, 120 frames/s needed only 22 ArcFace runs/s. In classroom deployments, tracking cut ArcFace calls about 15×.
5. **Identify.** The track's embeddings are aggregated. A name is given when the aggregate passes the threshold **and** beats the second-best resident by a margin (0.08, or 0.15 for small far-away faces), after two views or one very clear one. One resident is never on two faces of the same camera. A track that was hidden, or that suddenly looks like someone else twice in a row, is checked again before it counts.
6. **Confirm & record.** A resident must be seen in 2 frames within 4 s. The gate then saves the movement at once, and a dining camera records the visit for the current meal. Restarts and second cameras never create duplicates.

## Face models

| File | Model | Notes |
|---|---|---|
| `models/scrfd-10g_640x640.dxnn` | SCRFD-10G face detector | DeepX model zoo |
| `models/arcface_w600k_r50_112x112.dxnn` | InsightFace buffalo_l `w600k_r50` | compiled with **DX-COM 2.4.0** (see [models/README.md](../models/README.md)) |

DX-COM 2.3.0 mis-compiles this network. The residual `Add` layers lose a little of the signal in every block, and after 24 blocks every face gets nearly the same embedding. The model used here was compiled with DX-COM 2.4.0.

Measured with the C++ engine on 133 enrolled students and 1,907 photos:

| Metric | Result |
|---|---|
| Correct student first | 99.9 % |
| Non-enrolled people accepted (threshold 0.45) | 0.0 % |
| Time per face on the NPU | 11.1 ms |
| INT8 vs FP32 cosine | 0.990 |

The default threshold for this model is **0.42**: non-enrolled people stay under 1 % while blurred CCTV faces are still accepted. `SIM_THRESHOLD` overrides it.

Each resident's face template (mean embedding of up to 10 photos) is cached next to the photos as `embedding.npy` + `embedding.sig`. The signature covers the photos **and the recognition model**, so every template is rebuilt automatically after a model change, in the background at server start (`WARM_FACES_ON_START`). 15 residents take about 5 s on the NPU.

## Project layout

```
backend/
  CMakeLists.txt               build (options SMARTHALL_WITH_DXRT / SMARTHALL_WITH_ONNXRUNTIME)
  src/
    main.cpp                   server + CLI commands (serve, import-legacy, warm-faces, reset-password)
    vision/                    hardware layer, no web code:
      face_backend.*             FaceEngine interface + engine selection (NPU → CPU)
      npu/                       DeepX NPU engine (DXRT): SCRFD + ArcFace .dxnn, dx_app pre/post-processing
      cpu/                       ONNX Runtime engine (fallback)
      rtsp_capture.*             RTSP capture: VA-API GPU decoding, shared captures, link-scaled timeouts
      byte_tracker.*             ByteTrack (Kalman filter + Hungarian assignment)
      face_align.*               ArcFace 5-point alignment
    app/  http/  view/         request pipeline, routing, sessions/CSRF, Jinja-compatible templates
    core/  db/  models/        configuration, date/time + string helpers, SQLite, tables + schema
    security/                  password hashing
    services/                  meals, billing, movement, students, accounts, messaging, notify, attachments,
                               images, face (templates, gallery), camera (sessions, recognition), ai, permissions,
                               pipelines (gate/dining, supervisor)
    routes/                    one file per area
    cli/                       import-legacy, warm-faces, reset-password
  tests/                       black-box tests (pytest) + cpp/ unit tests
  third_party/                 cpp-httplib, nlohmann/json, stb, SQLite, dx_app processors
                               (DEEPX licence: not included, see backend/third_party/dxapp/VENDORED.md)
frontend/
  templates/                   pages (Jinja syntax)
  static/                      CSS / JS design system, Techture logo and icons
docker/                        Dockerfile, entrypoint, prepare_vendor.sh (host DXRT → image)
docker-compose.yml, .env.example
models/                        NPU models (.dxnn, not in the repository) + provenance
deploy/                        systemd unit, nginx site (bare-metal installs)
scripts/                       build.sh, bootstrap_deps.sh, fetch_models.sh
legacy/                        the original Python implementation and the C++-vs-Python parity tool (reference only)
docs/                          these guides, demo videos and screenshots
instance/ data/                runtime data (volumes, not in the image or the repository)
```
