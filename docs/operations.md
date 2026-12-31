# Operations

[← Back to README](../README.md) · [Architecture](architecture.md) · [Deployment](deployment.md) · [Configuration](configuration.md) · [Cameras & AI](cameras-and-ai.md) · [User guide](user-guide.md)

---

## Health, logs and face templates

* **Health:** `GET /healthz` (no login) → `200 {"status":"ok"}` while the database answers, with the face engine and every camera's state. Docker's healthcheck uses it.
* **Logs:** `docker compose logs -f`. Every running camera logs one line per minute:
  ```
  [camera male:dining_1] live · HEVC 2560×1440 → 1920×1080 · GPU · recognition 9.8 fps · faces 3 · tracks 3 (2 known) · ArcFace 1.2/s · saved 41
  ```
  Capture events are prefixed `[vision]`.
* **Face templates:** rebuilt automatically when photos or the model change. `smarthall warm-faces` builds them all at once.

## Troubleshooting

| Symptom | Cause / fix |
|---|---|
| Banner: `Face engine : NOT AVAILABLE — DX-M1 NPU device /dev/dxrt0 not found` | Driver not loaded, or `/dev/dxrt0` not passed to the container |
| Server hangs at start, or the first camera never starts | Container without `ipc: host` / `pid: host` (DXRT cannot reach dxrtd) |
| `dxrtd accepted no NPU binding` | Another application holds every core binding; set `NPU_BOUND` to a free core |
| Cameras end by themselves after a while, `Too many open files` | Raise `nofile` (compose already sets 65536) |
| Camera connects only every few attempts (RTSP 404) | The camera's viewer limit: another app or a second stream reads it. Captures are already shared inside the server |
| Low or jumping fps on some cameras | Slow Wi-Fi / mesh link (RTT is logged); use Ethernet / PoE or a lower bitrate / sub-stream |
| Everyone shows as "Unknown" after replacing the model | Templates rebuild in the background after start (log: `face templates ready`) |
| Gate camera error "Gate entry and exit use the same camera" | Give each gate direction its own camera (main and sub stream of one camera count as the same camera) |
| Meals open or lock hours off | The container's time zone is wrong; set `TZ` in `.env` and recreate the container |
| *Forgot password* says it is not set up | No e-mail or SMS channel configured; see [Configuration](configuration.md#password-reset-codes-e-mail--sms) |
| E-mail codes fail with `535 BadCredentials` (Gmail) | Gmail needs 2-Step Verification and an App Password in `SMTP_PASSWORD` |
| `[security] WARN: … account(s) still use the default password` | Change those passwords (Staff / My account) |

## Tests

```bash
ctest --test-dir backend/build                                  # C++ unit tests: tracker, assignment, alignment
cd backend && ../.venv/bin/python -m pytest -q tests            # black-box: starts the real server for every test
```

The black-box tests drive the built binary over HTTP: every role's pages, meal deadlines, the counter, billing maths, complaints (routing by category, task lists, bulk solve), teachers, sign-up and reset codes, the counter screens (nearest face on the NPU), the notice board, CSRF and sessions, the camera pipeline with real face recognition on the NPU (replayed photos, and an H.264 video through the real GStreamer pipeline) and a concurrency stress test.

`make bench` runs the 12-camera benchmark. The NPU and camera tests compete with any other application on the same NPU, so run them when the hall's cameras are idle.
