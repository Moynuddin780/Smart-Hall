# Configuration

[← Back to README](../README.md) · [Architecture](architecture.md) · [Deployment](deployment.md) · [Cameras & AI](cameras-and-ai.md) · [User guide](user-guide.md) · [Operations](operations.md)

---

All settings are environment variables (`.env` for Docker and `start.sh`). `.env.example` lists every one with its default.

## Server

| Variable | Default | Meaning |
|---|---|---|
| `PORT`, `HOST` | `5000`, `0.0.0.0` | Where the server listens |
| `TZ` | — | Time zone of the hall (for example `Asia/Dhaka`); meal windows and the 2:00 AM lock follow it |
| `SMARTHALL_UID`, `SMARTHALL_GID` | `1000` | User the container runs as (`id -u`, `id -g`) |
| `RENDER_GID` | — | Group of `/dev/dri/renderD128` (`getent group render`), for GPU decoding |
| `DATABASE_PATH` | `instance/smarthall.db` | SQLite database |
| `SMARTHALL_DATA` | `data/` | Faces, avatars, attachments, exports |
| `SECURE_COOKIES` | `0` | `1` behind HTTPS |
| `HTTP_THREADS` | `64` | Worker threads (each open camera preview holds one) |

## Face recognition

| Variable | Default | Meaning |
|---|---|---|
| `FACE_BACKEND` | `auto` | `auto` (NPU when present, else CPU) · `npu` · `cpu` |
| `DET_MODEL_PATH`, `REC_MODEL_PATH` | `models/…dxnn` | NPU models (relative to the project folder, or absolute) |
| `NPU_BOUND` | `auto` | NPU core binding: `auto`, `all`, `0`, `1`, `2`, `01`, `12`, `02` |
| `SIM_THRESHOLD` | model default (0.42) | Face similarity threshold |
| `TRACK_LOST_S`, `TRACK_REVERIFY_S` | `2.0`, `1.0` | Hidden faces keep their identity this long; recognised faces are re-checked this often |
| `MAX_EMBED_PER_FRAME` | `12` | ArcFace budget per frame and camera (unknown faces first) |
| `GATE_REARM_SECONDS` | `90` | A resident unseen this long at a gate camera counts as a new passage |
| `FACE_DET_SIZE_GATE`, `FACE_DET_SIZE_DINING` | `320`, `640` | CPU engine only: detector input size (the NPU model is fixed at 640×640) |

## Cameras and video

| Variable | Default | Meaning |
|---|---|---|
| `CAMERA_MAX_FPS` | `10` | Recognition passes per second and camera |
| `CAMERA_MAX_WIDTH_GATE` / `_DINING` | `1280` / `1920` | "Auto" resolution: wider streams are scaled down (on the GPU) |
| `HW_DECODE` | `auto` | `off` disables VA-API GPU decoding |
| `RTSP_TRANSPORT`, `RTSP_LATENCY_MS` | `tcp`, `200` | RTSP transport and jitter-buffer floor (raised automatically on slow links) |
| `SUBSTREAM_ASPECT` | `auto` | Squashed D1 sub-streams (704×576 for a 16:9 scene) are re-stretched: `auto`, `off`, `16:9` |
| `LIVE_SMOOTH_MS` | `0` | Playout buffer (ms) for cameras on bursty Wi-Fi links; `0` = off |
| `CAMERA_STATS_LOG_S` | `60` | One status line per running camera in the log (fps, faces, tracks, decode); `0` = off |

## Password reset codes (e-mail / SMS)

The *Forgot password* page sends a 6-digit code that is valid for 10 minutes. Set up at least one channel; without one, the page tells the resident to contact the hall office.

| Variable | Example | Meaning |
|---|---|---|
| `SMTP_URL` | `smtps://smtp.gmail.com:465` | Any SMTP server |
| `SMTP_USER`, `SMTP_PASSWORD` | `hall.office@gmail.com`, `xxxx xxxx xxxx xxxx` | SMTP login. Gmail needs 2-Step Verification and a 16-character **App Password**, not the normal password |
| `SMTP_FROM` | `hall.office@gmail.com` | Sender address |
| `SMS_API_URL` | `http://bulksmsbd.net/api/smsapi?api_key=YOUR_KEY&type=text&senderid=YOUR_ID&number={to}&message={text}` | Any HTTP GET SMS gateway; `{to}` and `{text}` are filled in |

Restart the server after changing these.

## User levels and accounts

| Level | Default user | Access |
|---|---|---|
| Super Admin | `superadmin` | Everything, both halls, system settings |
| Hall Admin | `male_admin1` | Their own hall: residents, gate, cameras, counter, kitchen, reports, staff, notices |
| Provost | `provost_male` | Read-only, their own hall |
| Registrar | `registrar` | Read-only, all halls |
| Cook | `cook_male` | Kitchen board, food routine, notices |
| Meal Distributor | `serve_male` | Meal counter, counter screens, teachers' meals |
| Support Staff | (created by the hall admin) | *My Tasks*: complaints of the categories they solve in their hall |
| Student | Student ID | Meal planner, meal history, bill, profile, complaints, notices |
| Teacher | Teacher ID | The same portal as students, with the teacher's designation |

The staff accounts are created with initial passwords by the first-run seed. **Change every default password before real use.** The server prints a `[security] WARN` while any account still uses one. Residents create their own account on the sign-up page (see the [user guide](user-guide.md#sign-up-and-password-reset)). Accounts imported from HallGuard keep their existing passwords.

The [Permissions page](cameras-and-ai.md#permissions-and-activity-log) changes what each level can see or edit, and adds custom levels.
