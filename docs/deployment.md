# Deployment

[← Back to README](../README.md) · [Architecture](architecture.md) · [Configuration](configuration.md) · [Cameras & AI](cameras-and-ai.md) · [User guide](user-guide.md) · [Operations](operations.md)

---

## Docker (production)

### Host prerequisites

* DeepX DX-M1 driver and the `dxrtd` service (`dxrt-cli -s` lists the device; `systemctl status dxrt`)
* DXRT installed in `/usr/local` (the image takes the host's exact DXRT build, see `docker/prepare_vendor.sh`)
* Docker Engine + Compose v2
* Intel iGPU with `/dev/dri/renderD128` (optional: GPU video decoding; CPU decoding otherwise)

### Install

```bash
cp .env.example .env                      # set SMARTHALL_UID/GID (id -u / id -g), RENDER_GID (getent group render), TZ
docker/prepare_vendor.sh                  # copies the host's DXRT into docker/vendor (again after a DXRT upgrade)
ls models/                                # scrfd-10g_640x640.dxnn + arcface_w600k_r50_112x112.dxnn
docker compose up -d --build
docker compose logs -f                    # banner shows "Face engine : DeepX DX-M1 NPU (cores all)"
curl -s localhost:5000/healthz            # {"status":"ok", "face_engine": {...}, "cameras": {...}}
```

Open `http://<server>:5000`, sign in as the super admin and **change every default password** (see [Accounts](configuration.md#user-levels-and-accounts)).

> **Time zone.** Meal windows, the 2:00 AM lock and the counter opening times follow the container's clock. Set `TZ` in `.env` (for example `TZ=Asia/Dhaka`), or the meals open hours off.

### Why the container runs with host namespaces

| Setting in `docker-compose.yml` | Reason |
|---|---|
| `network_mode: host` | Cameras are reached directly, and dxrtd's abstract IPC socket exists only in the host network namespace |
| `pid: host` | libdxrt checks that a process named `dxrtd` is running before every inference engine |
| `ipc: host` | DXRT ≤ 3.3 talks to dxrtd over SysV message queues + `/dev/shm`. In a private IPC namespace the engine waits forever |
| `devices: /dev/dxrt0, /dev/dri` | The NPU and the iGPU |
| `ulimits.nofile: 65536` | GStreamer + VA-API + DXRT hold dozens of file descriptors per camera |
| `ulimits.core: 0`, log rotation | No multi-GB core dumps or logs on a small system disk |

Data lives in volumes: `./instance` (SQLite database), `./data` (photos, face templates, avatars, attachments, exports) and `./models` (read-only). The image itself is stateless, so it can be rebuilt and recreated freely.

### Update

```bash
docker compose build                      # build first: the running server keeps serving
docker compose up -d                      # recreate (≈ 5 s downtime; cameras resume by themselves)
```

Do this outside the meal windows (default 08–10, 13–15, 20–22).

### Backup (while running)

```bash
sqlite3 instance/smarthall.db ".backup backups/smarthall-$(date +%F).db"
tar czf backups/data-$(date +%F).tgz data/
```

### Several apps on one NPU

The server can share the DX-M1 with other DXRT applications (for example a classroom attendance system). With `NPU_BOUND=auto` it uses all three cores. If dxrtd refuses that binding because another process already holds three distinct core bindings, it opens one engine per free core and spreads the work itself.

## Bare metal (systemd)

```bash
scripts/build.sh                          # system packages are used when present (see "Building")
sudo cp deploy/smarthall.service /etc/systemd/system/ && sudo systemctl enable --now smarthall
```

Put nginx in front with `deploy/nginx.conf` (static files, unbuffered camera previews, 32 MB uploads) and set `SECURE_COOKIES=1` behind HTTPS.

## Building from source

```bash
# DeepX host (Ubuntu 24.04): system packages + DXRT in /usr/local
sudo apt install build-essential cmake ninja-build pkg-config libssl-dev libopencv-dev \
                 libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev \
                 gstreamer1.0-plugins-good gstreamer1.0-plugins-bad gstreamer1.0-libav intel-media-va-driver
scripts/build.sh                          # → backend/build/smarthall, runs the unit tests
```

The DEEPX `dx_app` pre/post-processing sources are licensed to DEEPX customers only and are not in this repository. Restore them as described in `backend/third_party/dxapp/VENDORED.md` before building the NPU engine.

CMake options: `SMARTHALL_WITH_DXRT` (NPU engine) and `SMARTHALL_WITH_ONNXRUNTIME` (CPU engine), each `ON | OFF | AUTO` (default `AUTO` = when found). On a PC without the NPU and without root, `scripts/build.sh` fetches the dependencies into `backend/.deps` and `scripts/fetch_models.sh` downloads the ONNX models (~280 MB) for the CPU engine.

### Command line

```bash
backend/build/smarthall                        # web server
backend/build/smarthall warm-faces             # build every resident's face template now
backend/build/smarthall import-legacy ../HallGuard_3   # HallGuard JSON + photos → database (safe to re-run)
backend/build/smarthall reset-password <user>  # set a new password from the server (super admin recovery)
backend/build/smarthall --version
```
