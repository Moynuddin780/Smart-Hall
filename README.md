<p align="center">
  <img src="docs/media/banner.svg" alt="Smart Hall — Residential Hall Management System" width="100%">
</p>

<p align="center">
<b>Hall security, meal security and student management for any university residential hall.</b><br>
Face recognition at the gate, the meal counter and the dining area runs on the <b>DEEPX DX-M1 NPU</b>. Meal planning, the kitchen board, complaints, notices and monthly bills are part of the same <b>C++20 server</b>, which runs in one Docker container.
</p>

<p align="center">
  <img alt="C++ 20" src="https://img.shields.io/badge/C%2B%2B-20-00599C?style=flat-square&logo=cplusplus&logoColor=white">
  <img alt="SQLite WAL" src="https://img.shields.io/badge/SQLite-WAL-003B57?style=flat-square&logo=sqlite&logoColor=white">
  <img alt="Docker ready" src="https://img.shields.io/badge/Docker-ready-2496ED?style=flat-square&logo=docker&logoColor=white">
  <img alt="NPU DEEPX DX-M1" src="https://img.shields.io/badge/NPU-DEEPX%20DX--M1-1d1d22?style=flat-square&labelColor=f2b705">
  <img alt="first-match accuracy 99.9%" src="https://img.shields.io/badge/first--match%20accuracy-99.9%25-2EA44F?style=flat-square">
  <img alt="non-enrolled accepted 0.0%" src="https://img.shields.io/badge/non--enrolled%20accepted-0.0%25-2EA44F?style=flat-square">
</p>

<p align="center">
  <a href="#-see-it-in-action"><b>Demo videos</b></a> ·
  <a href="#-highlights">Highlights</a> ·
  <a href="#-screenshots">Screenshots</a> ·
  <a href="#-modules">Modules</a> ·
  <a href="#-architecture">Architecture</a> ·
  <a href="#-quick-start">Quick start</a> ·
  <a href="#-documentation">Documentation</a>
</p>

---

## 🎬 See it in action

<p align="center">
  <a href="docs/media/videos/gate-entry-exit.mp4"><img src="docs/media/previews/gate-entry-exit.gif" alt="Gate entry and exit cameras recognise a resident and save the movement" width="100%"></a><br>
  <sub><b>Smart Gate.</b> The entry and exit cameras recognise the resident, show the ID and the match score, and save the IN / OUT movement at once. Unknown faces stay <i>Unknown</i>.<br>
  <a href="docs/media/videos/gate-entry-exit.mp4">▶ Full video (31 s)</a></sub>
</p>

<table>
  <tr>
    <td width="50%" align="center">
      <a href="docs/media/videos/meal-counter.mp4"><img src="docs/media/previews/meal-counter.gif" alt="Meal counter screen shows the nearest resident with MEAL ON"></a><br>
      <sub><b>Meal counter screen.</b> The counter camera picks the nearest face and shows the photo, the details and a large <b>MEAL ON / MEAL OFF</b> on the big monitor.<br><a href="docs/media/videos/meal-counter.mp4">▶ Full video (14 s)</a></sub>
    </td>
    <td width="50%" align="center">
      <a href="docs/media/videos/dining-live.mp4"><img src="docs/media/previews/dining-live.gif" alt="Dining live view boxes every face with name, meal ID and ON / OFF"></a><br>
      <sub><b>Dining live.</b> Every face in the dining area gets a box with <i>name · meal ID · ON / OFF</i>, so someone eating without a meal stands out at once.<br><a href="docs/media/videos/dining-live.mp4">▶ Full video (12 s)</a></sub>
    </td>
  </tr>
</table>

<sub>The camera addresses in the gate video are pixelated. The dining demo uses sample portraits.</sub>

## ✨ Highlights

| | |
|---|---|
| 🎯 **99.9 % correct resident first** | Tested on 133 enrolled students and 1,907 photos. At the default threshold, 0.0 % of non-enrolled people were accepted |
| ⚡ **11.1 ms per face on the NPU** | ByteTrack keeps identities on face tracks: across 12 cameras, 120 detections/s needed only 22 ArcFace runs/s |
| 🚪 **Smart Gate** | Entry and exit recognition saves the movement at once, shows who is inside right now and raises late-night alerts |
| 🍽 **Meal security** | Residents plan meals until the 2:00 AM lock. The kitchen cooks the final count and the counter screen serves by face or Meal ID. A visit without a meal is flagged |
| 💳 **Meal rate and bills** | Bazar costs become meal rates and every resident's day-by-day monthly bill, with payments and dues |
| 📱 **Residents on their phones** | Meals ON / OFF, bill, complaints with photos, notices. Sign-up is open only to residents the hall office has added, and a forgotten password is reset with a 6-digit code |
| 🎥 **Cameras and AI anywhere** | Any RTSP camera at the gate, the counter, the dining area or any other place. Upload your own `.dxnn` / `.onnx` models per camera |
| 📦 **One C++20 process** | Web server, SQLite, vision pipeline and templates run in one container with a health endpoint. Black-box tests drive the real server |

## 🖼 Screenshots

<table>
  <tr>
    <td width="50%"><img src="docs/media/screenshots/01-login.jpg" alt="Login page"><br><sub><b>Sign in</b>: one login for the hall office, staff and residents</sub></td>
    <td width="50%"><img src="docs/media/screenshots/02-gate-recognition.jpg" alt="Gate recognition"><br><sub><b>Smart Gate</b>: entry and exit cameras with live recognition and the movement list</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/media/screenshots/03-whos-inside.jpg" alt="Who's inside"><br><sub><b>Who's inside</b>: everyone in the hall right now, by hall, room and department</sub></td>
    <td width="50%"><img src="docs/media/screenshots/04-meal-counter.jpg" alt="Meal counter screen"><br><sub><b>Counter screen</b>: the nearest resident, with MEAL ON / OFF</sub></td>
  </tr>
  <tr>
    <td width="50%"><img src="docs/media/screenshots/05-dining-live.jpg" alt="Dining live view"><br><sub><b>Dining live</b>: every face with its meal status, and who came with the meal OFF</sub></td>
    <td width="50%"><img src="docs/media/screenshots/06-camera-wall.jpg" alt="Camera wall"><br><sub><b>Camera wall</b>: every camera of a hall on one page, with live recognitions</sub></td>
  </tr>
</table>

<p align="center"><b>On the resident's phone</b></p>

<table>
  <tr>
    <td width="25%" align="center"><img src="docs/media/screenshots/07-student-home.jpg" alt="Resident home"><br><sub><b>Home</b>: next deadline, Meal ID, bill, today's meals</sub></td>
    <td width="25%" align="center"><img src="docs/media/screenshots/08-complaints.jpg" alt="Complaints"><br><sub><b>Complaints</b>: tick the problem, add a photo</sub></td>
    <td width="25%" align="center"><img src="docs/media/screenshots/09-sign-up.jpg" alt="Sign up"><br><sub><b>Sign up</b>: must match the hall's record</sub></td>
    <td width="25%" align="center"><img src="docs/media/screenshots/10-otp-reset.jpg" alt="Password reset"><br><sub><b>Forgot password</b>: 6-digit code by e-mail or SMS</sub></td>
  </tr>
</table>

## 🧩 Modules

| Module | What it does |
|---|---|
| **Smart Gate** | Face-recognition entry and exit cameras, manual IN / OUT, who's inside, movement logs, CSV export, late-night alerts |
| **Meal planner** | Residents turn breakfast, lunch and dinner ON or OFF until the 2:00 AM lock, plan 7 days ahead, or use *Going home?* for up to 30 days |
| **Meal counter & counter screens** | Each counter has a camera and a big monitor. The nearest resident appears with photo and MEAL ON / OFF, and *Serve* records the meal. Manual search by Meal ID with a touch keyboard |
| **Dining live & dining watch** | Dining-area cameras box every face as *name · meal ID · ON / OFF* and list who ate with the meal OFF, with the camera's picture |
| **Kitchen board & food routine** | Cooks see today's and tomorrow's meal counts, live served counts and the weekly menu, and post a special menu |
| **Meal rate & bills** | Bazar costs become meal rates and monthly bills automatically, with payments (cash, bKash, Nagad …) and dues |
| **Teachers** | Resident teachers have their own login, Meal ID (`MT101`, `FT101` …), meal planner, bill and complaints |
| **Complaints** | 18 categories (Electrical, Plumbing, Internet, Lift …) with photos. Each category goes straight to the person who fixes it, and the resident is told when it is solved |
| **Sign-up & password reset** | Only residents the hall office has added can create an account. A forgotten password is reset with a 6-digit code sent by e-mail or SMS |
| **Notice board** | Super admin, hall admins, provost and registrar post programmes and announcements with a PDF or an image |
| **Cameras & AI models** | Add cameras anywhere (gate, counter, dining, any other place). Upload `.dxnn` (NPU) or `.onnx` (CPU) models, assign them per camera and review the AI events |
| **Permissions & activity log** | None / View / Edit per feature for every user level, custom levels and per-person exceptions. Every change and sign-in is logged for 180 days |

## 🏗 Architecture

```mermaid
flowchart LR
  CAM["IP cameras<br/>gate · counter · dining<br/>RTSP · VA-API decode"] --> PIPE["SCRFD → ByteTrack → ArcFace<br/>DEEPX DX-M1 NPU<br/>2-frame confirm"]
  PIPE --> GATE["Smart Gate<br/>IN / OUT · alerts"]
  PIPE --> MEAL["Counter screens<br/>dining visits"]
  GATE --> DB[("SQLite<br/>WAL")]
  MEAL --> DB
  DB --> WEB["Web app<br/>hall office · kitchen<br/>counter · residents"]
  WEB -. "OTP codes" .-> MSG["E-mail / SMS"]
```

One C++20 process holds the web server, the templates, the database and every camera pipeline. A single face engine is shared by all cameras, on the NPU or on the CPU (ONNX Runtime) when there is no NPU. Read [docs/architecture.md](docs/architecture.md) for the full pipeline.

## 🧰 Tech stack

| Layer | Technology |
|---|---|
| **Server** | C++20 · cpp-httplib · built-in Jinja-compatible template engine · SQLite (WAL) · server-side sessions, CSRF tokens, scrypt / pbkdf2 password hashes |
| **Vision** | SCRFD-10G + ArcFace w600k_r50 (INT8) on the DX-M1 NPU through DXRT · ONNX Runtime CPU fallback · ByteTrack · GStreamer with VA-API GPU decoding |
| **Frontend** | Server-rendered templates with a Bootstrap 5 based design system, mobile first for residents |
| **Messaging** | 6-digit reset codes by SMTP e-mail (any provider) or any HTTP SMS gateway |
| **Deployment** | Docker + Compose (host IPC / PID namespaces for DXRT) · systemd + nginx for bare metal · `/healthz` endpoint |
| **Quality** | C++ unit tests (tracker, assignment, alignment) · pytest black-box suite that starts the real server: roles, meal deadlines, billing maths, CSRF, camera pipeline, concurrency stress |

## 🚀 Quick start

```bash
git clone https://github.com/Moynuddin780/Smart-Hall.git && cd Smart-Hall
cp .env.example .env          # set SMARTHALL_UID/GID, RENDER_GID, TZ (and SMTP / SMS for reset codes)
docker/prepare_vendor.sh      # copies the host's DXRT runtime into the image build
# put the two .dxnn face models in models/ (see models/README.md)
docker compose up -d --build
curl -s localhost:5000/healthz
```

Open `http://<server>:5000`, sign in as the super admin and **change every default password**. Read [docs/deployment.md](docs/deployment.md) for the host prerequisites, bare-metal installs and building without an NPU.

## 📚 Documentation

| Guide | Contents |
|---|---|
| [Architecture](docs/architecture.md) | Process layout, the face recognition pipeline, face models, project layout |
| [Deployment](docs/deployment.md) | Docker in production, update and backup, bare metal (systemd + nginx), building from source |
| [Configuration](docs/configuration.md) | Every environment variable, e-mail / SMS reset codes, user levels and accounts |
| [Cameras & AI](docs/cameras-and-ai.md) | Adding cameras, sizing, camera purposes, the AI model library, permissions |
| [User guide](docs/user-guide.md) | Meal workflow, meal rate and bills, counter screens, complaints, teachers, sign-up and password reset |
| [Operations](docs/operations.md) | Health check, logs, troubleshooting, tests |

## 📁 Repository layout

```
backend/      C++20 server: web, templates engine, database, vision (NPU / CPU), routes, tests
frontend/     page templates (Jinja syntax) and the CSS / JS design system
docker/       Dockerfile, entrypoint, prepare_vendor.sh (host DXRT → image)
deploy/       systemd unit and nginx site for bare-metal installs
scripts/      build.sh, bootstrap_deps.sh, fetch_models.sh
models/       where the .dxnn face models go (not in the repository)
docs/         guides, demo videos, screenshots
legacy/       the original Python implementation, kept for reference
```

---

## 👤 Author

**Moynuddin Al Masum**, AI Engineer (Computer Vision) at SmartData Technologies. Smart Hall is a product of **[Techture](https://www.techture24.com/)**.

[![Portfolio](https://img.shields.io/badge/Portfolio-moynuddin780.github.io-0F6B54?style=flat-square)](https://moynuddin780.github.io)
[![LinkedIn](https://img.shields.io/badge/LinkedIn-Moynuddin%20Al%20Masum-0A66C2?style=flat-square&logo=linkedin&logoColor=white)](https://www.linkedin.com/in/moynuddin-al-masum-683102375)
[![GitHub](https://img.shields.io/badge/GitHub-Moynuddin780-181717?style=flat-square&logo=github&logoColor=white)](https://github.com/Moynuddin780)

## 📄 Licence and third-party notice

No open-source licence is granted yet. **All rights reserved.** Please get in touch before reusing the code.

The DEEPX runtime (DXRT), the DEEPX `dx_app` sample sources and the compiled `.dxnn` models are **not** part of this repository and remain subject to DEEPX's and the model authors' own terms.
