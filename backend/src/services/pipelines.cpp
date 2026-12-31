#include "services/pipelines.hpp"

#include <atomic>
#include <filesystem>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <thread>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "core/config.hpp"
#include "core/strings.hpp"
#include "models/models.hpp"
#include "services/ai.hpp"
#include "services/constants.hpp"
#include "services/meals.hpp"
#include "services/movement.hpp"
#include "services/streams.hpp"

namespace pipelines {

using camera::DetEvent;
using camera::EventResult;
using json = nlohmann::json;

namespace {
std::atomic<int> g_rearm{-1};

double mono() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

std::function<std::shared_ptr<face::Gallery>()> gallery_fn(const std::string& hall) {
    return [hall] { return face::build_gallery(hall); };
}

// gate_in / gate_out → movement log saved at once (+ late-night alert after curfew)
std::function<EventResult(const DetEvent&)> gate_handler(const std::string& hall, const std::string& direction,
                                                         const std::string& started_by, std::vector<std::string> others) {
    return [hall, direction, started_by, others](const DetEvent& det) -> EventResult {
        auto user = models::user_by_id(det.user_id);
        if (!user || !user->is_active) return {"Inactive student — not logged", "warn", false};
        auto last = db::one<models::MovementLog>(
            "SELECT * FROM movement_logs WHERE user_id = ? AND hall = ? ORDER BY timestamp DESC LIMIT 1", {user->id, hall},
            models::MovementLog::from_row);
        if (last && last->direction == direction && (det.at - last->timestamp).total_seconds() < gate_rearm_seconds())
            // same passage seen again (e.g. after a restart, or by a second camera)
            return {std::string(direction == "in" ? "Entry" : "Exit") + " already logged " + core::strftime(last->timestamp, "%H:%M"),
                    "muted", false};
        movement::add_log(*user, hall, direction, det.at, det.confidence, "face", started_by);
        for (auto& other : others) camera::rearm(other, det.user_id);   // passing a camera of the other direction starts a new passage
        return {direction == "in" ? "Entry saved" : "Exit saved", "ok", true};
    };
}

// dining_1 … 4 → dining visit for the current meal window
std::function<std::optional<camera::Epoch>()> dining_epoch() {
    return []() -> std::optional<camera::Epoch> {
        auto m = meals::serviceable_meal();
        return camera::Epoch{meals::now().date, m.value_or("")};
    };
}

std::string dining_label(const std::optional<camera::Epoch>& epoch) {
    if (!epoch) return "checking schedule";
    return epoch->second.empty() ? "outside meal time" : core::upper(consts::meal(epoch->second)->label);
}

// a student seen in the dining hall with the meal OFF: keep the frame (data/events/dining/YYYY-MM/v<id>.jpg)
void save_visit_snapshot(int64_t visit_id, const cv::Mat& frame) {
    try {
        namespace fs = std::filesystem;
        const auto now = core::real_now();
        const std::string rel = "dining/" + core::strftime(now, "%Y-%m") + "/v" + std::to_string(visit_id) + ".jpg";
        std::error_code ec;
        fs::create_directories(ai::events_dir() + "/dining/" + core::strftime(now, "%Y-%m"), ec);
        cv::Mat img = frame;
        if (img.cols > 1280) cv::resize(img, img, cv::Size(1280, static_cast<int>(img.rows * 1280.0 / img.cols)), 0, 0, cv::INTER_AREA);
        if (cv::imwrite(ai::events_dir() + "/" + rel, img, {cv::IMWRITE_JPEG_QUALITY, 82}))
            db::exec("UPDATE dining_visits SET snapshot = ? WHERE id = ?", {rel, visit_id});
    } catch (const std::exception& e) {
        std::cerr << "[dining] snapshot: " << e.what() << std::endl;
    }
}

std::function<EventResult(const DetEvent&)> dining_handler(const std::string& cam_label) {
    return [cam_label](const DetEvent& det) -> EventResult {
        if (!det.epoch || det.epoch->second.empty()) return {"Outside meal time — not recorded", "muted", false};
        const auto& [d, meal] = *det.epoch;
        auto p = models::profile_by_user(det.user_id);
        if (!p) return {"Student not found", "warn", false};
        auto [visit, created] = meals::record_visit(*p, d, meal, cam_label, det.confidence, det.at);
        if (created && !visit.entitled && !det.frame.empty()) save_visit_snapshot(visit.id, det.frame);   // evidence for the hall office
        std::string label = consts::meal(meal)->label;
        if (!visit.entitled)
            return {created ? "NO MEAL — came to " + label + " without meal" : "NO MEAL (already flagged)", "bad", created};
        return {created ? label + ": meal ON ✓" : label + ": seen earlier", created ? "ok" : "muted", created};
    };
}

// any other place: a recognised student seen there (one row per visit; a new visit after 5 minutes away)
std::function<EventResult(const DetEvent&)> monitor_handler(const models::CameraConfig& cam) {
    return [cam](const DetEvent& det) -> EventResult {
        auto user = models::user_by_id(det.user_id);
        if (!user || !user->is_active) return {"Inactive student", "warn", false};
        ai::record_sighting(cam, det.user_id, det.confidence);
        return {"Seen at " + cam.location.value_or(cam.label.value_or("this camera")), "ok", true};
    };
}

// ON / OFF of a recognised student for the meal the dining area serves now (box labels). Cached per camera:
// a student's choice is read again after 20 s, everything is dropped when the meal changes.
std::function<int(int64_t)> meal_tag_fn() {
    struct Cache {
        std::mutex mu;
        std::string meal_key;
        std::map<int64_t, std::pair<int, double>> v;
    };
    auto cache = std::make_shared<Cache>();
    return [cache](int64_t uid) -> int {
        auto meal = meals::counter_meal();
        if (!meal) return -1;
        const auto today = meals::now().date;
        const std::string key = today.iso() + "|" + *meal;
        const double now = mono();
        std::lock_guard lk(cache->mu);
        if (cache->meal_key != key) {
            cache->v.clear();
            cache->meal_key = key;
        }
        auto it = cache->v.find(uid);
        if (it != cache->v.end() && now - it->second.second < 20) return it->second.first;
        auto p = models::profile_by_user(uid);
        int st = p && p->meal_enabled && meals::has_meal_on(uid, today, *meal) ? 1 : 0;
        cache->v[uid] = {st, now};
        return st;
    };
}

std::mutex g_sup_mu;
std::condition_variable g_sup_cv;
bool g_sup_running = false, g_sup_stop = false;
std::thread g_sup_thread;
}  // namespace

int gate_rearm_seconds() {
    int v = g_rearm.load();
    return v >= 0 ? v : core::config().gate_rearm_seconds;
}
void set_gate_rearm_seconds(int s) { g_rearm = s; }

std::string key_for(const std::string& hall, const std::string& slot) { return hall + ":" + slot; }

std::string sub_url(const models::CameraConfig& c) {
    std::string typed = core::trim(c.sub_url.value_or(""));
    return typed.empty() ? streams::urls(core::trim(c.url.value_or(""))).sub : typed;
}

std::string source_url(const models::CameraConfig& c) {
    std::string url = core::trim(c.url.value_or(""));
    if (c.stream == "sub" && !url.empty()) {
        std::string sub = sub_url(c);
        if (!sub.empty()) return sub;
    }
    return streams::urls(url).main;
}

int auto_width(const models::CameraConfig& c) {
    return c.is_gate() ? core::config().max_width_gate : core::config().max_width_dining;
}

std::optional<models::StreamInfo> known_stream(const std::string& url) { return models::stream_info(camera::mask_url(url)); }

void remember_stream(const std::string& url, int w, int h, const std::string& info) {
    if (w <= 0 || h <= 0) return;
    auto words = core::split_ws(info);
    models::save_stream_info(camera::mask_url(url), {w, h, words.empty() ? "" : words[0]});
}

std::pair<std::shared_ptr<camera::Session>, bool> start_slot(const std::string& hall, const std::string& slot,
                                                             const std::string& started_by, bool auto_start) {
    const auto& cfg = core::config();
    auto cc = models::camera_config(hall, slot);
    std::string url = cc ? source_url(*cc) : "";
    std::string cam_label = cc && cc->label && !cc->label->empty() ? *cc->label : slot;
    camera::Options o;
    o.key = key_for(hall, slot);
    o.hall = hall;
    o.slot = slot;
    o.url = url;
    o.gallery_fn = gallery_fn(hall);
    o.threshold = face::threshold();
    o.auto_start = auto_start;
    o.started_by = started_by;
    std::string short_name = consts::hall(hall)->short_name;
    const std::string purpose = cc ? cc->purpose : models::purpose_of_slot(slot);
    if (purpose == "gate_in" || purpose == "gate_out") {
        std::string direction = purpose == "gate_in" ? "in" : "out";
        std::string place = cc && cc->location && !cc->location->empty() ? " · " + *cc->location : "";
        o.label = std::string(direction == "in" ? "ENTRY" : "EXIT") + place + " | " + short_name;
        // Entry and exit on one camera (its main or sub stream) would log every student IN and OUT in turn:
        // each gate camera re-arms the cameras of the other direction
        std::vector<std::string> others;
        for (auto& oc : models::cameras_of(hall, direction == "in" ? "gate_out" : "gate_in")) {
            others.push_back(key_for(hall, oc.slot));
            std::string other_url = source_url(oc);
            if (!url.empty() && !other_url.empty() && streams::urls(other_url).main == streams::urls(url).main)
                o.config_error = "Gate entry and exit use the same camera — every student would be logged IN and OUT "
                                 "over and over. Give each gate direction its own camera.";
        }
        o.on_event = gate_handler(hall, direction, started_by, others);
        o.det_size = cfg.det_size_gate;
        o.max_width = cfg.max_width_gate;
        o.rearm_seconds = gate_rearm_seconds();
    } else if (purpose == "dining" || purpose == "counter") {   // dining area: meal visits; counters also feed the counter screens
        o.label = cam_label + " | " + short_name;
        if (purpose == "counter" && cc && cc->counter_no && cam_label.find("ounter") == std::string::npos)
            o.label = "Counter " + std::to_string(*cc->counter_no) + " | " + o.label;
        o.on_event = dining_handler(cam_label);
        o.det_size = cfg.det_size_dining;
        o.max_width = cfg.max_width_dining;
        o.epoch_fn = dining_epoch();
        o.epoch_label = dining_label;
        o.meal_tag = meal_tag_fn();
    } else {   // any other place
        std::string place = cc && cc->location && !cc->location->empty() ? *cc->location : cam_label;
        o.label = place + " | " + short_name;
        if (cc) o.on_event = monitor_handler(*cc);
        o.det_size = cfg.det_size_dining;
        o.max_width = cfg.max_width_dining;
        o.rearm_seconds = 300;
    }
    if (cc) {
        o.face = cc->face_on;
        // custom AI models of this camera
        for (auto& a : ai::assignments(cc->id)) {
            if (!a.enabled) continue;
            auto m = ai::model(a.model_id);
            if (!m || m->builtin || !m->enabled) continue;
            camera::ModelTask t;
            t.model_id = m->id;
            t.name = m->name;
            t.labels = m->label_list();
            t.watch = a.watch_list();
            t.threshold = static_cast<float>(a.threshold.value_or(m->threshold));
            t.interval_s = a.interval_ms / 1000.0;
            t.min_hits = a.min_hits;
            t.cooldown_s = a.cooldown_s;
            t.alert = a.alert;
            const int64_t mid = m->id;
            t.open = [mid](std::string& err) { return ai::detector(mid, err); };
            o.models.push_back(std::move(t));
        }
        const models::CameraConfig cam = *cc;
        o.on_model_event = [cam](const camera::ModelEvent& ev) {
            ai::EventIn e;
            e.cam = cam;
            e.model_id = ev.model_id;
            e.model_name = ev.model_name;
            e.label = ev.label;
            e.count = ev.count;
            e.confidence = ev.confidence;
            e.snapshot = ev.snapshot;
            e.alert = ev.alert;
            e.user_id = ev.user_id;
            e.student_name = ev.student_name;
            ai::record_event(e);
        };
    }
    if (auto r = streams::parse_resolution(cc ? cc->resolution.value_or("") : "")) {
        o.width = r->first;
        o.height = r->second;
        o.max_width = r->first;
    }
    o.on_source = [url](int w, int h, const std::string& info) { remember_stream(url, w, h, info); };
    return camera::start(std::move(o));
}

std::pair<std::shared_ptr<camera::Session>, bool> stop_slot(const std::string& hall, const std::string& slot, bool disable_auto) {
    bool was_auto = false;
    if (disable_auto) {
        auto cc = models::camera_config(hall, slot);
        if (cc && cc->enabled) {
            cc->enabled = false;
            models::update(*cc);
            was_auto = true;
        }
    }
    return {camera::stop(key_for(hall, slot)), was_auto};
}

bool restart_if_running(const std::string& hall, const std::string& slot) {
    auto s = camera::get(key_for(hall, slot));
    if (s && s->alive()) {
        std::string by = s->started_by();
        bool a = s->auto_start();
        camera::stop(s->key());
        start_slot(hall, slot, by, a);
        return true;
    }
    return false;
}

json status(const std::string& hall, const std::string& slot) {
    auto s = camera::get(key_for(hall, slot));
    auto cc = models::camera_config(hall, slot);
    json base = {{"always_on", cc && cc->enabled}, {"configured_source", camera::mask_url(cc ? source_url(*cc) : "")}};
    if (!s) {
        base.update({{"running", false}, {"state", "stopped"}, {"connecting", false}, {"error", nullptr},
                     {"detections", json::array()}, {"source", nullptr}});
        return base;
    }
    base.update(s->status());
    return base;
}

void supervise_once(std::map<std::string, Backoff>& state) {
    double now = mono();
    std::map<std::string, models::CameraConfig> wanted;
    for (auto& c : db::all<models::CameraConfig>("SELECT * FROM camera_configs WHERE enabled = 1", {}, models::CameraConfig::from_row))
        if (consts::is_hall(c.hall)) wanted[key_for(c.hall, c.slot)] = c;
    for (auto& [key, c] : wanted) {
        auto s = camera::get(key);
        auto& st = state[key];
        if (s && s->alive()) {
            if (s->state() == "live" && (core::real_now() - s->started_at()).total_seconds() > 120) st.delay = 10;   // healthy again
            continue;
        }
        if (now < st.next) continue;
        std::cout << "[supervisor] starting " << key;
        if (s && !s->error().empty()) std::cout << " (last error: " << s->error() << ")";
        std::cout << std::endl;
        start_slot(c.hall, c.slot, "auto", true);
        st.next = now + st.delay;
        st.delay = std::min(st.delay * 2, 300.0);   // 10 s → 20 s → … → 5 min between retries
    }
    for (auto& [key, s] : camera::sessions())
        if (s->auto_start() && !wanted.count(key)) camera::stop(key);
}

void start_supervisor(int interval_s) {
    std::lock_guard lk(g_sup_mu);
    if (g_sup_running) return;
    g_sup_running = true;
    g_sup_stop = false;
    g_sup_thread = std::thread([interval_s] {
        std::map<std::string, Backoff> state;
        std::unique_lock lk(g_sup_mu);
        g_sup_cv.wait_for(lk, std::chrono::seconds(2), [] { return g_sup_stop; });
        while (!g_sup_stop) {
            lk.unlock();
            try {
                supervise_once(state);
            } catch (const std::exception& e) {
                std::cerr << "[supervisor] " << e.what() << std::endl;
            }
            lk.lock();
            g_sup_cv.wait_for(lk, std::chrono::seconds(interval_s), [] { return g_sup_stop; });
        }
    });
}

void stop_supervisor() {
    {
        std::lock_guard lk(g_sup_mu);
        if (!g_sup_running) return;
        g_sup_stop = true;
    }
    g_sup_cv.notify_all();
    if (g_sup_thread.joinable()) g_sup_thread.join();
    std::lock_guard lk(g_sup_mu);
    g_sup_running = false;
}

}  // namespace pipelines
