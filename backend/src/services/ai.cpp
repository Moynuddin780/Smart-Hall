#include "services/ai.hpp"
#include "services/meals.hpp"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <map>
#include <mutex>
#include <set>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "core/config.hpp"
#include "core/strings.hpp"
#include "db/sqlite.hpp"
#include "services/constants.hpp"

namespace ai {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {
double mono() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

struct Cached {
    std::shared_ptr<vision::Detector> det;
    std::string error, path;
    int64_t mtime = 0;
    double retry_at = 0;
};
std::mutex g_mu;
// never destroyed by exit handlers (see shutdown())
std::map<int64_t, Cached>& g_cache = *new std::map<int64_t, Cached>();
bool g_closed = false;

int64_t mtime_of(const std::string& p) {
    std::error_code ec;
    auto t = fs::last_write_time(p, ec);
    return ec ? 0 : static_cast<int64_t>(t.time_since_epoch().count());
}

bool safe_name(const std::string& f) {
    return !f.empty() && f.find('/') == std::string::npos && f.find('\\') == std::string::npos && f != "." && f != ".." && f[0] != '.';
}

bool model_ext(const std::string& f) {
    std::string l = core::lower(f);
    return core::ends_with(l, ".dxnn") || core::ends_with(l, ".onnx");
}
}  // namespace

// ── rows ─────────────────────────────────────────────────────────────────────
Model Model::from_row(const db::Row& r) {
    Model m;
    m.id = r.i("id");
    m.name = r.s("name");
    m.task = r.s("task");
    m.file = r.os("file").value_or("");
    m.format = r.os("format").value_or("auto");
    m.labels = r.os("labels").value_or("");
    m.threshold = r.of("threshold").value_or(0.45);
    m.builtin = r.b("builtin");
    m.enabled = r.b("enabled");
    m.notes = r.os("notes");
    m.file_size = r.oi("file_size").value_or(0);
    m.uploaded_by = r.oi("uploaded_by");
    m.created_at = r.odt("created_at");
    return m;
}

std::vector<std::string> Model::label_list() const { return vision::parse_labels(labels); }

std::string Model::label_of(int cls) const {
    auto v = label_list();
    if (cls >= 0 && static_cast<size_t>(cls) < v.size()) return v[static_cast<size_t>(cls)];
    return "class " + std::to_string(cls);
}

std::string Model::backend() const {
    if (builtin) return "builtin";
    std::string l = core::lower(file);
    return core::ends_with(l, ".dxnn") ? "npu" : core::ends_with(l, ".onnx") ? "cpu" : "?";
}

Assignment Assignment::from_row(const db::Row& r) {
    Assignment a;
    a.camera_id = r.i("camera_id");
    a.model_id = r.i("model_id");
    a.enabled = r.b("enabled");
    a.threshold = r.of("threshold");
    a.watch_labels = r.os("watch_labels").value_or("");
    a.interval_ms = static_cast<int>(r.oi("interval_ms").value_or(500));
    a.min_hits = static_cast<int>(r.oi("min_hits").value_or(2));
    a.cooldown_s = static_cast<int>(r.oi("cooldown_s").value_or(60));
    a.alert = r.ob("alert").value_or(false);
    return a;
}

std::vector<std::string> parse_watch(const std::string& text) {
    std::vector<std::string> out;
    for (auto& part : core::split(text, ",")) {
        std::string t = core::trim(part);
        if (!t.empty() && std::find(out.begin(), out.end(), t) == out.end()) out.push_back(t);
    }
    return out;
}

std::vector<std::string> Assignment::watch_list() const { return parse_watch(watch_labels); }

// ── tables ───────────────────────────────────────────────────────────────────
void create_tables() {
    db::exec_script(R"SQL(
CREATE TABLE IF NOT EXISTS ai_models (
	id INTEGER NOT NULL, name VARCHAR(80) NOT NULL, task VARCHAR(20) NOT NULL, file VARCHAR(255), format VARCHAR(20),
	labels TEXT, threshold FLOAT, builtin BOOLEAN NOT NULL DEFAULT 0, enabled BOOLEAN NOT NULL DEFAULT 1, notes VARCHAR(500),
	file_size INTEGER, uploaded_by INTEGER, created_at DATETIME, PRIMARY KEY (id));
CREATE TABLE IF NOT EXISTS ai_events (
	id INTEGER NOT NULL, camera_id INTEGER, hall VARCHAR(20) NOT NULL, camera_label VARCHAR(60), location VARCHAR(80),
	model_id INTEGER, model_name VARCHAR(80), label VARCHAR(80) NOT NULL, count INTEGER, confidence FLOAT, snapshot VARCHAR(255),
	created_at DATETIME, reviewed BOOLEAN NOT NULL DEFAULT 0, reviewed_by INTEGER, reviewed_at DATETIME, PRIMARY KEY (id));
CREATE INDEX IF NOT EXISTS ix_ai_events_hall ON ai_events (hall);
CREATE INDEX IF NOT EXISTS ix_ai_events_created_at ON ai_events (created_at);
CREATE TABLE IF NOT EXISTS camera_sightings (
	id INTEGER NOT NULL, camera_id INTEGER, hall VARCHAR(20) NOT NULL, location VARCHAR(80), camera_label VARCHAR(60),
	user_id INTEGER NOT NULL, confidence FLOAT, seen_at DATETIME, PRIMARY KEY (id), FOREIGN KEY(user_id) REFERENCES users (id));
CREATE INDEX IF NOT EXISTS ix_camera_sightings_user_id ON camera_sightings (user_id);
CREATE INDEX IF NOT EXISTS ix_camera_sightings_seen_at ON camera_sightings (seen_at);
)SQL");
    // which student an event belongs to, and the meal it happened in (dining activity: eating, taking food away …)
    for (auto [col, ddl] : {std::pair<const char*, const char*>{"user_id", "INTEGER"}, {"meal_type", "VARCHAR(20)"}, {"meal_date", "DATE"}}) {
        bool have = false;
        db::each("PRAGMA table_info(ai_events)", {}, [&](const db::Row& r) { have |= r.s("name") == col; });
        if (!have) db::exec(std::string("ALTER TABLE ai_events ADD COLUMN ") + col + " " + ddl);
    }
    db::exec("CREATE INDEX IF NOT EXISTS ix_ai_events_user ON ai_events (user_id)");
    db::exec("CREATE INDEX IF NOT EXISTS ix_ai_events_meal ON ai_events (hall, meal_date, meal_type)");
}

void seed_builtin() {
    if (db::scalar_int("SELECT COUNT(id) FROM ai_models WHERE builtin = 1 AND task = 'face'") > 0) return;
    db::exec("INSERT INTO ai_models (name, task, file, format, labels, threshold, builtin, enabled, notes, file_size, created_at) "
             "VALUES (?,?,?,?,?,?,?,?,?,?,?)",
             {"Face recognition (built-in)", "face", "", "auto", "", 0.0, true, true,
              "SCRFD-10G face detection + ArcFace R50 recognition on the NPU. Identifies enrolled students; gate and dining "
              "cameras use it to log entries / exits and meal visits.",
              0, core::real_now()});
}

std::string models_dir() {
    std::string d = core::config().data_dir + "/models";
    std::error_code ec;
    fs::create_directories(d, ec);
    return d;
}

std::string events_dir() {
    std::string d = core::config().data_dir + "/events";
    std::error_code ec;
    fs::create_directories(d, ec);
    return d;
}

std::string resolve_file(const std::string& file) {
    if (!safe_name(file)) return "";
    std::error_code ec;
    for (const std::string& dir : {models_dir(), core::config().models_dir + "/custom"}) {
        std::string p = dir + "/" + file;
        if (fs::is_regular_file(p, ec)) return p;
    }
    return "";
}

// ── library ──────────────────────────────────────────────────────────────────
std::vector<Model> all_models() {
    return db::all<Model>("SELECT * FROM ai_models ORDER BY builtin DESC, name COLLATE NOCASE", {}, Model::from_row);
}

std::optional<Model> model(int64_t id) { return db::one<Model>("SELECT * FROM ai_models WHERE id = ?", {id}, Model::from_row); }

int64_t face_model_id() { return db::scalar_int("SELECT COALESCE(MIN(id), 0) FROM ai_models WHERE builtin = 1 AND task = 'face'"); }

void save(Model& m) {
    if (!m.created_at) m.created_at = core::real_now();
    if (m.id == 0) {
        db::exec("INSERT INTO ai_models (name, task, file, format, labels, threshold, builtin, enabled, notes, file_size, uploaded_by, "
                 "created_at) VALUES (?,?,?,?,?,?,?,?,?,?,?,?)",
                 {m.name, m.task, m.file, m.format, m.labels, m.threshold, m.builtin, m.enabled, m.notes, m.file_size, m.uploaded_by,
                  m.created_at});
        m.id = db::last_insert_id();
    } else {
        db::exec("UPDATE ai_models SET name=?, task=?, file=?, format=?, labels=?, threshold=?, enabled=?, notes=?, file_size=? WHERE id=?",
                 {m.name, m.task, m.file, m.format, m.labels, m.threshold, m.enabled, m.notes, m.file_size, m.id});
    }
    forget(m.id);
}

void remove(int64_t id) {
    auto m = model(id);
    if (!m || m->builtin) return;
    db::exec("DELETE FROM camera_models WHERE model_id = ?", {id});
    db::exec("DELETE FROM ai_models WHERE id = ?", {id});
    forget(id);
    // an uploaded file nobody else registered is removed with it (files copied into models/custom stay)
    if (!m->file.empty() && db::scalar_int("SELECT COUNT(id) FROM ai_models WHERE file = ?", {m->file}) == 0) {
        std::error_code ec;
        fs::remove(models_dir() + "/" + m->file, ec);
    }
}

std::vector<std::string> unregistered_files() {
    std::set<std::string> known;
    for (auto& m : all_models())
        if (!m.file.empty()) known.insert(m.file);
    std::vector<std::string> out;
    std::error_code ec;
    for (const std::string& dir : {models_dir(), core::config().models_dir + "/custom"}) {
        if (!fs::is_directory(dir, ec)) continue;
        for (auto& e : fs::directory_iterator(dir, ec)) {
            std::string f = e.path().filename().string();
            if (e.is_regular_file(ec) && safe_name(f) && model_ext(f) && !known.count(f) &&
                std::find(out.begin(), out.end(), f) == out.end())
                out.push_back(f);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<Assignment> assignments(int64_t camera_id) {
    return db::all<Assignment>(
        "SELECT a.* FROM camera_models a JOIN ai_models m ON m.id = a.model_id WHERE a.camera_id = ? ORDER BY m.name COLLATE NOCASE",
        {camera_id}, Assignment::from_row);
}

void set_assignments(int64_t camera_id, const std::vector<Assignment>& v) {
    db::Transaction tx;
    db::exec("DELETE FROM camera_models WHERE camera_id = ?", {camera_id});
    for (auto& a : v)
        db::exec("INSERT INTO camera_models (camera_id, model_id, enabled, threshold, watch_labels, interval_ms, min_hits, cooldown_s, "
                 "alert) VALUES (?,?,?,?,?,?,?,?,?)",
                 {camera_id, a.model_id, a.enabled, a.threshold ? db::Param(*a.threshold) : db::Param(), a.watch_labels,
                  static_cast<int64_t>(std::clamp(a.interval_ms, 100, 60000)), static_cast<int64_t>(std::clamp(a.min_hits, 1, 20)),
                  static_cast<int64_t>(std::clamp(a.cooldown_s, 0, 86400)), a.alert});
    tx.commit();
}

std::vector<int64_t> cameras_using(int64_t model_id) {
    std::vector<int64_t> out;
    db::each("SELECT camera_id FROM camera_models WHERE model_id = ? AND enabled = 1", {model_id},
             [&](const db::Row& r) { out.push_back(r.i("camera_id")); });
    return out;
}

// ── opened models ────────────────────────────────────────────────────────────
std::shared_ptr<vision::Detector> detector(int64_t model_id, std::string& error) {
    std::lock_guard lk(g_mu);   // opening a model takes a moment; one at a time keeps the NPU calm
    if (g_closed) {
        error = "the server is shutting down";
        return nullptr;
    }
    auto m = model(model_id);
    if (!m) {
        error = "model not found";
        return nullptr;
    }
    if (m->builtin) {
        error = "the built-in face model is not a detector";
        return nullptr;
    }
    if (!m->enabled) {
        error = "model is switched off in the library";
        return nullptr;
    }
    std::string path = resolve_file(m->file);
    if (path.empty()) {
        error = "model file '" + m->file + "' not found in data/models";
        return nullptr;
    }
    auto& c = g_cache[model_id];
    const int64_t mt = mtime_of(path);
    if (c.det && c.path == path && c.mtime == mt) return c.det;
    if (!c.det && !c.error.empty() && c.path == path && c.mtime == mt && mono() < c.retry_at) {
        error = c.error;
        return nullptr;
    }
    c = Cached{};
    c.path = path;
    c.mtime = mt;
    try {
        vision::DetectorConfig dc;
        dc.path = path;
        dc.format = m->task == "classify" ? "classify" : m->format;
        dc.num_classes = static_cast<int>(m->label_list().size());
        c.det = std::shared_ptr<vision::Detector>(vision::open_detector(dc));
        std::cout << "[ai] model " << m->name << " opened: " << c.det->summary() << std::endl;
        return c.det;
    } catch (const std::exception& e) {
        c.error = e.what();
        c.retry_at = mono() + 60;
        error = c.error;
        std::cerr << "[ai] model " << m->name << ": " << c.error << std::endl;
        return nullptr;
    }
}

void forget(int64_t model_id) {
    std::lock_guard lk(g_mu);
    g_cache.erase(model_id);
}

void shutdown() {
    std::map<int64_t, Cached> drop;
    {
        std::lock_guard lk(g_mu);
        drop.swap(g_cache);
        g_closed = true;
    }
    // destroyed here, while DXRT is alive (unless a camera thread still holds one: then it is simply never destroyed)
}

// ── events ───────────────────────────────────────────────────────────────────
int64_t record_event(const EventIn& e) {
    const auto now = core::real_now();
    const std::string cam_label = e.cam.label.value_or(e.cam.slot);
    const std::string location = e.cam.location.value_or("");
    auto meal = meals::serviceable_meal();   // meal time (± grace): the event counts for that meal
    db::exec("INSERT INTO ai_events (camera_id, hall, camera_label, location, model_id, model_name, label, count, confidence, created_at, "
             "reviewed, user_id, meal_type, meal_date) VALUES (?,?,?,?,?,?,?,?,?,?,0,?,?,?)",
             {e.cam.id, e.cam.hall, cam_label, location, e.model_id, e.model_name, e.label, static_cast<int64_t>(e.count),
              std::round(e.confidence * 1000.0) / 1000.0, now, e.user_id ? db::Param(e.user_id) : db::Param(), meal ? db::Param(*meal) : db::Param(),
              meal ? db::Param(meals::now().date) : db::Param()});
    const int64_t id = db::last_insert_id();
    if (!e.snapshot.empty()) {
        try {
            const std::string rel = core::strftime(now, "%Y-%m") + "/" + std::to_string(id) + ".jpg";
            std::error_code ec;
            fs::create_directories(events_dir() + "/" + core::strftime(now, "%Y-%m"), ec);
            cv::Mat img = e.snapshot;
            if (img.cols > 960) cv::resize(img, img, cv::Size(960, static_cast<int>(img.rows * 960.0 / img.cols)), 0, 0, cv::INTER_AREA);
            if (cv::imwrite(events_dir() + "/" + rel, img, {cv::IMWRITE_JPEG_QUALITY, 80}))
                db::exec("UPDATE ai_events SET snapshot = ? WHERE id = ?", {rel, id});
        } catch (const std::exception& ex) {
            std::cerr << "[ai] snapshot: " << ex.what() << std::endl;
        }
    }
    if (e.alert) {
        models::Alert a;
        a.hall = e.cam.hall;
        a.kind = "ai";
        a.level = "warning";
        a.title = e.label + (e.user_id ? " — " + e.student_name : std::string(" seen")) + " — " + cam_label;
        if (e.user_id) a.user_id = e.user_id;
        a.message = std::to_string(e.count) + " × " + e.label + " (" + core::fixed(e.confidence, 2) + ") by " + e.model_name +
                    (location.empty() ? "" : " at " + location);
        models::insert(a);
    }
    return id;
}

void record_sighting(const models::CameraConfig& cam, int64_t user_id, double confidence) {
    db::exec("INSERT INTO camera_sightings (camera_id, hall, location, camera_label, user_id, confidence, seen_at) VALUES (?,?,?,?,?,?,?)",
             {cam.id, cam.hall, cam.location.value_or(""), cam.label.value_or(cam.slot), user_id, confidence, core::real_now()});
}

void cleanup(int keep_days) {
    try {
        const auto cut = core::real_now() - core::TimeDelta::days(keep_days);
        std::error_code ec;
        db::each("SELECT snapshot FROM ai_events WHERE created_at < ? AND snapshot IS NOT NULL", {cut},
                 [&](const db::Row& r) { fs::remove(events_dir() + "/" + r.s("snapshot"), ec); });
        db::exec("DELETE FROM ai_events WHERE created_at < ?", {cut});
        db::each("SELECT snapshot FROM dining_visits WHERE seen_at < ? AND snapshot IS NOT NULL", {cut}, [&](const db::Row& r) {
            std::string rel = r.s(0);
            std::error_code ec;
            if (rel.find("..") == std::string::npos) fs::remove(events_dir() + "/" + rel, ec);
        });
        db::exec("UPDATE dining_visits SET snapshot = NULL WHERE seen_at < ? AND snapshot IS NOT NULL", {cut});
        db::exec("DELETE FROM camera_sightings WHERE seen_at < ?", {cut});
    } catch (const std::exception& e) {
        std::cerr << "[ai] cleanup: " << e.what() << std::endl;
    }
}

json model_json(const Model& m, bool with_status) {
    json j = {{"id", m.id},
              {"name", m.name},
              {"task", m.task},
              {"file", m.file},
              {"format", m.format},
              {"labels", m.label_list()},
              {"labels_text", m.labels},
              {"threshold", m.threshold},
              {"builtin", m.builtin},
              {"enabled", m.enabled},
              {"notes", m.notes.value_or("")},
              {"file_size", m.file_size},
              {"backend", m.backend()},
              {"cameras", cameras_using(m.id).size()}};
    if (with_status && !m.builtin) {
        std::lock_guard lk(g_mu);
        auto it = g_cache.find(m.id);
        if (it != g_cache.end()) {
            j["loaded"] = static_cast<bool>(it->second.det);
            j["error"] = it->second.error;
            if (it->second.det) {
                j["summary"] = it->second.det->summary();
                j["output"] = it->second.det->output_info();
            }
        }
        j["file_found"] = !resolve_file(m.file).empty();
    }
    return j;
}

}  // namespace ai
