// Camera setup (super admin by default): add a camera anywhere in either hall — gate entry / exit, dining, or any other
// place — and choose the AI models of each camera. Plus the camera wall: every camera of the hall on one page.
#include <algorithm>
#include <filesystem>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "core/strings.hpp"
#include "routes/routes.hpp"
#include "services/ai.hpp"
#include "services/camera.hpp"
#include "services/constants.hpp"
#include "services/permissions.hpp"
#include "services/pipelines.hpp"

namespace routes {

using namespace app;

namespace {
const std::vector<std::pair<std::string, std::string>> kPurposes = {
    {"gate_in", "Gate — entry"}, {"gate_out", "Gate — exit"}, {"counter", "Meal counter"}, {"dining", "Dining area"}, {"monitor", "Other location"}};
const std::vector<std::string> kLocations = {"Main gate", "Back gate", "Dining hall", "Kitchen", "Reading room", "Common room",
                                             "Prayer room", "Corridor", "Stairs", "Parking", "Rooftop", "Lobby", "Garden",
                                             "Gym", "Store room"};

bool valid_purpose(const std::string& p) {
    return std::any_of(kPurposes.begin(), kPurposes.end(), [&](auto& x) { return x.first == p; });
}

std::string text(const json& j, const char* key) {
    if (!j.is_object() || !j.contains(key) || j[key].is_null()) return "";
    return core::trim(j[key].is_string() ? j[key].get<std::string>() : j[key].dump());
}

bool flag(const json& j, const char* key, bool fallback) {
    if (!j.is_object() || !j.contains(key)) return fallback;
    const json& v = j[key];
    if (v.is_boolean()) return v.get<bool>();
    if (v.is_number()) return v.get<double>() != 0;
    if (v.is_string()) return !v.get<std::string>().empty() && v.get<std::string>() != "0" && v.get<std::string>() != "false";
    return fallback;
}

int num(const json& j, const char* key, int fallback) {
    if (!j.is_object() || !j.contains(key)) return fallback;
    const json& v = j[key];
    if (v.is_number()) return static_cast<int>(v.get<double>());
    if (v.is_string()) {
        try {
            return std::stoi(v.get<std::string>());
        } catch (...) {
        }
    }
    return fallback;
}

// a free slot name for a new camera of the hall
std::string new_slot(const std::string& hall) {
    int64_t n = db::scalar_int("SELECT COALESCE(MAX(id), 0) FROM camera_configs") + 1;
    while (models::camera_config(hall, "cam_" + std::to_string(n))) ++n;
    return "cam_" + std::to_string(n);
}

json camera_json(const models::CameraConfig& cc, bool editor) {
    json models_j = json::array();
    for (auto& a : ai::assignments(cc.id))
        models_j.push_back({{"model_id", a.model_id}, {"enabled", a.enabled}, {"threshold", a.threshold ? json(*a.threshold) : json(nullptr)},
                            {"watch_labels", a.watch_labels}, {"interval_ms", a.interval_ms}, {"min_hits", a.min_hits},
                            {"cooldown_s", a.cooldown_s}, {"alert", a.alert}});
    std::string url = cc.url.value_or("");
    return {{"id", cc.id},
            {"hall", cc.hall},
            {"slot", cc.slot},
            {"label", cc.label.value_or(cc.slot)},
            {"purpose", cc.purpose},
            {"location", cc.location.value_or("")},
            {"url", editor ? url : camera::mask_url(url)},
            {"url_masked", camera::mask_url(url)},
            {"has_url", !core::trim(url).empty()},
            {"enabled", cc.enabled},
            {"face_on", cc.face_on},
            {"counter_no", cc.counter_no ? json(*cc.counter_no) : json(nullptr)},
            {"sort_order", cc.sort_order},
            {"models", models_j}};
}

std::optional<models::CameraConfig> camera_for(Ctx& c, int64_t cid, const std::string& module, int level) {
    auto cc = models::camera_by_id(cid);
    if (!cc || !consts::is_hall(cc->hall)) c.abort(404);
    if (!perms::can_hall(c.me(), module, cc->hall, level)) c.abort(403);
    return cc;
}

const std::string& placeholder_jpeg(const std::string& text) {
    static std::mutex mu;
    static std::map<std::string, std::string> cache;
    std::lock_guard lk(mu);
    auto it = cache.find(text);
    if (it != cache.end()) return it->second;
    cv::Mat img(360, 640, CV_8UC3, cv::Scalar(30, 27, 24));
    int base = 0;
    cv::Size ts = cv::getTextSize(text, cv::FONT_HERSHEY_SIMPLEX, 0.9, 2, &base);
    cv::putText(img, text, cv::Point((640 - ts.width) / 2, 190), cv::FONT_HERSHEY_SIMPLEX, 0.9, cv::Scalar(150, 160, 170), 2, cv::LINE_AA);
    std::vector<uchar> buf;
    cv::imencode(".jpg", img, buf, {cv::IMWRITE_JPEG_QUALITY, 75});
    return cache[text] = std::string(buf.begin(), buf.end());
}

json live_status(const models::CameraConfig& cc) {
    json st = pipelines::status(cc.hall, cc.slot);
    json pick = {{"id", cc.id}};
    for (const char* k : {"state", "error", "warning", "fps", "gallery", "info", "always_on", "saved", "faces", "identified", "face",
                          "models", "ai_events", "detections", "started_at"})
        pick[k] = st.contains(k) ? st[k] : json(nullptr);
    if (pick["detections"].is_array() && pick["detections"].size() > 6) {
        json cut = json::array();
        for (size_t i = 0; i < 6; ++i) cut.push_back(pick["detections"][i]);
        pick["detections"] = cut;
    }
    return pick;
}
}  // namespace

void register_camsetup(App& a) {
    // ── setup page ──
    a.route("camsetup.index", "/cameras/setup", GET, perm_required("camera_setup", 1), [](Ctx& c) {
        const bool editor = perms::can(c.me(), "camera_setup", perms::EDIT);
        json halls = json::object();
        for (auto& h : perms::halls(c.me(), "camera_setup", perms::VIEW)) {
            json cams = json::array();
            for (auto& cc : models::cameras_of(h)) cams.push_back(camera_json(cc, editor && perms::can(c.me(), "cameras", perms::EDIT)));
            halls[h] = cams;
        }
        json lib = json::array();
        for (auto& m : ai::all_models()) lib.push_back(ai::model_json(m));
        json purposes = json::array();
        for (auto& [k, v] : kPurposes) purposes.push_back({{"key", k}, {"label", v}});
        json data = {{"halls", halls}, {"models", lib}, {"purposes", purposes}, {"locations", kLocations}, {"editor", editor},
                     {"url_editor", editor && perms::can(c.me(), "cameras", perms::EDIT)}, {"face_model", ai::face_model_id()}};
        return c.render("cameras/setup.html", ctx({{"data", view::from_json_text(data.dump())}, {"engine", engine_value()}}));
    });

    // add or change one camera: {id?, hall, purpose, location, label, url?, enabled, face_on, models: [...]}
    a.route("camsetup.save", "/cameras/setup/save", POST, perm_required("camera_setup", 2), [](Ctx& c) {
        json d = c.req.get_json().value_or(json::object());
        if (!d.is_object()) return Response::json({{"ok", false}, {"msg", "Bad request."}}, 400);
        const int64_t id = num(d, "id", 0);
        models::CameraConfig cc;
        bool creating = id == 0;
        if (!creating) {
            auto found = models::camera_by_id(id);
            if (!found) return Response::json({{"ok", false}, {"msg", "Camera not found."}}, 404);
            cc = *found;
            if (!c.me().can_write_hall(cc.hall)) return Response::json({{"ok", false}, {"msg", "Access denied."}}, 403);
        } else {
            cc.hall = text(d, "hall");
            if (!consts::is_hall(cc.hall) || !c.me().can_write_hall(cc.hall))
                return Response::json({{"ok", false}, {"msg", "Choose a hall you manage."}}, 400);
            cc.slot = new_slot(cc.hall);
            cc.url = "";
            cc.sort_order = db::scalar_int("SELECT COALESCE(MAX(sort_order), 0) FROM camera_configs WHERE hall = ?", {cc.hall}) + 1;
        }
        const models::CameraConfig before = cc;
        std::string purpose = text(d, "purpose");
        if (!purpose.empty()) {
            if (!valid_purpose(purpose)) return Response::json({{"ok", false}, {"msg", "Choose what the camera is for."}}, 400);
            cc.purpose = purpose;
        }
        if (cc.purpose == "counter") {   // which serving point: 1, 2 … (one camera per counter)
            int n = num(d, "counter_no", cc.counter_no ? static_cast<int>(*cc.counter_no) : 0);
            if (n < 1 || n > 9) {
                n = 1;
                while (db::scalar_int("SELECT COUNT(*) FROM camera_configs WHERE hall = ? AND purpose = 'counter' AND counter_no = ? AND id != ?",
                                      {cc.hall, n, cc.id}) > 0 && n < 9) ++n;
            }
            if (db::scalar_int("SELECT COUNT(*) FROM camera_configs WHERE hall = ? AND purpose = 'counter' AND counter_no = ? AND id != ?",
                               {cc.hall, n, cc.id}) > 0)
                return Response::json({{"ok", false}, {"msg", "Counter " + std::to_string(n) + " of this hall already has a camera."}}, 400);
            cc.counter_no = n;
        } else {
            cc.counter_no.reset();
        }
        std::string label = text(d, "label"), location = text(d, "location");
        if (core::u8_len(label) > 60 || core::u8_len(location) > 80) return Response::json({{"ok", false}, {"msg", "Name too long."}}, 400);
        if (d.contains("location")) cc.location = location;
        if (!label.empty()) cc.label = label;
        else if (creating) {
            std::string base = purpose == "counter" ? std::string("Meal Counter")
                               : location.empty() ? std::string(purpose == "dining" ? "Dining" : "Camera") : location;
            int n = 1;
            for (auto& o : models::cameras_of(cc.hall))
                if (core::starts_with(o.label.value_or(""), base)) ++n;
            if (cc.purpose == "counter" && cc.counter_no) n = static_cast<int>(*cc.counter_no);
            cc.label = base + " " + std::to_string(n);
        }
        // the URL is a camera setting: it needs the Camera settings permission too
        if (d.contains("url") && perms::can_hall(c.me(), "cameras", cc.hall, perms::EDIT)) {
            std::string url = text(d, "url");
            if (url.find("•") == std::string::npos) cc.url = url;   // a masked URL sent back unchanged keeps the saved one
        }
        cc.enabled = flag(d, "enabled", creating ? !core::trim(cc.url.value_or("")).empty() : cc.enabled);
        cc.face_on = flag(d, "face_on", cc.face_on);
        db::Transaction tx;
        if (creating) models::insert(cc);
        else models::update(cc);
        if (d.contains("models") && d["models"].is_array()) {
            std::vector<ai::Assignment> v;
            for (auto& m : d["models"]) {
                ai::Assignment as;
                as.camera_id = cc.id;
                as.model_id = num(m, "model_id", 0);
                auto mod = ai::model(as.model_id);
                if (!mod || mod->builtin) continue;   // the face model is the face_on switch
                as.enabled = flag(m, "enabled", true);
                if (m.contains("threshold") && m["threshold"].is_number()) as.threshold = std::clamp(m["threshold"].get<double>(), 0.05, 0.99);
                as.watch_labels = text(m, "watch_labels");
                as.interval_ms = num(m, "interval_ms", 500);
                as.min_hits = num(m, "min_hits", 2);
                as.cooldown_s = num(m, "cooldown_s", 60);
                as.alert = flag(m, "alert", false);
                v.push_back(as);
            }
            ai::set_assignments(cc.id, v);
        }
        tx.commit();
        // a running camera picks up the new settings now
        bool restarted = false;
        if (!creating && before.slot == cc.slot) restarted = pipelines::restart_if_running(cc.hall, cc.slot);
        if (!cc.enabled && !creating && before.enabled) pipelines::stop_slot(cc.hall, cc.slot, false);
        return Response::json({{"ok", true}, {"camera", camera_json(cc, perms::can_hall(c.me(), "cameras", cc.hall, perms::EDIT))},
                               {"restarted", restarted}, {"created", creating}});
    });

    a.route("camsetup.delete", "/cameras/setup/<int:cid>/delete", POST, perm_required("camera_setup", 2), [](Ctx& c) {
        auto cc = camera_for(c, view_int(c, "cid"), "camera_setup", perms::EDIT);
        pipelines::stop_slot(cc->hall, cc->slot, false);
        models::delete_camera(cc->id);
        return Response::json({{"ok", true}});
    });

    // new order of one hall's cameras: {"hall": "male", "ids": [3, 1, 2]}
    a.route("camsetup.move", "/cameras/setup/order", POST, perm_required("camera_setup", 2), [](Ctx& c) {
        json d = c.req.get_json().value_or(json::object());
        std::string hall = text(d, "hall");
        if (!consts::is_hall(hall) || !c.me().can_write_hall(hall) || !d.contains("ids") || !d["ids"].is_array())
            return Response::json({{"ok", false}}, 400);
        db::Transaction tx;
        int64_t n = 0;
        for (auto& v : d["ids"])
            if (v.is_number_integer()) db::exec("UPDATE camera_configs SET sort_order = ? WHERE id = ? AND hall = ?", {++n, v.get<int64_t>(), hall});
        tx.commit();
        return Response::json({{"ok", true}});
    });

    // ── camera wall ──
    a.route("cameras.live", "/cameras/live", GET, perm_required("live_view", 1), [](Ctx& c) {
        json halls = json::object();
        for (auto& h : perms::halls(c.me(), "live_view", perms::VIEW)) {
            json cams = json::array();
            for (auto& cc : models::cameras_of(h)) {
                json j = camera_json(cc, false);
                j.erase("url");
                json names = json::array();
                for (auto& a : ai::assignments(cc.id))
                    if (auto m = ai::model(a.model_id); m && a.enabled) names.push_back(m->name);
                j["model_names"] = names;
                cams.push_back(j);
            }
            halls[h] = cams;
        }
        json data = {{"halls", halls},
                     {"can_control", perms::can(c.me(), "cameras", perms::EDIT)},
                     {"can_setup", perms::can(c.me(), "camera_setup", perms::VIEW)}};
        return c.render("cameras/live.html", ctx({{"data", view::from_json_text(data.dump())}}));
    });

    a.route("cameras.live_status", "/cameras/live/status", GET, perm_required("live_view", 1), [](Ctx& c) {
        json out = json::object();
        for (auto& h : perms::halls(c.me(), "live_view", perms::VIEW))
            for (auto& cc : models::cameras_of(h)) out[std::to_string(cc.id)] = live_status(cc);
        return Response::json(out);
    });

    a.route("cameras.snap", "/cameras/c/<int:cid>/snap.jpg", GET, perm_required("live_view", 1), [](Ctx& c) {
        auto cc = camera_for(c, view_int(c, "cid"), "live_view", perms::VIEW);
        auto s = camera::get(pipelines::key_for(cc->hall, cc->slot));
        std::string body;
        if (s && s->alive()) {
            auto [jpg, seq] = s->jpeg();
            if (jpg) body = *jpg;
            else body = placeholder_jpeg("Connecting...");
        } else {
            body = placeholder_jpeg(core::trim(cc->url.value_or("")).empty() ? "No camera URL yet" : "Camera stopped");
        }
        Response r = Response::text(body, "image/jpeg");
        r.headers.emplace_back("Cache-Control", "no-store");
        return r;
    });

    a.route("cameras.live_feed", "/cameras/c/<int:cid>/feed", GET, perm_required("live_view", 1), [](Ctx& c) {
        auto cc = camera_for(c, view_int(c, "cid"), "live_view", perms::VIEW);
        Response r;
        r.stream = camera::mjpeg(pipelines::key_for(cc->hall, cc->slot));
        r.content_type = "multipart/x-mixed-replace; boundary=frame";
        r.headers = {{"Cache-Control", "no-store"}, {"X-Accel-Buffering", "no"}};
        return r;
    });

    a.route("cameras.c_start", "/cameras/c/<int:cid>/start", POST, perm_required("cameras", 2), [](Ctx& c) {
        auto cc = camera_for(c, view_int(c, "cid"), "cameras", perms::EDIT);
        auto [_, created] = pipelines::start_slot(cc->hall, cc->slot, c.me().username);
        return Response::json({{"ok", true}, {"status", created ? "started" : "already_running"}});
    });

    a.route("cameras.c_stop", "/cameras/c/<int:cid>/stop", POST, perm_required("cameras", 2), [](Ctx& c) {
        auto cc = camera_for(c, view_int(c, "cid"), "cameras", perms::EDIT);
        auto [s, was_auto] = pipelines::stop_slot(cc->hall, cc->slot);
        return Response::json({{"ok", true}, {"status", s ? "stopped" : "not_running"}, {"auto_disabled", was_auto}});
    });
}

}  // namespace routes
