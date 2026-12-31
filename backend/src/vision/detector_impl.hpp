// Back-end constructors behind vision::open_detector (internal).
#pragma once
#include <memory>

#include "vision/detector.hpp"

namespace vision {
#if SMARTHALL_WITH_DXRT
std::unique_ptr<Detector> make_npu_detector(const DetectorConfig& cfg);
#endif
#if SMARTHALL_WITH_ONNXRUNTIME
std::unique_ptr<Detector> make_onnx_detector(const DetectorConfig& cfg);
#endif
}  // namespace vision
