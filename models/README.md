# Face models

The compiled models are **not** in this repository. Put these two files in this folder:

| File | Model | Source |
|---|---|---|
| `scrfd-10g_640x640.dxnn` | SCRFD-10G face detector, 640×640 | DeepX model zoo |
| `arcface_w600k_r50_112x112.dxnn` | InsightFace buffalo_l `w600k_r50` recognition, INT8 | ONNX from InsightFace, compiled with **DX-COM 2.4.0** |

Use DX-COM **2.4.0** or newer for ArcFace. DX-COM 2.3.0 mis-compiles the residual `Add` layers, and every face then gets nearly the same embedding. See [docs/architecture.md](../docs/architecture.md#face-models) for the measured accuracy.

Without an NPU, the CPU engine (ONNX Runtime) uses the original ONNX models: `scripts/fetch_models.sh` downloads them (~280 MB) into `models/buffalo_l/`.

## Licences

* `.dxnn` files compiled with DEEPX tools are subject to DEEPX's terms.
* The InsightFace models (buffalo_l, including `w600k_r50`) are released for **non-commercial research use**. Clear the licence with InsightFace before any commercial deployment.
