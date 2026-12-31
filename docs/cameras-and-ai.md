# Cameras & AI

[← Back to README](../README.md) · [Architecture](architecture.md) · [Deployment](deployment.md) · [Configuration](configuration.md) · [User guide](user-guide.md) · [Operations](operations.md)

---

<p align="center">
  <img src="media/screenshots/06-camera-wall.jpg" alt="Camera wall" width="90%">
</p>

## Paste the RTSP URL and recognition runs

1. **Camera Config**: paste the camera URL, for example `rtsp://admin:PASSWORD@192.168.0.101:554/cam/realmonitor?channel=1&subtype=0`.
2. Choose **Main stream** or **Sub stream**. The sub-stream URL is worked out from the main URL (Hikvision `…/101` → `…/102`, Dahua `subtype=0` → `subtype=1`, `/media/video1` → `video2`, `stream0` → `stream1`, `_main` → `_sub`, …). For other brands, type it.
3. **Test** shows "Connected, receiving video (HEVC 2560×1440 → 1920×1080 · GPU)" or the exact problem: wrong password (401), wrong path (404), port refused, no response. A successful test lists the **resolutions** of the stream. Recognition runs at the size you pick (**Auto**: ≤ 1280 px at the gate, ≤ 1920 px in the dining area).
4. **Save all**. *Always on* cameras start within ~10 s, start again when the server restarts, and reconnect by themselves after power or network cuts.

The camera password is never shown again on the page or in the log: URLs are displayed as `rtsp://admin:•••@host/…`.

## Camera purposes

**Camera setup** (`/cameras/setup`, super admin by default). Each camera has a hall, a purpose and a location:

| Purpose | What happens when a resident is recognised |
|---|---|
| Gate: entry / exit | An IN or OUT movement is saved at once. The same resident is logged again only after leaving the camera's view for 90 s. Movements after curfew raise an alert. Several gates are allowed; every gate camera re-arms the cameras of the other direction |
| Meal counter (1, 2 …) | Like a dining camera, and the counter screen of that serving point shows the nearest resident |
| Dining area | A **dining visit** is recorded once per resident per meal, inside the meal window ± 30 min: meal ON → *Came to eat*; meal OFF or dining suspended → *Came WITHOUT meal* + alert. Dining visits never block the meal counter |
| Other location | A sighting ("seen in the reading room at 9:12 PM"), shown on the resident's page |

Face recognition can be switched off per camera, for a camera that only runs AI models. The URL, stream and resolution are still set on **Camera Config**.

**One camera per gate direction.** Gate entry and gate exit must be different cameras: one camera for both would log every resident IN and OUT in turn. The server refuses that configuration ("Gate entry and exit use the same camera").

## Sizing

Measured on a DX-M1 + Intel N97 box (`make bench`): 12 cameras recognising at once at the default 10 passes per second each, 120 detections/s at ≈15 ms, every camera keeping its target.

* With real RTSP cameras the iGPU decodes, and the CPU mostly converts pictures (5 cameras ≈ 1 CPU core).
* On such a small CPU, use each camera's sub-stream, or a 1280-px resolution for the dining cameras, when many cameras run.
* Cameras on congested Wi-Fi links show fps jitter and grey frames after packet loss. The receiver skips to the next key frame, but the real fix is Ethernet / PoE or a lower camera bitrate.

## AI model library

`/ai/models`: upload trained models, test them on a picture, then assign them to cameras.

| | |
|---|---|
| Supported outputs | YOLOv5/v7 `[1, N, 5+nc]`, YOLOv8/v11/v12 `[1, 4+nc, N]`, end-to-end `[1, N, 6]` (YOLOv10, YOLO26) and classifiers `[1, nc]` |
| `.dxnn` (NPU) | Takes the letterboxed RGB picture as UINT8 NHWC and gives one float output (no PPU box output) |
| `.onnx` (CPU) | Takes float RGB 0…1 NCHW |
| Upload | In 8 MB pieces into `data/models/`. Files copied into `models/custom/` can be registered too |
| Class names | Read from an Ultralytics ONNX file, or pasted (any `data.yaml` form) |

On a camera, a model looks every *interval*. A watched class seen in *N checks in a row* becomes an **AI event** (snapshot in `data/events/`, at most once per *cool-down*), and optionally a hall alert. AI models on dining-area cameras (for example *eating*, *taking food away*) are linked to the recognised resident whose face is inside the detection box or just above it. Events and sightings older than 90 days are removed.

## Permissions and activity log

**Permissions** (`/admin/permissions`, super admin only): 23 features × user level, each None / View / Edit. The defaults are the earlier fixed rules, so an updated server behaves as before until the super admin changes something. Hall-bound levels act on their own hall; the super admin, the registrar and custom levels not tied to a hall act on both. Custom levels (for example *Security Guard*, *Accountant*) are created on the same page and get accounts in **Staff & Users**. A single person can get exceptions.

**Activity log** (`/admin/activity`, super admin by default): every change made through the website, every sign-in and every failed sign-in, kept for 180 days.
