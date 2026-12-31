// AI model library and what the models found.
//
//   ai_models     every model the super admin added (+ the built-in face recognition): file, task, class names
//   camera_models which models run on which camera, with threshold / classes to watch / alert settings
//   ai_events     a watched class seen on a camera (snapshot saved, optional hall alert)
//   camera_sightings  a recognised student seen by a camera at any other location ("monitor" cameras)
//
// Custom model files live in data/models (uploads) — models/custom is read too (copied in by hand).
#pragma once
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <json.hpp>
#include <opencv2/core.hpp>

#include "models/models.hpp"
#include "vision/detector.hpp"

namespace ai {

struct Model {
    int64_t id = 0;
    std::string name, task = "detect";   // face | detect | classify
    std::string file;                   // file name inside data/models (or models/custom), "" for the built-in face model
    std::string format = "auto";        // auto | yolov5 | yolov8 | end2end | classify
    std::string labels;                 // class names, one per line
    double threshold = 0.45;
    bool builtin = false, enabled = true;
    models::OptStr notes;
    int64_t file_size = 0;
    models::OptInt uploaded_by;
    models::OptDT created_at;
    static Model from_row(const db::Row& r);
    std::vector<std::string> label_list() const;
    std::string label_of(int cls) const;
    std::string backend() const;        // npu / cpu / builtin
};

struct Assignment {
    int64_t camera_id = 0, model_id = 0;
    bool enabled = true;
    std::optional<double> threshold;    // empty = the model's threshold
    std::string watch_labels;           // comma separated; empty = every class
    int interval_ms = 500;              // how often the model looks at the camera
    int min_hits = 2;                   // checks in a row that must see the class before it counts
    int cooldown_s = 60;                // one event per class at most this often
    bool alert = false;                 // also raise a hall alert
    static Assignment from_row(const db::Row& r);
    std::vector<std::string> watch_list() const;
};

void create_tables();
void seed_builtin();
std::string models_dir();               // data/models (created on demand)
std::string events_dir();               // data/events
std::string resolve_file(const std::string& file);   // full path of a model file ("" when missing)

std::vector<Model> all_models();
std::optional<Model> model(int64_t id);
int64_t face_model_id();
void save(Model& m);                    // insert or update
void remove(int64_t id);                // also unassigns it from every camera
std::vector<std::string> unregistered_files();   // model files in the folders that are not in the library yet

std::vector<Assignment> assignments(int64_t camera_id);
void set_assignments(int64_t camera_id, const std::vector<Assignment>& v);
std::vector<int64_t> cameras_using(int64_t model_id);

// the opened model (shared by every camera that runs it); nullptr + error when it cannot be opened
std::shared_ptr<vision::Detector> detector(int64_t model_id, std::string& error);
void forget(int64_t model_id);          // file or settings changed → reopen on next use
// releases every opened model while the NPU runtime is still alive (main, after camera::stop_all()). A static holder
// destroyed by exit handlers would crash inside DXRT (its singletons are already gone) — same rule as face::shutdown().
void shutdown();

struct EventIn {
    models::CameraConfig cam;
    int64_t model_id = 0;
    std::string model_name, label;
    int count = 0;
    double confidence = 0;
    cv::Mat snapshot;                   // frame with the boxes drawn (may be empty)
    bool alert = false;
    int64_t user_id = 0;                // the recognised student it belongs to (0 = nobody)
    std::string student_name;
};
int64_t record_event(const EventIn& e);
void record_sighting(const models::CameraConfig& cam, int64_t user_id, double confidence);
void cleanup(int keep_days = 90);       // old events + their snapshots, old sightings

std::vector<std::string> parse_watch(const std::string& text);
nlohmann::json model_json(const Model& m, bool with_status = false);

}  // namespace ai
