// Custom detection / classification models on the DeepX DX-M1 NPU (.dxnn compiled with DX-COM).
// The compiled model takes the letterboxed RGB image as UINT8 NHWC (pre-processing inside the model) and
// returns one decoded float tensor (YOLO head + its CPU tail, or a classifier's scores).
#if __has_include(<dxrt/dxrt_cxx_api.h>)
#include <dxrt/dxrt_cxx_api.h>
#else
#include <dxrt/dxrt_api.h>
#endif

#include <chrono>
#include <cstring>
#include <memory>
#include <mutex>
#include <sstream>

#include "vision/detector_impl.hpp"

namespace vision {

namespace {
std::string shape_str(const std::vector<int64_t>& s) {
    std::ostringstream o;
    o << '[';
    for (size_t i = 0; i < s.size(); ++i) o << (i ? ", " : "") << s[i];
    o << ']';
    return o.str();
}

class NpuDetector final : public Detector {
public:
    explicit NpuDetector(const DetectorConfig& cfg) : cfg_(cfg) {
        dxrt::InferenceOption opt;
        ie_ = std::make_unique<dxrt::InferenceEngine>(cfg.path, opt);
        const auto inputs = ie_->GetInputs();
        if (inputs.size() != 1) throw std::runtime_error("the model must have exactly one input");
        const auto& in = inputs.front();
        const auto& s = in.shape();
        if (s.size() != 4) throw std::runtime_error("model input must be 4-D (got " + shape_str(s) + ")");
        nhwc_ = s[3] == 3;
        if (!nhwc_ && s[1] != 3) throw std::runtime_error("model input must have 3 colour channels (got " + shape_str(s) + ")");
        h_ = static_cast<int>(nhwc_ ? s[1] : s[2]);
        w_ = static_cast<int>(nhwc_ ? s[2] : s[3]);
        type_ = in.type();
        if (type_ != dxrt::DataType::UINT8 && type_ != dxrt::DataType::FLOAT)
            throw std::runtime_error("model input type " + dxrt::DataTypeToString(type_) + " is not supported (UINT8 or FLOAT)");
        in_bytes_ = static_cast<size_t>(ie_->GetInputSize());
        const size_t want = static_cast<size_t>(w_) * h_ * 3 * (type_ == dxrt::DataType::FLOAT ? 4 : 1);
        if (in_bytes_ != want) throw std::runtime_error("model input size " + std::to_string(in_bytes_) + " != " + std::to_string(want));
        const auto outs = ie_->GetOutputs();
        if (outs.empty()) throw std::runtime_error("the model has no outputs");
        for (size_t i = 0; i < outs.size(); ++i) {
            if (outs[i].type() == dxrt::DataType::BBOX || outs[i].type() == dxrt::DataType::FACE || outs[i].type() == dxrt::DataType::POSE)
                throw std::runtime_error("models with PPU box outputs are not supported yet — compile the model with a float output");
        }
        out_info_ = std::to_string(outs.size()) + " output(s), first " + shape_str(outs.front().shape());
    }

    std::vector<Detection> detect(const cv::Mat& bgr, float min_score) override {
        if (bgr.empty() || bgr.type() != CV_8UC3) throw std::invalid_argument("detect() expects an 8-bit BGR image");
        Letterbox lb;
        cv::Mat img = letterbox(bgr, w_, h_, lb, true);
        std::vector<uint8_t> input(in_bytes_);
        if (type_ == dxrt::DataType::UINT8) {
            if (nhwc_) {
                std::memcpy(input.data(), img.data, in_bytes_);
            } else {
                for (int c = 0; c < 3; ++c)
                    for (int y = 0; y < h_; ++y)
                        for (int x = 0; x < w_; ++x) input[(static_cast<size_t>(c) * h_ + y) * w_ + x] = img.at<cv::Vec3b>(y, x)[c];
            }
        } else {
            float* f = reinterpret_cast<float*>(input.data());
            for (int y = 0; y < h_; ++y)
                for (int x = 0; x < w_; ++x)
                    for (int c = 0; c < 3; ++c) {
                        const float v = img.at<cv::Vec3b>(y, x)[c] / 255.0f;
                        if (nhwc_) f[(static_cast<size_t>(y) * w_ + x) * 3 + c] = v;
                        else f[(static_cast<size_t>(c) * h_ + y) * w_ + x] = v;
                    }
        }
        const int job = ie_->RunAsync(input.data());
        dxrt::TensorPtrs outs = ie_->Wait(job);
        if (outs.empty()) throw std::runtime_error("the model returned no output");
        // the largest float output is the decoded one
        size_t pick = 0, best = 0;
        for (size_t i = 0; i < outs.size(); ++i) {
            if (outs[i]->type() != dxrt::DataType::FLOAT) continue;
            size_t n = 1;
            for (auto d : outs[i]->shape()) n *= static_cast<size_t>(std::max<int64_t>(d, 1));
            if (n > best) best = n, pick = i;
        }
        if (best == 0) throw std::runtime_error("the model has no float output");
        std::string fmt;
        int nc = 0;
        auto dets = decode_output(static_cast<const float*>(outs[pick]->data()), outs[pick]->shape(), cfg_.format, cfg_.num_classes,
                                  min_score, cfg_.nms, lb, bgr.cols, bgr.rows, w_, h_, &fmt, &nc);
        {
            std::lock_guard lk(mu_);
            out_info_ = shape_str(outs[pick]->shape()) + " → " + fmt + (nc > 0 ? ", " + std::to_string(nc) + " classes" : "");
        }
        return dets;
    }

    std::string backend() const override { return "npu"; }
    std::string summary() const override {
        return "DeepX DX-M1 NPU · input " + std::to_string(w_) + "×" + std::to_string(h_) + (nhwc_ ? " NHWC " : " NCHW ") +
               dxrt::DataTypeToString(type_);
    }
    int input_width() const override { return w_; }
    int input_height() const override { return h_; }
    std::string output_info() const override {
        std::lock_guard lk(mu_);
        return out_info_;
    }

private:
    DetectorConfig cfg_;
    std::unique_ptr<dxrt::InferenceEngine> ie_;
    int w_ = 0, h_ = 0;
    bool nhwc_ = true;
    dxrt::DataType type_ = dxrt::DataType::UINT8;
    size_t in_bytes_ = 0;
    mutable std::mutex mu_;
    std::string out_info_;
};
}  // namespace

std::unique_ptr<Detector> make_npu_detector(const DetectorConfig& cfg) {
    try {
        return std::make_unique<NpuDetector>(cfg);
    } catch (const dxrt::Exception& e) {
        throw std::runtime_error(std::string("NPU: ") + e.what());
    }
}

}  // namespace vision
