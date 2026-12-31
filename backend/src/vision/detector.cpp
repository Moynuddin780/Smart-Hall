#include "vision/detector.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <numeric>
#include <stdexcept>

#include <opencv2/imgproc.hpp>

#include "vision/detector_impl.hpp"

namespace vision {

namespace {
std::string lower(std::string s) {
    for (auto& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

float iou(const Detection& a, const Detection& b) {
    const float x1 = std::max(a.tlbr[0], b.tlbr[0]), y1 = std::max(a.tlbr[1], b.tlbr[1]);
    const float x2 = std::min(a.tlbr[2], b.tlbr[2]), y2 = std::min(a.tlbr[3], b.tlbr[3]);
    const float inter = std::max(0.0f, x2 - x1) * std::max(0.0f, y2 - y1);
    const float ua = (a.tlbr[2] - a.tlbr[0]) * (a.tlbr[3] - a.tlbr[1]) + (b.tlbr[2] - b.tlbr[0]) * (b.tlbr[3] - b.tlbr[1]) - inter;
    return ua > 0 ? inter / ua : 0.0f;
}

std::vector<Detection> nms_per_class(std::vector<Detection> v, float thr) {
    std::sort(v.begin(), v.end(), [](const Detection& a, const Detection& b) { return a.score > b.score; });
    if (v.size() > 1000) v.resize(1000);
    std::vector<Detection> keep;
    std::vector<char> gone(v.size(), 0);
    for (size_t i = 0; i < v.size(); ++i) {
        if (gone[i]) continue;
        keep.push_back(v[i]);
        if (keep.size() >= 300) break;
        for (size_t j = i + 1; j < v.size(); ++j)
            if (!gone[j] && v[j].cls == v[i].cls && iou(v[i], v[j]) > thr) gone[j] = 1;
    }
    return keep;
}
}  // namespace

cv::Mat letterbox(const cv::Mat& bgr, int w, int h, Letterbox& lb, bool rgb) {
    const float s = std::min(static_cast<float>(w) / bgr.cols, static_cast<float>(h) / bgr.rows);
    const int nw = std::max(1, static_cast<int>(std::round(bgr.cols * s))), nh = std::max(1, static_cast<int>(std::round(bgr.rows * s)));
    lb.scale = s;
    lb.pad_x = (w - nw) / 2;
    lb.pad_y = (h - nh) / 2;
    cv::Mat out(h, w, CV_8UC3, cv::Scalar(114, 114, 114)), resized;
    cv::resize(bgr, resized, cv::Size(nw, nh), 0, 0, s < 1 ? cv::INTER_AREA : cv::INTER_LINEAR);
    resized.copyTo(out(cv::Rect(lb.pad_x, lb.pad_y, nw, nh)));
    if (rgb) cv::cvtColor(out, out, cv::COLOR_BGR2RGB);
    return out;
}

std::vector<Detection> decode_output(const float* data, const std::vector<int64_t>& shape, const std::string& format_in,
                                     int num_classes, float min_score, float nms, const Letterbox& lb, int img_w, int img_h,
                                     int in_w, int in_h, std::string* resolved_format, int* resolved_classes) {
    std::vector<int64_t> dims;
    for (auto d : shape)
        if (!(dims.empty() && d == 1)) dims.push_back(d);
    if (dims.empty() && !shape.empty()) dims.push_back(1);
    std::string fmt = lower(format_in.empty() ? "auto" : format_in);
    std::vector<Detection> out;

    // ── whole-frame classification ──
    if (fmt == "classify" || dims.size() == 1) {
        size_t n = 1;
        for (auto d : dims) n *= static_cast<size_t>(std::max<int64_t>(d, 1));
        if (n == 0) return out;
        std::vector<float> p(data, data + n);
        float sum = 0, mn = p[0], mx = p[0];
        for (float x : p) {
            sum += x;
            mn = std::min(mn, x);
            mx = std::max(mx, x);
        }
        if (mn < 0.0f || mx > 1.0f || std::fabs(sum - 1.0f) > 0.02f) {   // logits → softmax
            float acc = 0;
            for (auto& x : p) acc += (x = std::exp(x - mx));
            for (auto& x : p) x /= acc;
        }
        const size_t best = static_cast<size_t>(std::max_element(p.begin(), p.end()) - p.begin());
        if (resolved_format) *resolved_format = "classify";
        if (resolved_classes) *resolved_classes = static_cast<int>(n);
        if (p[best] >= min_score)
            out.push_back({{0.0f, 0.0f, static_cast<float>(img_w), static_cast<float>(img_h)}, p[best], static_cast<int>(best)});
        return out;
    }

    const int64_t A = dims[dims.size() - 2], B = dims.back();
    int nc = num_classes;
    bool channels_first = false;
    if (fmt == "auto") {
        if (nc > 0) {
            if (A == 4 + nc && (A < B || (B != 4 + nc && B != 5 + nc && B != 6))) fmt = "yolov8", channels_first = true;
            else if (B == 6 && A <= 1000) fmt = "end2end";   // NMS-free heads give a few hundred rows (v8 with 2 classes: 8400)
            else if (B == 5 + nc) fmt = "yolov5";
            else if (B == 4 + nc) fmt = "yolov8";
            else if (B == 6) fmt = "end2end";
            else throw std::runtime_error("output shape does not match " + std::to_string(nc) + " classes — check the class names");
        } else {
            if (A < B && A >= 5) fmt = "yolov8", channels_first = true, nc = static_cast<int>(A - 4);
            else if (B == 6) fmt = "end2end";
            else if (B > 6) fmt = "yolov5", nc = static_cast<int>(B - 5);
            else throw std::runtime_error("unknown output layout");
        }
    } else if (fmt == "yolov8") {
        channels_first = A < B;
        if (nc <= 0) nc = static_cast<int>((channels_first ? A : B) - 4);
    } else if (fmt == "yolov5") {
        if (nc <= 0) nc = static_cast<int>(B - 5);
    } else if (fmt != "end2end") {
        throw std::runtime_error("unknown model format '" + fmt + "'");
    }
    if (fmt == "end2end") nc = std::max(nc, 0);
    if (resolved_format) *resolved_format = fmt;
    if (resolved_classes) *resolved_classes = nc;

    const int64_t rows = channels_first ? B : A, cols = channels_first ? A : B;
    if ((fmt == "yolov5" && cols < 6) || (fmt == "yolov8" && cols < 5) || (fmt == "end2end" && cols < 6))
        throw std::runtime_error("output too small for " + fmt);
    auto at = [&](int64_t r, int64_t c) -> float { return channels_first ? data[c * rows + r] : data[r * cols + c]; };

    std::vector<Detection> cand;
    float max_coord = 0;
    for (int64_t r = 0; r < rows; ++r) {
        Detection d;
        if (fmt == "end2end") {
            d.score = at(r, 4);
            if (!(d.score >= min_score)) continue;
            d.cls = static_cast<int>(std::lround(at(r, 5)));
            d.tlbr = {at(r, 0), at(r, 1), at(r, 2), at(r, 3)};
        } else {
            const int64_t first = fmt == "yolov5" ? 5 : 4;
            const float obj = fmt == "yolov5" ? at(r, 4) : 1.0f;
            if (fmt == "yolov5" && obj < min_score) continue;
            int best = 0;
            float bs = -1;
            for (int64_t k = first; k < cols; ++k) {
                const float v = at(r, k);
                if (v > bs) bs = v, best = static_cast<int>(k - first);
            }
            d.score = obj * bs;
            if (!(d.score >= min_score)) continue;
            d.cls = best;
            const float cx = at(r, 0), cy = at(r, 1), w = at(r, 2), h = at(r, 3);
            d.tlbr = {cx - w / 2, cy - h / 2, cx + w / 2, cy + h / 2};
        }
        max_coord = std::max({max_coord, d.tlbr[2], d.tlbr[3]});
        cand.push_back(d);
    }
    const bool normalised = !cand.empty() && max_coord <= 1.5f;   // some exports give 0…1 coordinates
    for (auto& d : cand) {
        float x1 = d.tlbr[0], y1 = d.tlbr[1], x2 = d.tlbr[2], y2 = d.tlbr[3];
        if (normalised) x1 *= in_w, x2 *= in_w, y1 *= in_h, y2 *= in_h;
        auto mapx = [&](float x) { return std::clamp((x - lb.pad_x) / lb.scale, 0.0f, static_cast<float>(img_w)); };
        auto mapy = [&](float y) { return std::clamp((y - lb.pad_y) / lb.scale, 0.0f, static_cast<float>(img_h)); };
        d.tlbr = {mapx(x1), mapy(y1), mapx(x2), mapy(y2)};
    }
    cand.erase(std::remove_if(cand.begin(), cand.end(), [](const Detection& d) { return d.tlbr[2] - d.tlbr[0] < 1 || d.tlbr[3] - d.tlbr[1] < 1; }),
               cand.end());
    if (fmt == "end2end") {
        std::sort(cand.begin(), cand.end(), [](const Detection& a, const Detection& b) { return a.score > b.score; });
        if (cand.size() > 300) cand.resize(300);
        return cand;
    }
    return nms_per_class(std::move(cand), nms);
}

std::vector<std::string> parse_labels(const std::string& text_in) {
    std::vector<std::string> out;
    std::string text = trim(text_in);
    if (text.empty()) return out;
    if (text.find('[') != std::string::npos || text.find('{') != std::string::npos) {   // python / yaml list or dict
        for (size_t i = 0; i < text.size(); ++i) {
            const char q = text[i];
            if (q != '\'' && q != '"') continue;
            const size_t j = text.find(q, i + 1);
            if (j == std::string::npos) break;
            std::string name = trim(text.substr(i + 1, j - i - 1));
            if (!name.empty()) out.push_back(name);
            i = j;
        }
        if (!out.empty()) return out;
    }
    std::vector<std::string> lines;
    size_t start = 0;
    while (start <= text.size()) {
        size_t nl = text.find('\n', start);
        if (nl == std::string::npos) nl = text.size();
        lines.push_back(text.substr(start, nl - start));
        start = nl + 1;
    }
    if (lines.size() == 1 && lines[0].find(',') != std::string::npos) {   // "person, phone, cup"
        std::string l = lines[0];
        lines.clear();
        size_t s = 0;
        while (s <= l.size()) {
            size_t c = l.find(',', s);
            if (c == std::string::npos) c = l.size();
            lines.push_back(l.substr(s, c - s));
            s = c + 1;
        }
    }
    for (auto line : lines) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        std::string low = lower(line);
        if (low == "names:" || low.rfind("nc:", 0) == 0) continue;
        if (line.rfind("- ", 0) == 0) line = trim(line.substr(2));
        size_t k = 0;
        while (k < line.size() && std::isdigit(static_cast<unsigned char>(line[k]))) ++k;
        if (k > 0 && k < line.size() && line[k] == ':') line = trim(line.substr(k + 1));
        if (line.size() >= 2 && (line.front() == '\'' || line.front() == '"') && line.back() == line.front())
            line = line.substr(1, line.size() - 2);
        line = trim(line);
        if (!line.empty()) out.push_back(line);
    }
    return out;
}

std::vector<std::string> detector_backends() {
    std::vector<std::string> v;
#if SMARTHALL_WITH_DXRT
    v.push_back("npu");
#endif
#if SMARTHALL_WITH_ONNXRUNTIME
    v.push_back("cpu");
#endif
    return v;
}

std::unique_ptr<Detector> open_detector(const DetectorConfig& cfg) {
    const std::string p = lower(cfg.path);
    auto ends = [&](const char* ext) { return p.size() >= std::strlen(ext) && p.compare(p.size() - std::strlen(ext), std::string::npos, ext) == 0; };
    if (ends(".dxnn")) {
#if SMARTHALL_WITH_DXRT
        return make_npu_detector(cfg);
#else
        throw std::runtime_error("this server was built without the DeepX NPU runtime — .dxnn models cannot run");
#endif
    }
    if (ends(".onnx")) {
#if SMARTHALL_WITH_ONNXRUNTIME
        return make_onnx_detector(cfg);
#else
        throw std::runtime_error("this server was built without ONNX Runtime — .onnx models cannot run");
#endif
    }
    throw std::runtime_error("unsupported model file (use .dxnn for the NPU or .onnx for the CPU)");
}

}  // namespace vision
