<p align="center">
  <img src="docs/media/banner.svg" alt="BUP Smart Hall — hall management platform" width="100%">
</p>

<p align="center">
<b>Hall management for the residential halls of Bangladesh University of Professionals.</b><br>
Face-recognition gate and dining cameras on the <b>DEEPX DX-M1 NPU</b>, meal planning, kitchen board, complaints, notices and automatic monthly bills — one C++20 server in one Docker container.
</p>

<p align="center">
  <img alt="C++ 20" src="https://img.shields.io/badge/C%2B%2B-20-00599C?style=flat-square&logo=cplusplus&logoColor=white">
  <img alt="SQLite WAL" src="https://img.shields.io/badge/SQLite-WAL-003B57?style=flat-square&logo=sqlite&logoColor=white">
  <img alt="Docker ready" src="https://img.shields.io/badge/Docker-ready-2496ED?style=flat-square&logo=docker&logoColor=white">
  <img alt="NPU DEEPX DX-M1" src="https://img.shields.io/badge/NPU-DEEPX%20DX--M1-0A7E6C?style=flat-square">
  <img alt="first-match accuracy 99.9%" src="https://img.shields.io/badge/first--match%20accuracy-99.9%25-2EA44F?style=flat-square">
  <img alt="non-enrolled accepted 0.0%" src="https://img.shields.io/badge/non--enrolled%20accepted-0.0%25-2EA44F?style=flat-square">
</p>

<p align="center">
  <img src="docs/media/demo.gif" alt="Smart Gate: the entry camera recognises a student and saves the movement" width="760">
</p>

<p align="center">
  <a href="docs/media/demo.mp4"><b>▶ Full demo video</b></a> &nbsp;·&nbsp; <a href="#screenshots">Screenshots</a> &nbsp;·&nbsp; <a href="#modules">Modules</a> &nbsp;·&nbsp; <a href="#architecture">Architecture</a> &nbsp;·&nbsp; <a href="#documentation">Documentation</a>
</p>

---

## ✨ Highlights

| Highlight | Details |
|---|---|
| 🎯 **99.9 % correct student first** | 133 enrolled students, 1,907 photos — and 0.0 % of non-enrolled people accepted at the default threshold |
| ⚡ **11.1 ms per face on the NPU** | ByteTrack keeps identities on face tracks, so 120 detections/s over 12 cameras needed only 22 ArcFace runs/s |
| 🚪 **Smart Gate** | entry / exit recognition saves the movement instantly, shows who is inside and raises late-night alerts |
| 🍽 **Dining and the meal workflow** | students plan meals until the 2:00 AM lock, the kitchen sees the final count, the counter serves by Meal ID with live counts, and a visit without a meal is flagged |
| 💳 **Meal rate and bills** | bazar costs become meal rates and every student's day-by-day monthly bill, with payments and dues |
| 📦 **One C++20 process** | web server, SQLite, vision pipeline and templates in a single container with a health endpoint — plus black-box tests that drive the real server |

<a id="screenshots"></a>

## 🖼 Screenshots

<table>
  <tr>
    <td width="50%"><img src="docs/media/screenshots/01-dashboard.jpg" alt="Smart Hall dashboard"><br><sub><b>Dashboard</b> — residents, who is inside, entries today, complaints, meal rate, bills and today's meals (the alert list is blurred)</sub></td>
    <td width="50%"><img src="docs/media/screenshots/02-gate-recognition.jpg" alt="Gate camera recognising a student"><br><sub><b>Smart Gate</b> — the entry camera recognises the student (ID and match score) and saves the movement</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/media/screenshots/03-gate-control.jpg" alt="Gate control page"><br><sub><b>Gate control</b> — entry and exit panels with live recognition and manual IN / OUT</sub></td>
  </tr>
</table>

<sub>Frames from the demo video (<a href="docs/media/demo.mp4">docs/media/demo.mp4</a> — camera addresses are blurred).</sub>

<a id="modules"></a>

## 🧩 Modules

| Module | What it does |
|---|---|
| **Smart Gate** | Face-recognition entry/exit cameras (RTSP / webcam), manual IN/OUT, who's inside, movement logs, CSV export, late-night alerts |
| **Dining** | Meal counts, attendance report (served / absent / extra), dining-hall face-recognition cameras, notices |
| **Student portal** | Students — and the teachers who live in the hall — turn their own breakfast / lunch / dinner ON or OFF, upload a profile picture and edit their details |
| **Teachers** | 4–8 teachers per hall live with the students: own login, Meal ID (`MT101`, `FT101` …), meal planner, bill, complaints; the meal counter and the kitchen show their meals apart |
| **Meal counter** | Distributors type a Meal ID, see the student's photo and today's status, and mark the meal served with live counts; a separate list shows which teachers have their meals ON / OFF |
| **Counter screens** | Each of the two meal counters has a camera and a big monitor: the nearest student appears with photo, details and a huge MEAL ON / MEAL OFF; tap Serve; touch keyboard for a manual search. The dining live view boxes every face as *name · meal ID · ON / OFF* |
| **Kitchen board** | Cooks see how many meals to cook today and tomorrow, today's menu with the meal times, live served counts, and post the daily menu |
| **Food routine** | The weekly menu (Saturday–Friday × breakfast / lunch / dinner) on every dashboard; hall admins edit each hall's routine |
| **Complaints** | Students and teachers tick every problem they have (18 categories: Electrical, Plumbing, Internet, Lift …), write details and add photos; each category goes straight to the person who solves it (electrician, plumber …), who ticks it solved — the resident is notified. Hall admin and provost see every category, solved or not |
| **Notice board** | Super Admin, Hall Admins, Provost and Registrar post programs and announcements (date, venue, PDF/image) |
| **Meal rate & bills** | Hall admins enter bazar costs; meal rates and every student's day-by-day monthly bill are calculated automatically, with payments and dues |
| **Camera setup** | The super admin adds cameras anywhere in either hall — gate entry / exit (several gates allowed), dining, or any other place (reading room, corridor …) — and chooses face recognition and AI models per camera |
| **AI model library** | Upload trained models (`.dxnn` for the NPU, `.onnx` for the CPU), test them on a picture, then assign them to cameras with a confidence, interval, classes to watch and an optional hall alert |
| **Camera wall & AI events** | Every camera of a hall on one page with live counts; what the models detect is saved with a snapshot, reviewed and exported |
| **Staff by hall** | Admins, provost, cooks, meal servers and support staff (electrician, plumber, cleaner …) belong to the Male or the Female hall; each has a designation and the complaint categories they solve |
| **Permissions** | None / View / Edit per feature for every user level, custom user levels (e.g. Security Guard, Accountant) and per-person exceptions |
| **Activity log** | Every change made through the website, every sign-in and failed sign-in, kept for 180 days |

Cameras of the old fixed slots (gate entry, gate exit, dining 1–4) become ordinary cameras with a purpose and a location on the first start of this version; nothing has to be set up again.

<a id="architecture"></a>

## 🏗 Architecture at a glance

```mermaid
flowchart LR
  CAM["gate and dining cameras<br/>RTSP · VA-API decode"] --> PIPE["SCRFD → ByteTrack → ArcFace<br/>on the NPU · 2-frame confirm"]
  PIPE --> GATE["Smart Gate<br/>IN / OUT · alerts"]
  PIPE --> DINE["dining visits<br/>came to eat / without a meal"]
  GATE --> DB[("SQLite")]
  DINE --> DB
  DB --> WEB["web UI<br/>student · admin · kitchen · counter"]
```

## 🧰 Tech stack

| Layer | Technology |
|---|---|
| **Server** | C++20 · cpp-httplib · built-in Jinja-compatible template engine · SQLite (WAL) · server-side sessions, CSRF tokens, scrypt / pbkdf2 password hashes |
| **Vision** | SCRFD-10G + ArcFace w600k_r50 (INT8) on the DX-M1 NPU through DXRT · ONNX Runtime CPU fallback · ByteTrack · GStreamer with VA-API GPU decoding |
| **Frontend** | Bootstrap 5 based design system over server-rendered templates |
| **Deployment** | Docker + Compose (host IPC / PID namespaces for DXRT) · systemd + nginx for bare metal · `/healthz` endpoint |
| **Quality** | C++ unit tests (tracker, assignment, alignment) · pytest black-box suite that starts the real server — roles, meal deadlines, billing maths, CSRF, camera pipeline, concurrency stress |

<a id="documentation"></a>

## 📚 Documentation

## Architecture

```
                       ┌────────────────────────── smarthall (one C++20 process) ──────────────────────────┐
 browser ── HTTP ─────►│ cpp-httplib · routing · sessions/CSRF · Jinja-compatible templates · SQLite (WAL) │
                       │                                                                                   │
 IP cameras ── RTSP ──►│ vision::RtspCapture ─► camera session (one per slot) ─► gate / dining handlers ─► DB│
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
| Web | cpp-httplib thread pool (chunked MJPEG previews), Werkzeug-style routing and `url_for`, server-side sessions in SQLite, HttpOnly + SameSite cookies, CSRF tokens, scrypt/pbkdf2 password hashes |
| Templates | built-in Jinja2-compatible engine (inheritance, macros, filters, autoescape) over `frontend/templates`, Bootstrap 5 design system |
| Database | SQLite (WAL, one connection per thread), `instance/smarthall.db` |
| Video | `vision::RtspCapture`: GStreamer `rtspsrc` → Intel **VA-API** GPU decoding (`vah264dec` / `vah265dec` + `vapostproc` scaling) → newest frame only; CPU decoding and FFmpeg as fallbacks. Files, webcams and HTTP sources use `uridecodebin` / `v4l2src` |
| Faces | `vision::NpuFaceEngine`: **SCRFD-10G** (640×640) detection + **ArcFace w600k_r50** (InsightFace buffalo_l, INT8) recognition on the DX-M1 NPU; `vision::OnnxFaceEngine` runs the same models on the CPU where no NPU exists |
| Tracking | ByteTrack per camera — identities live on face tracks, ArcFace runs only for new or due tracks |

### Face recognition pipeline (per camera)

1. **Capture** — one RTSP connection per camera stream, shared by every slot that reads it (cameras allow only a
   few viewers). Decoding runs on the iGPU; streams wider than the slot's width are scaled on the GPU, so the
   CPU only converts the picture. The receiver keeps only the newest frame, so recognition never lags behind.
2. **Detect** — SCRFD on the NPU (≈15 ms per frame including its CPU tail), down to score 0.3 so turned or blurred
   faces keep their track.
3. **Track** — ByteTrack (Kalman + Hungarian matching, two-stage association with the weak detections). A face
   that is hidden for up to `TRACK_LOST_S` gets its old track — and its name — back.
4. **Recognise** — ArcFace on the NPU only for tracks that need it: new tracks first, then tracks due for their
   re-check (`TRACK_REVERIFY_S`). All faces of a frame are submitted together and run in parallel on the
   NPU cores (≈12 ms per batch). With a face in every frame of 12 cameras, 120 frames/s needed only 22 ArcFace runs/s;
   in the BUP Attendance classrooms tracking cut ArcFace calls about 15×.
5. **Identify** — the track's embeddings are aggregated; a name is given when the aggregate passes the
   threshold **and** beats the second-best student by a margin (0.08, or 0.15 for small far-away faces), after
   two views (or one very clear one). One student is never on two faces of the same camera. A track that was
   hidden, or that suddenly looks like someone else twice in a row, is checked again before it counts.
6. **Confirm & record** — a student must be seen in 2 frames within 4 s; the gate then saves the movement at once,
   a dining camera records the visit for the current meal. Restarts and second cameras never create duplicates.

### Face models

| File | Model | Notes |
|---|---|---|
| `models/scrfd-10g_640x640.dxnn` | SCRFD-10G face detector | DeepX model zoo |
| `models/arcface_w600k_r50_112x112.dxnn` | InsightFace buffalo_l `w600k_r50` | compiled with **DX-COM 2.4.0** (see `models/README.md`) |

DX-COM 2.3.0 mis-compiles this network (the residual `Add` layers lose a little of the signal in every block and,
after 24 blocks, every face gets nearly the same embedding). The model here was compiled with DX-COM 2.4.0.
Measured with the C++ engine on 133 enrolled students / 1907 photos: correct student first 99.9 %,
non-enrolled people accepted 0.0 % at 0.45, 11.1 ms per face on the NPU, INT8-vs-FP32 cosine 0.990. The default
threshold for this model is **0.42** (non-enrolled people stay under 1 % while blurred CCTV faces are still
accepted); `SIM_THRESHOLD` overrides it.

Each student's face template (mean embedding of up to 10 photos) is cached next to the photos as
`embedding.npy` + `embedding.sig`. The signature covers the photos **and the recognition model**: after a model
change every template is rebuilt automatically — in the background at server start (`WARM_FACES_ON_START`).
15 students take about 5 s on the NPU.

---

## Deployment (Docker — production)

**Host prerequisites**

* DeepX DX-M1 driver and the `dxrtd` service (`dxrt-cli -s` lists the device; `systemctl status dxrt`)
* DXRT installed in `/usr/local` (the image takes the host's exact DXRT build — see `docker/prepare_vendor.sh`)
* Docker Engine + Compose v2
* Intel iGPU with `/dev/dri/renderD128` (optional: GPU video decoding; CPU decoding otherwise)

**Install**

```bash
cp .env.example .env                      # set SMARTHALL_UID/GID (id -u / id -g), RENDER_GID (getent group render)
docker/prepare_vendor.sh                  # copies the host's DXRT into docker/vendor (again after a DXRT upgrade)
ls models/                                # scrfd-10g_640x640.dxnn + arcface_w600k_r50_112x112.dxnn
docker compose up -d --build
docker compose logs -f                    # banner shows "Face engine : DeepX DX-M1 NPU (cores all)"
curl -s localhost:5000/healthz            # {"status":"ok", "face_engine": {...}, "cameras": {...}}
```

Open `http://<server>:5000`, sign in as the Super Admin and **change every default password** (see Accounts).

**Why the container runs with host namespaces** (`docker-compose.yml`):

| Setting | Reason |
|---|---|
| `network_mode: host` | cameras are reached directly; dxrtd's abstract IPC socket only exists in the host network namespace |
| `pid: host` | libdxrt checks that a process named `dxrtd` is running before every inference engine |
| `ipc: host` | DXRT ≤ 3.3 talks to dxrtd over SysV message queues + `/dev/shm`; in a private IPC namespace the engine waits forever |
| `devices: /dev/dxrt0, /dev/dri` | the NPU and the iGPU |
| `ulimits.nofile: 65536` | GStreamer + VA-API + DXRT hold dozens of file descriptors per camera |
| `ulimits.core: 0`, log rotation | no multi-GB core dumps or logs on a small system disk |

Data lives in volumes: `./instance` (SQLite database), `./data` (photos, face templates, avatars,
attachments, exports), `./models` (read-only). The image itself is stateless — rebuild and recreate freely.

**Update**

```bash
docker compose build                      # build first: the running server keeps serving
docker compose up -d                      # recreate (≈ 5 s downtime; cameras resume by themselves)
```

**Backup** (while running)

```bash
sqlite3 instance/smarthall.db ".backup backups/smarthall-$(date +%F).db"
tar czf backups/data-$(date +%F).tgz data/
```

**Several apps on one NPU** — the server shares the DX-M1 with other DXRT applications (e.g. BUP Attendance).
With `NPU_BOUND=auto` it uses all three cores; if dxrtd refuses that binding (another process already holds three
distinct core bindings) it opens one engine per free core and spreads the work itself.

### Bare metal (systemd)

```bash
scripts/build.sh                          # system packages are used when present (see "Building")
sudo cp deploy/smarthall.service /etc/systemd/system/ && sudo systemctl enable --now smarthall
```

Put nginx in front with `deploy/nginx.conf` (static files, unbuffered camera previews, 32 MB uploads) and set
`SECURE_COOKIES=1` behind HTTPS.

---

## Building

```bash
# DeepX host (Ubuntu 24.04): system packages + DXRT in /usr/local
sudo apt install build-essential cmake ninja-build pkg-config libssl-dev libopencv-dev \
                 libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev \
                 gstreamer1.0-plugins-good gstreamer1.0-plugins-bad gstreamer1.0-libav intel-media-va-driver
scripts/build.sh                          # → backend/build/smarthall, runs the unit tests
```

CMake options: `SMARTHALL_WITH_DXRT` (NPU engine) and `SMARTHALL_WITH_ONNXRUNTIME` (CPU engine), each
`ON | OFF | AUTO` (default `AUTO` = when found). On a PC without the NPU and without root,
`scripts/build.sh` fetches the dependencies into `backend/.deps` and `scripts/fetch_models.sh` downloads the
ONNX models (~280 MB) for the CPU engine.

```bash
backend/build/smarthall                   # web server
backend/build/smarthall warm-faces        # build every student's face template now
backend/build/smarthall import-legacy ../HallGuard_3   # HallGuard JSON + photos → database (safe to re-run)
backend/build/smarthall --version
```

## Configuration

All settings are environment variables (`.env` for Docker and `start.sh`). `.env.example` lists every one with its
default; the important ones:

| Variable | Default | Meaning |
|---|---|---|
| `PORT`, `HOST` | `5000`, `0.0.0.0` | where the server listens |
| `DATABASE_PATH` | `instance/smarthall.db` | SQLite database |
| `SMARTHALL_DATA` | `data/` | faces, avatars, attachments, exports |
| `SECURE_COOKIES` | `0` | `1` behind HTTPS |
| `HTTP_THREADS` | `64` | worker threads (each open camera preview holds one) |
| `FACE_BACKEND` | `auto` | `auto` (NPU when present, else CPU) · `npu` · `cpu` |
| `DET_MODEL_PATH`, `REC_MODEL_PATH` | `models/…dxnn` | NPU models (relative to the project folder or absolute) |
| `NPU_BOUND` | `auto` | NPU core binding: `auto`, `all`, `0`, `1`, `2`, `01`, `12`, `02` |
| `SIM_THRESHOLD` | model default (0.42) | face similarity threshold |
| `CAMERA_MAX_FPS` | `10` | recognition passes per second and camera |
| `CAMERA_MAX_WIDTH_GATE` / `_DINING` | `1280` / `1920` | "Auto" resolution: wider streams are scaled down (on the GPU) |
| `TRACK_LOST_S`, `TRACK_REVERIFY_S` | `2.0`, `1.0` | hidden faces keep their identity this long; recognised faces are re-checked this often |
| `MAX_EMBED_PER_FRAME` | `12` | ArcFace budget per frame and camera |
| `GATE_REARM_SECONDS` | `90` | a student unseen this long at a gate camera counts as a new passage |
| `HW_DECODE` | `auto` | `off` disables VA-API GPU decoding |
| `RTSP_TRANSPORT`, `RTSP_LATENCY_MS` | `tcp`, `200` | RTSP transport and jitter-buffer floor (raised automatically on slow links) |
| `SUBSTREAM_ASPECT` | `auto` | squashed D1 sub-streams (704×576 for a 16:9 scene) are re-stretched: `auto`, `off`, `16:9` |
| `CAMERA_STATS_LOG_S` | `60` | one status line per running camera in the log (fps, faces, tracks, decode); `0` = off |

## Accounts

| Role | Default user | Access |
|---|---|---|
| Super Admin | `superadmin` | Everything, both halls, system settings |
| Hall Admin | `male_admin1` | Their own hall: students, gate, cameras, counter, kitchen, reports, staff, notices |
| Provost | `provost_male` | Read-only, their own hall |
| Registrar | `registrar` | Read-only, all halls |
| Cook | `cook_male` | Kitchen board, food routine, notices |
| Meal Distributor | `serve_male` | Meal counter, counter screens, teachers' meals |
| Support Staff | (created by the hall admin) | “My Tasks”: complaints of the categories they solve in their hall |
| Student | Student ID | Meal planner, meal history, profile, complaints, notices — the initial password is the Student ID and must be changed at first sign-in |
| Teacher | Teacher ID | The same portal as students, with the teacher's designation — the initial password is the Teacher ID |

The staff accounts are created with initial passwords by the first-run seed. **Change every default password before real use** — the server prints a `[security] WARN` while any account still uses one. Accounts imported from HallGuard keep their existing passwords.

## How the meal workflow runs

```
Student plans meals ──(locks 02:00 AM)──► Kitchen count is final ──► Distributor opens the meal
   (ON by default)                         Cook + Hall Admin see it      types Meal ID → photo → Enter
                                                                         counts: ON / served / remaining / extra
```

- **Dining hours:** Breakfast 8:00–10:00, Lunch 1:00–3:00 PM, Dinner 8:00–10:00 PM (changeable in *System Settings*, e.g. for Ramadan).
- **Deadline:** a day's three meals lock at **2:00 AM** that night (changeable in *System Settings*).
- Students plan 7 days ahead, or switch meals OFF for up to 30 days with the *Going home?* form. Hall Admins can override any student's meals.
- **Meal ID:** `M1001…` in the male hall, `F1001…` in the female hall; typing the digits is enough at the counter. Print ID cards from *Meal ID Cards*.
- **The counter** opens 30 minutes before a meal and closes 30 minutes after it. A student is served once per meal; a student whose meal is OFF only as a flagged **Extra**. Distributors can undo their own marks for 15 minutes.
- **Food routine:** each hall has a weekly routine; the Kitchen board can post a one-day special menu.
- *Monthly Statement* shows each student's billable meals against the meals actually taken, with CSV export.

## Meal rate and bills

| Charge to | Use for | Shared by |
|---|---|---|
| Breakfast / Lunch / Dinner | fish, meat, vegetables bought for that meal | the meals of that meal time on that date |
| Whole day | spices or items used all day | every meal of that date |
| Whole month | rice, oil, gas, cook and staff pay | every meal of the month |

- **Meal rate** = that meal's cost ÷ its meals + the day's cost ÷ that day's meals + the month's cost ÷ all meals of the month.
- A student is billed for every meal that was **ON**, plus any Extra they were served. An optional fixed charge per student can be added for a month; payments (cash, bKash, Nagad…) are recorded in *Meal Bills*.
- **Close the month** when all costs are in: costs lock, bills become final and every student gets the bill in the inbox. A closed month can be reopened.

## Cameras: paste the RTSP URL and recognition runs

1. **Camera Config** → paste the camera URL, e.g. `rtsp://admin:PASSWORD@192.168.0.101:554/cam/realmonitor?channel=1&subtype=0`.
2. Choose **Main stream** or **Sub stream**. The sub-stream URL is worked out from the main URL (Hikvision `…/101` → `…/102`,
   Dahua `subtype=0` → `subtype=1`, `/media/video1` → `video2`, `stream0` → `stream1`, `_main` → `_sub`, …); other brands: type it.
3. **Test** shows "Connected — receiving video (HEVC 2560×1440 → 1920×1080 · GPU)" or the exact problem: wrong password (401),
   wrong path (404), port refused, no response. A successful test lists the **resolutions** of the stream; recognition runs at the
   size you pick (**Auto**: ≤ 1280 px gate, ≤ 1920 px dining).
4. **Save all**. *Always on* cameras start within ~10 s, start again when the server restarts and reconnect by themselves after power
   or network cuts.

| Camera | When a student is recognised |
|---|---|
| Gate – Entry / Exit | An IN or OUT log is saved immediately. The same student is logged again only after leaving the camera's view for 90 s. Movements after curfew raise an alert. |
| Dining 1–4 | A **dining visit** is recorded once per student per meal, inside the meal window ± 30 min: meal ON → *Came to eat*; meal OFF or dining suspended → *Came WITHOUT meal* + alert. Dining visits never block the meal counter. |

**Sizing** (measured on a DX-M1 + Intel N97 box, `make bench`): all 12 camera slots recognising at once at the default
10 passes per second each — 120 detections/s at ≈15 ms, every camera keeping its target. With real RTSP cameras the
iGPU decodes; the CPU mostly converts pictures (5 cameras ≈ 1 CPU core). On such a small CPU use each camera's
sub-stream or a 1280-px resolution for the dining cameras when many cameras run. Cameras on congested Wi-Fi links show
fps jitter and grey frames after packet loss: the receiver skips to the next key frame, but the real fix is
Ethernet/PoE or a lower camera bitrate.

**One camera per gate direction.** Gate entry and gate exit must be different cameras: one camera for both would log
every student IN and OUT in turn. The server refuses that configuration ("Gate entry and exit use the same camera").

## Cameras anywhere, AI models and permissions

**Camera setup** (`/cameras/setup`, super admin by default). Each camera has a hall, a purpose and a location:

| Purpose | What a recognised student does |
|---|---|
| Gate — entry / exit | movement log at once, late-night alert after curfew; every gate camera re-arms the cameras of the other direction |
| Meal counter (1, 2 …) | like Dining, and the counter screen of that serving point shows the nearest student |
| Dining area | dining visit for the current meal window (meal ON / came without a meal) |
| Other location | a sighting (“seen in the reading room at 9:12 PM”), shown on the student's page |

Face recognition can be switched off per camera (for a camera that only runs AI models). The URL, stream and resolution are still set on **Camera Config**.

**AI models** (`/ai/models`). Supported outputs: YOLOv5/v7 `[1, N, 5+nc]`, YOLOv8/v11/v12 `[1, 4+nc, N]`, end-to-end `[1, N, 6]` (YOLOv10, YOLO26) and classifiers `[1, nc]`. A `.dxnn` must take the letterboxed RGB picture as UINT8 NHWC and give one float output (no PPU box output); an `.onnx` takes float RGB 0…1 NCHW. Uploads go in 8 MB pieces into `data/models/`; files copied into `models/custom/` can be registered too. Class names are read from an Ultralytics ONNX file, or pasted (any `data.yaml` form). On a camera a model looks every *interval*; a watched class seen in *N checks in a row* becomes an **AI event** (snapshot in `data/events/`, at most once per *cool-down*), optionally a hall alert. Events and sightings older than 90 days are removed.

**Permissions** (`/admin/permissions`, super admin only). 23 features × user level, each None / View / Edit. The defaults are the earlier fixed rules, so an updated server behaves as before until the super admin changes something. Hall-bound levels act on their own hall; the super admin, the registrar and custom levels not tied to a hall act on both. Custom levels are created on the same page and get accounts in **Staff & Users**; a single person can get exceptions. The **Activity log** (`/admin/activity`) is a feature of its own (super admin by default).

## Teachers, complaints that reach the right person, counter screens

**Teachers** (`/teachers/`, hall admins edit, provost and registrar view — feature *Teachers* on the Permissions page). A teacher has
the same resident record as a student (Teacher ID, room, department, face photos for the gate and dining cameras) plus a
designation. Teachers sign in with their Teacher ID, plan their meals, see their bill and send complaints exactly like students.
They are counted for cooking and billing; the curfew alert does not apply to them. The meal server's page lists every teacher
with breakfast / lunch / dinner ON / OFF (and served), and the counter shows a teachers' strip for the running meal.

**Complaints.** Residents tick every problem on `/complaints/mine` — Electrical, Plumbing, Internet, Furniture, Lift, Water Filter,
Food Quality, Dining Service, Washroom, Cleaning, Canteen, Sports Play Ground, Common Room, Indoor Play Ground, TV Room,
Reading Room, Mosque, Civil Work (and Other) — write the details in the box that opens and add up to 4 photos each (shrunk on
the phone before upload). Every ticked problem becomes its own complaint and goes to the people who solve that category in
the hall: **Complaint Routing** (`/complaints/routing`, hall admin) picks them per hall, or the staff form ticks the categories
a support-staff account solves. They get a notification, work from **My Tasks** (`/complaints/tasks`), tick one or many as solved
(with a note and an “after” photo) and the resident is notified. A category nobody solves goes to the hall admins. The hall
office list shows every category with open / solved counts and who solves it, can move a complaint to another category or give
it to one person, and exports to CSV. Residents can reopen a solved complaint within 7 days.

**Counter screens** (`/counter/`). Each hall's dining area has four cameras: **Meal counter 1** and **2** watch the serving
points, the other two (**Dining area**) watch the hall. Open `/counter/<hall>/<n>` on the big monitor of counter *n* (full
screen button). The counter camera recognises everyone in front of it; the **nearest face** (the biggest) is shown with photo,
Student / Teacher ID, room, department and a large **MEAL ON / MEAL OFF / ALREADY SERVED**. When someone clearly closer steps
in, the screen switches to them; tapping a face in the queue or searching with the on-screen keyboard picks someone by hand.
**Serve** records the meal (the camera never marks meals by itself). **Dining live** (`/counter/live`) shows all dining-area
cameras with every recognised face boxed as `name | meal ID  ON` (white) / `OFF` (red), and who is in the dining area now.
On the first start of this version the starter cameras `dining_1` / `dining_2` of each hall become Meal counter 1 / 2.

**Dining watch** (`/counter/watch`, hall admin / provost / registrar). The two **Dining area** cameras (and the counters) recognise
every face in meal time; a student or teacher whose meal is OFF is listed per meal with the camera's picture of them (kept 90 days)
and whether the counter served them as extra. AI models assigned to dining-area cameras (e.g. *eating*, *taking food away*) are
linked to the recognised student whose face is inside the detection box or just above it (a plate carried in the hands): each
student gets their own events (once per cool-down per student and class), listed per meal with snapshots and on the student's
page; detections nobody could be linked to stay ordinary AI events.

## Operations

* **Health:** `GET /healthz` (no login) → `200 {"status":"ok"}` while the database answers, with the face engine and
  every camera's state. Docker's healthcheck uses it.
* **Logs:** `docker compose logs -f`. Every running camera logs one line per minute
  (`[camera male:dining_1] live · HEVC 2560×1440 → 1920×1080 · GPU · recognition 9.8 fps · faces 3 · tracks 3 (2 known) · ArcFace 1.2/s · saved 41`);
  capture events are prefixed `[vision]`.
* **Face templates:** rebuilt automatically when photos or the model change; `smarthall warm-faces` builds them all at once.

## Troubleshooting

| Symptom | Cause / fix |
|---|---|
| Banner: `Face engine : NOT AVAILABLE — DX-M1 NPU device /dev/dxrt0 not found` | driver not loaded, or `/dev/dxrt0` not passed to the container |
| Server hangs at start or the first camera never starts | container without `ipc: host` / `pid: host` (DXRT cannot reach dxrtd) |
| `dxrtd accepted no NPU binding` | another application holds every core binding; set `NPU_BOUND` to a free core |
| Cameras end by themselves after a while, `Too many open files` | raise `nofile` (compose already sets 65536) |
| Camera connects only every few attempts (RTSP 404) | the camera's viewer limit — another app or a second stream reads it; captures are already shared inside the server |
| Low or jumping fps on some cameras | slow Wi-Fi/mesh link (RTT is logged); use Ethernet/PoE or a lower bitrate/sub-stream |
| Everyone shows as "Unknown" after replacing the model | templates rebuild in the background after start (log: `face templates ready`) |
| Gate camera error "Gate entry and exit use the same camera" | give each gate direction its own camera (main and sub stream of one camera count as the same camera) |
| `[security] WARN: … account(s) still use the default password` | change those passwords (Staff / My account) |

## Tests

```bash
ctest --test-dir backend/build                                  # C++ unit tests: tracker, assignment, alignment
cd backend && ../.venv/bin/python -m pytest -q tests            # black-box: starts the real server for every test
```

The black-box tests drive the built binary over HTTP: every role's pages, meal deadlines, the counter, billing maths,
complaints (routing by category, task lists, bulk solve), teachers, the counter screens (nearest face on the NPU),
the notice board, CSRF and sessions, the camera pipeline with real face recognition on the NPU (replayed
photos, and an H.264 video through the real GStreamer pipeline) and a concurrency stress test.

## Project layout

```
backend/
  CMakeLists.txt               build (options SMARTHALL_WITH_DXRT / SMARTHALL_WITH_ONNXRUNTIME)
  src/
    main.cpp                   server + CLI commands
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
    services/                  meals, billing, movement, students, notify, attachments, images,
                               face (templates, gallery), camera (sessions, recognition), pipelines (gate/dining, supervisor)
    routes/                    one file per area
    cli/                       import-legacy, warm-faces
  tests/                       black-box tests (pytest) + cpp/ unit tests
  third_party/                 cpp-httplib, nlohmann/json, stb, SQLite, dx_app processors (DEEPX licence — not included in this repository, see `backend/third_party/dxapp/VENDORED.md`)
frontend/templates, static/    pages (Jinja syntax) and the CSS/JS design system
docker/                        Dockerfile, entrypoint, prepare_vendor.sh (host DXRT → image)
docker-compose.yml, .env.example
models/                        NPU models (.dxnn) + provenance
tools/model_convert/           how the ArcFace model was compiled for the NPU (DX-COM 2.4.0) and evaluated
deploy/                        systemd unit, nginx site (bare-metal installs)
scripts/                       build.sh, bootstrap_deps.sh, fetch_models.sh
legacy/                        the original Python implementation and the C++-vs-Python parity tool (reference only)
instance/ data/                runtime data (volumes, not in the image)
```

---

## 👤 Author

**Moynuddin Al Masum** — AI Engineer (Computer Vision) at SmartData Technologies

[![Portfolio](https://img.shields.io/badge/Portfolio-moynuddin780.github.io-0F6B54?style=flat-square)](https://moynuddin780.github.io)
[![LinkedIn](https://img.shields.io/badge/LinkedIn-Moynuddin%20Al%20Masum-0A66C2?style=flat-square&logo=linkedin&logoColor=white)](https://www.linkedin.com/in/moynuddin-al-masum-683102375)
[![GitHub](https://img.shields.io/badge/GitHub-Moynuddin780-181717?style=flat-square&logo=github&logoColor=white)](https://github.com/Moynuddin780)

## 📄 Licence and third-party notice

No open-source licence is granted yet — **all rights reserved**. Please get in touch before reusing the code.

The DEEPX runtime (DXRT), the DEEPX `dx_app` sample sources and the compiled `.dxnn` models are **not** part of this repository and remain subject to DEEPX's and the model authors' own terms.
