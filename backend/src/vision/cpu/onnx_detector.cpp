// Custom detection / classification models on the CPU with ONNX Runtime (.onnx, e.g. an Ultralytics export).
// Input: letterboxed RGB, float 0…1, NCHW. Class names are read from the "names" metadata when present.
#include <onnxruntime_cxx_api.h>

#include <memory>
#include <mutex>
#include <sstream>

#include "vision/detector_impl.hpp"

namespace vision {

namespace {
Ort::Env& env() {
    static Ort::Env e{ORT_LOGGING_LEVEL_ERROR, "smarthall-models"};
    return e;
}

std::string shape_str(const std::vector<int64_t>& s) {
    std::ostringstream o;
    o << '[';
    for (size_t i = 0; i < s.size(); ++i) o << (i ? ", " : "") << s[i];
    o << ']';
    return o.str();
}

class OnnxDetector final : public Detector {
public:
    explicit OnnxDetector(const DetectorConfig& cfg) : cfg_(cfg) {
        Ort::SessionOptions so;
        so.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        so.SetIntraOpNumThreads(std::max(1, cfg.onnx_threads));
        sess_ = std::make_unique<Ort::Session>(env(), cfg.path.c_str(), so);
        Ort::AllocatorWithDefaultOptions alloc;
        if (sess_->GetInputCount() != 1) throw std::runtime_error("the model must have exactly one input");
        in_name_ = sess_->GetInputNameAllocated(0, alloc).get();
        for (size_t i = 0; i < sess_->GetOutputCount(); ++i) out_names_.push_back(sess_->GetOutputNameAllocated(i, alloc).get());
        auto shape = sess_->GetInputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
        if (shape.size() != 4) throw std::runtime_error("model input must be 4-D NCHW (got " + shape_str(shape) + ")");
        nchw_ = shape[1] == 3 || shape[3] != 3;
        h_ = static_cast<int>(nchw_ ? shape[2] : shape[1]);
        w_ = static_cast<int>(nchw_ ? shape[3] : shape[2]);
        if (h_ <= 0) h_ = 640;   // dynamic size
        if (w_ <= 0) w_ = 640;
        try {
            auto meta = sess_->GetModelMetadata();
            auto names = meta.LookupCustomMetadataMapAllocated("names", alloc);
            if (names) labels_ = parse_labels(names.get());
        } catch (const std::exception&) {
        }
        auto out_shape = sess_->GetOutputTypeInfo(0).GetTensorTypeAndShapeInfo().GetShape();
        out_info_ = std::to_string(out_names_.size()) + " output(s), first " + shape_str(out_shape);
    }

    std::vector<Detection> detect(const cv::Mat& bgr, float min_score) override {
        if (bgr.empty() || bgr.type() != CV_8UC3) throw std::invalid_argument("detect() expects an 8-bit BGR image");
        Letterbox lb;
        cv::Mat img = letterbox(bgr, w_, h_, lb, true);
        const size_t plane = static_cast<size_t>(w_) * h_;
        std::vector<float> blob(plane * 3);
        for (int y = 0; y < h_; ++y) {
            const cv::Vec3b* row = img.ptr<cv::Vec3b>(y);
            for (int x = 0; x < w_; ++x)
                for (int c = 0; c < 3; ++c) {
                    const float v = row[x][c] / 255.0f;
                    if (nchw_) blob[c * plane + static_cast<size_t>(y) * w_ + x] = v;
                    else blob[(static_cast<size_t>(y) * w_ + x) * 3 + c] = v;
                }
        }
        std::array<int64_t, 4> shape = nchw_ ? std::array<int64_t, 4>{1, 3, h_, w_} : std::array<int64_t, 4>{1, h_, w_, 3};
        auto mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
        Ort::Value input = Ort::Value::CreateTensor<float>(mem, blob.data(), blob.size(), shape.data(), shape.size());
        const char* in_names[] = {in_name_.c_str()};
        const char* out_names[] = {out_names_.front().c_str()};
        auto outs = sess_->Run(Ort::RunOptions{nullptr}, in_names, &input, 1, out_names, 1);
        auto info = outs.front().GetTensorTypeAndShapeInfo();
        auto oshape = info.GetShape();
        std::string fmt;
        int nc = 0;
        int classes = cfg_.num_classes > 0 ? cfg_.num_classes : static_cast<int>(labels_.size());
        auto dets = decode_output(outs.front().GetTensorData<float>(), oshape, cfg_.format, classes, min_score, cfg_.nms, lb, bgr.cols,
                                  bgr.rows, w_, h_, &fmt, &nc);
        {
            std::lock_guard lk(mu_);
            out_info_ = shape_str(oshape) + " → " + fmt + (nc > 0 ? ", " + std::to_string(nc) + " classes" : "");
        }
        return dets;
    }

    std::string backend() const override { return "cpu"; }
    std::string summary() const override {
        return "CPU (ONNX Runtime, " + std::to_string(std::max(1, cfg_.onnx_threads)) + " threads) · input " + std::to_string(w_) + "×" +
               std::to_string(h_);
    }
    int input_width() const override { return w_; }
    int input_height() const override { return h_; }
    std::vector<std::string> embedded_labels() const override { return labels_; }
    std::string output_info() const override {
        std::lock_guard lk(mu_);
        return out_info_;
    }

private:
    DetectorConfig cfg_;
    std::unique_ptr<Ort::Session> sess_;
    std::string in_name_;
    std::vector<std::string> out_names_;
    int w_ = 640, h_ = 640;
    bool nchw_ = true;
    std::vector<std::string> labels_;
    mutable std::mutex mu_;
    std::string out_info_;
};
}  // namespace

std::unique_ptr<Detector> make_onnx_detector(const DetectorConfig& cfg) {
    try {
        return std::make_unique<OnnxDetector>(cfg);
    } catch (const Ort::Exception& e) {
        throw std::runtime_error(std::string("ONNX Runtime: ") + e.what());
    }
}

}  // namespace vision
