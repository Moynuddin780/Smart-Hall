// Custom AI models for cameras: object / activity detection (YOLO family) and whole-frame classification.
//
//   .dxnn → DeepX DX-M1 NPU (DXRT)     .onnx → CPU (ONNX Runtime)
//
// Output layouts read automatically (or forced by `format`):
//   yolov5   [1, N, 5+nc]   cx cy w h objectness class scores
//   yolov8   [1, 4+nc, N]   cx cy w h class scores (YOLOv8 / v11 / v12, Ultralytics export) — also [1, N, 4+nc]
//   end2end  [1, N, 6]      x1 y1 x2 y2 score class (NMS already inside: YOLOv10, YOLO26, end2end exports)
//   classify [1, nc]        one score per class for the whole frame
// Boxes come back in the pixels of the image given to detect().
#pragma once
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <opencv2/core.hpp>

namespace vision {

struct Detection {
    std::array<float, 4> tlbr{};   ///< x1, y1, x2, y2 in image pixels (classification: the whole frame)
    float score{0.0f};
    int cls{0};
};

struct DetectorConfig {
    std::string path;              ///< .dxnn or .onnx
    std::string format{"auto"};    ///< auto | yolov5 | yolov8 | end2end | classify
    int num_classes{0};            ///< 0 = work it out from the output shape
    float nms{0.45f};
    int onnx_threads{2};
};

struct Letterbox {
    float scale{1.0f};
    int pad_x{0}, pad_y{0};
};

class Detector {
public:
    virtual ~Detector() = default;
    virtual std::vector<Detection> detect(const cv::Mat& bgr, float min_score) = 0;
    virtual std::string backend() const = 0;          ///< "npu" | "cpu"
    virtual std::string summary() const = 0;          ///< one line for the model page / logs
    virtual int input_width() const = 0;
    virtual int input_height() const = 0;
    virtual std::vector<std::string> embedded_labels() const { return {}; }   ///< class names stored in the model file
    virtual std::string output_info() const { return ""; }                    ///< "[1, 20, 8400] → yolov8, 16 classes"
};

/// Opens the model on the hardware its file type needs. Throws std::runtime_error with a readable reason.
std::unique_ptr<Detector> open_detector(const DetectorConfig& cfg);
/// Which detector back-ends this binary has ("npu", "cpu").
std::vector<std::string> detector_backends();

// ── shared helpers (also used by the unit tests) ─────────────────────────────
/// Resize keeping the aspect ratio onto a w×h canvas filled with grey 114 (YOLO letterbox). rgb: swap channels.
cv::Mat letterbox(const cv::Mat& bgr, int w, int h, Letterbox& lb, bool rgb);
/// Decodes one output tensor. Returns detections in source-image pixels, NMS applied (not for end2end).
/// resolved_format / resolved_classes: what the layout turned out to be (for the model page).
std::vector<Detection> decode_output(const float* data, const std::vector<int64_t>& shape, const std::string& format,
                                     int num_classes, float min_score, float nms, const Letterbox& lb, int img_w,
                                     int img_h, int in_w, int in_h, std::string* resolved_format = nullptr,
                                     int* resolved_classes = nullptr);
/// Class names from text: one per line, "0: person", "- person", "names: ['a', 'b']", "{0: 'a', 1: 'b'}" or "a, b".
std::vector<std::string> parse_labels(const std::string& text);

}  // namespace vision
