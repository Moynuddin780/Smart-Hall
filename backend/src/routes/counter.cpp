// Meal counter screens and the dining live view.
//
// Each hall has two serving points (counters) with a camera and a big monitor each. The monitor runs
// /counter/<hall>/<n>: the camera of counter n recognises the students in front of it, and the screen shows the
// nearest one (the biggest face) — photo, details and, in large letters, whether the meal is ON or OFF (or already
// served). The meal server confirms with "Serve"; a manual search with an on-screen keyboard covers students
// the camera does not catch. /counter/live shows the dining-area cameras with every recognised student boxed:
// name · meal ID · ON (white) / OFF (red).
#include <filesystem>
#include <set>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "core/strings.hpp"
#include "routes/routes.hpp"
#include "services/ai.hpp"
#include "services/camera.hpp"
#include "services/constants.hpp"
#include "services/meals.hpp"
#include "services/permissions.hpp"
#include "services/pipelines.hpp"

namespace routes {

using namespace app;
using models::StudentProfile;

namespace {
const auto kUndoWindow = core::TimeDelta::minutes(15);

bool may_open(const models::User& u, const std::string& hall) {
    return perms::can_hall(u, "service", hall, perms::VIEW) || perms::can_hall(u, "dining_cams", hall, perms::VIEW);
}

std::string hall_arg_of(Ctx& c) {
    std::string hall = c.req.view_args.count("hall") ? c.req.view_args["hall"] : c.req.args.get("hall");
    if (hall.empty())
        for (auto& h : c.me().readable_halls())
            if (may_open(c.me(), h)) {
                hall = h;
                break;
            }
    if (!consts::is_hall(hall)) c.abort(404);
    if (!may_open(c.me(), hall)) c.abort(403);
    return hall;
}

int counter_arg(Ctx& c) {
    int64_t n = view_int(c, "n");
    if (n < 1 || n > 9) c.abort(404);
    return static_cast<int>(n);
}

std::vector<models::CameraConfig> counters_of(const std::string& hall) {
    auto v = models::cameras_of(hall, "counter");
    std::stable_sort(v.begin(), v.end(), [](const models::CameraConfig& a, const models::CameraConfig& b) {
        return a.counter_no.value_or(99) < b.counter_no.value_or(99);
    });
    return v;
}

std::optional<models::CameraConfig> counter_camera(const std::string& hall, int n) {
    for (auto& c : counters_of(hall))
        if (c.counter_no && *c.counter_no == n) return c;
    return std::nullopt;
}

std::vector<models::CameraConfig> dining_area_cameras(const std::string& hall) {
    auto v = counters_of(hall);
    for (auto& c : models::cameras_of(hall, "dining")) v.push_back(c);
    return v;
}

std::string camera_state(const models::CameraConfig& cc) {
    auto s = camera::get(pipelines::key_for(cc.hall, cc.slot));
    if (s) return s->state();
    return core::trim(cc.url.value_or("")).empty() ? "no_url" : "stopped";
}

json meal_json(const std::optional<std::string>& meal) {
    if (!meal) return nullptr;
    const auto* m = consts::meal(*meal);
    std::string range;
    for (auto& w : meals::get_schedule())
        if (w.key == *meal) range = core::strftime(w.start, "%I:%M %p") + " – " + core::strftime(w.end, "%I:%M %p");
    return {{"key", *meal}, {"label", m->label}, {"emoji", m->emoji}, {"range", range}, {"serving", meals::serviceable_meal() == meal}};
}

// what the counter screen shows about one resident for the meal of the counter
json person(Ctx& c, const StudentProfile& p, const std::optional<std::string>& meal) {
    auto u = obj::cached_user(p.user_id);
    auto opt = [](const models::OptStr& s) { return s && !s->empty() ? *s : std::string(); };
    json j = {{"id", p.id},
              {"user_id", p.user_id},
              {"name", u ? u->full_name : ""},
              {"meal_id", p.meal_id},
              {"student_id", p.student_id},
              {"room", opt(p.room_no)},
              {"department", opt(p.department)},
              {"faculty", core::replace_all(opt(p.faculty), "Faculty of ", "")},
              {"batch", opt(p.batch)},
              {"blood_group", opt(p.blood_group)},
              {"teacher", u && u->is_teacher()},
              {"designation", u ? u->designation.value_or("") : ""},
              {"photo", c.url_for("main.user_photo", {{"user_id", std::to_string(p.user_id)}})},
              {"status", "none"}};
    if (!meal) return j;
    auto st = meals::student_meal_state(p, core::now().date, *meal);
    std::string status = !st.dining_enabled ? "suspended" : st.record ? "served" : st.meal_on ? "on" : "off";
    j["status"] = status;
    j["meal_on"] = st.meal_on;
    if (st.record) {
        j["served_at"] = st.record->served_at ? core::strftime(*st.record->served_at, "%I:%M %p") : "";
        j["served_extra"] = !st.record->entitled;
        j["record_id"] = st.record->id;
        std::string by;
        if (st.record->served_by) {
            if (auto su = obj::cached_user(*st.record->served_by)) by = su->full_name;
        } else if (st.record->method && *st.record->method == "camera") {
            by = "Camera";
        }
        j["served_by"] = by;
        j["served_mine"] = st.record->served_by && *st.record->served_by == c.me().id;
    }
    if (st.visit && st.visit->seen_at) j["seen_at"] = core::strftime(*st.visit->seen_at, "%I:%M %p");
    return j;
}

json stats_json(const std::string& hall, const std::optional<std::string>& meal) {
    if (!meal) return nullptr;
    auto s = meals::day_summary(hall, core::now().date);
    const auto& m = s.meal(*meal);
    return {{"planned", m.planned}, {"served", m.served}, {"remaining", m.remaining}, {"extra", m.extra}, {"teachers", m.teachers}};
}

const std::string& placeholder(const std::string& text) {
    static std::mutex mu;
    static std::map<std::string, std::string> cache;
    std::lock_guard lk(mu);
    auto it = cache.find(text);
    if (it != cache.end()) return it->second;
    cv::Mat img(360, 640, CV_8UC3, cv::Scalar(36, 28, 20));
    int base = 0;
    cv::Size ts = cv::getTextSize(text, cv::FONT_HERSHEY_SIMPLEX, 0.9, 2, &base);
    cv::putText(img, text, cv::Point((640 - ts.width) / 2, 190), cv::FONT_HERSHEY_SIMPLEX, 0.9, cv::Scalar(170, 175, 185), 2, cv::LINE_AA);
    std::vector<uchar> buf;
    cv::imencode(".jpg", img, buf, {cv::IMWRITE_JPEG_QUALITY, 75});
    return cache[text] = std::string(buf.begin(), buf.end());
}

// live faces of a dining-area camera → recognised residents (nearest first) + how many unknown / too far
struct Seen {
    json people = json::array();
    int unknown = 0, far = 0;
    std::string state;
    double fps = 0;
};

Seen seen_by(Ctx& c, const models::CameraConfig& cc, const std::optional<std::string>& meal, size_t limit) {
    Seen out;
    out.state = camera_state(cc);
    auto s = camera::get(pipelines::key_for(cc.hall, cc.slot));
    if (!s || !s->alive()) return out;
    auto v = s->live();
    out.state = v.state;
    auto st = s->status();
    out.fps = st.value("fps", 0.0);
    if (v.state != "live" || v.age_s > 3.0) return out;   // nothing analysed lately: show nobody rather than an old face
    for (auto& f : v.faces) {
        if (!f.user_id) {
            (f.far ? out.far : out.unknown) += 1;
            continue;
        }
        if (out.people.size() >= limit) continue;
        auto p = obj::cached_profile_of(f.user_id);
        if (!p || p->hall != cc.hall) continue;
        json j = person(c, *p, meal);
        j["size"] = v.height > 0 ? std::round(static_cast<double>(f.h) / v.height * 1000.0) / 1000.0 : 0.0;
        j["score"] = std::round(f.score * 100.0) / 100.0;
        j["camera"] = cc.label.value_or(cc.slot);
        out.people.push_back(j);
    }
    return out;
}
bool may_watch(const models::User& u, const std::string& hall) {
    return perms::can_hall(u, "dining_cams", hall, perms::VIEW) || perms::can_hall(u, "meals", hall, perms::VIEW);
}

Response snap_file(Ctx& c, const std::string& rel) {
    if (rel.empty() || rel.find("..") != std::string::npos) c.abort(404);
    std::string path = ai::events_dir() + "/" + rel;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) c.abort(404);
    auto r = Response::file(path, "", false, -1);
    r.headers.emplace_back("Cache-Control", "private, max-age=3600");
    return r;
}
}  // namespace

void register_counter(App& a) {
    // the counters of the halls this user serves, with links to their screens
    a.route("counter.index", "/counter/", GET, perm_any({"service", "dining_cams"}, 1), [](Ctx& c) {
        Value::List halls;
        for (auto& h : c.me().readable_halls()) {
            if (!may_open(c.me(), h)) continue;
            Value::List cams;
            for (auto& cc : counters_of(h))
                cams.push_back(view::Dict::make({{"cam", obj::camera(cc)}, {"state", Value(camera_state(cc))}}));
            Value::List area;
            for (auto& cc : models::cameras_of(h, "dining"))
                area.push_back(view::Dict::make({{"cam", obj::camera(cc)}, {"state", Value(camera_state(cc))}}));
            halls.push_back(view::Dict::make({{"hall", Value(h)}, {"counters", Value(std::move(cams))}, {"area", Value(std::move(area))}}));
        }
        auto meal = meals::counter_meal();
        return c.render("counter/index.html", ctx({{"halls", Value(std::move(halls))}, {"meal", Value(meal)},
                                                  {"serving", Value(meals::serviceable_meal() == meal && meal.has_value())}}));
    });

    // the big screen at counter n (full screen, touch friendly)
    a.route("counter.screen", "/counter/<hall>/<int:n>", GET, perm_any({"service", "dining_cams"}, 1), [](Ctx& c) {
        std::string hall = hall_arg_of(c);
        int n = counter_arg(c);
        auto cam = counter_camera(hall, n);
        Value::List list;
        for (auto& cc : counters_of(hall))
            if (cc.counter_no) list.push_back(Value(*cc.counter_no));
        return c.render("counter/screen.html", ctx({{"hall", Value(hall)},
                                                   {"n", Value(static_cast<int64_t>(n))},
                                                   {"cam", cam ? obj::camera(*cam) : Value::none()},
                                                   {"counters", Value(std::move(list))},
                                                   {"can_serve", Value(perms::can_hall(c.me(), "service", hall, perms::EDIT))}}));
    });

    // what the screen shows now: polled about twice a second
    a.route("counter.state", "/counter/<hall>/<int:n>/state", GET, perm_any({"service", "dining_cams"}, 1), [](Ctx& c) {
        std::string hall = hall_arg_of(c);
        int n = counter_arg(c);
        auto meal = meals::counter_meal();
        auto cam = counter_camera(hall, n);
        json cam_j = nullptr;
        Seen seen;
        if (cam) {
            seen = seen_by(c, *cam, meal, 6);
            cam_j = {{"id", cam->id}, {"label", cam->label.value_or(cam->slot)}, {"state", seen.state}, {"fps", seen.fps},
                     {"face_on", cam->face_on}, {"feed", c.url_for("counter.feed", {{"cid", std::to_string(cam->id)}})}};
        }
        auto today = core::now().date;
        auto sess = meal ? meals::open_session(hall, today, *meal) : std::nullopt;
        bool serving = meal && meals::serviceable_meal() == meal;
        bool editor = perms::can_hall(c.me(), "service", hall, perms::EDIT);
        return Response::json({{"ok", true},
                               {"time", core::strftime(core::now(), "%I:%M:%S %p")},
                               {"meal", meal_json(meal)},
                               {"session_open", sess && sess->is_open()},
                               {"can_serve", editor},
                               {"can_start", editor && serving && !(sess && sess->is_open())},
                               {"camera", cam_j},
                               {"people", seen.people},
                               {"unknown", seen.unknown},
                               {"far", seen.far},
                               {"stats", stats_json(hall, meal)}});
    });

    a.route("counter.lookup", "/counter/<hall>/<int:n>/lookup", GET, perm_any({"service", "dining_cams"}, 1), [](Ctx& c) {
        std::string hall = hall_arg_of(c);
        counter_arg(c);
        auto meal = meals::counter_meal();
        json out = json::array();
        for (auto& p : meals::find_students(hall, c.req.args.get("q"), 8)) out.push_back(person(c, p, meal));
        return Response::json({{"ok", true}, {"results", out}});
    });

    a.route("counter.start", "/counter/<hall>/<int:n>/start", POST, perm_required("service", 2), [](Ctx& c) {
        std::string hall = hall_arg_of(c);
        counter_arg(c);
        if (!perms::can_hall(c.me(), "service", hall, perms::EDIT)) c.abort(403);
        auto meal = meals::serviceable_meal();
        if (!meal) return Response::json({{"ok", false}, {"msg", "It is not meal time now."}}, 409);
        meals::start_session(hall, *meal, c.me().id);
        return Response::json({{"ok", true}, {"msg", consts::meal(*meal)->label + " started."}});
    });

    a.route("counter.serve", "/counter/<hall>/<int:n>/serve", POST, perm_required("service", 2), [](Ctx& c) {
        std::string hall = hall_arg_of(c);
        int n = counter_arg(c);
        if (!perms::can_hall(c.me(), "service", hall, perms::EDIT)) c.abort(403);
        auto meal = meals::serviceable_meal();
        if (!meal) return Response::json({{"ok", false}, {"msg", "It is not meal time now."}}, 409);
        auto s = meals::open_session(hall, core::now().date, *meal);
        if (!s || !s->is_open())
            return Response::json({{"ok", false}, {"msg", consts::meal(*meal)->label + " has not been started yet."}, {"need_start", true}}, 409);
        json data = c.req.get_json().value_or(json::object());
        if (!data.is_object()) data = json::object();
        int64_t pid = data.contains("profile_id") && data["profile_id"].is_number_integer() ? data["profile_id"].get<int64_t>() : 0;
        auto p = models::profile_by_id(pid);
        auto u = p ? models::user_by_id(p->user_id) : std::nullopt;
        if (!p || p->hall != hall || !u || !u->is_active) return Response::json({{"ok", false}, {"msg", "Not found in this hall."}}, 404);
        bool extra = data.contains("extra") && data["extra"].is_boolean() && data["extra"].get<bool>();
        bool camera = data.contains("camera") && data["camera"].is_boolean() && data["camera"].get<bool>();
        auto res = meals::record_meal(*p, core::now().date, *meal, c.me().id, "counter", extra, std::nullopt, std::nullopt,
                                      "Counter " + std::to_string(n) + (camera ? " · picked by the camera" : ""));
        if (!res.created)
            return Response::json({{"ok", false}, {"msg", res.msg}, {"person", person(c, *p, meal)}, {"stats", stats_json(hall, meal)}}, 409);
        return Response::json({{"ok", true}, {"msg", u->full_name + " — served."}, {"person", person(c, *p, meal)},
                               {"record_id", res.record->id}, {"stats", stats_json(hall, meal)}});
    });

    a.route("counter.undo", "/counter/<hall>/<int:n>/undo/<int:rid>", POST, perm_required("service", 2), [](Ctx& c) {
        std::string hall = hall_arg_of(c);
        counter_arg(c);
        if (!perms::can_hall(c.me(), "service", hall, perms::EDIT)) c.abort(403);
        auto r = db::one<models::MealRecord>("SELECT * FROM meal_records WHERE id = ?", {view_int(c, "rid")}, models::MealRecord::from_row);
        if (!r || r->hall != hall || r->date != core::now().date) return Response::json({{"ok", false}, {"msg", "Record not found."}}, 404);
        if (c.me().role == "distributor" &&
            (r->served_by != c.me().id || core::real_now() - r->served_at.value_or(core::DateTime{}) > kUndoWindow))
            return Response::json({{"ok", false}, {"msg", "You can undo only your own marks within 15 minutes."}}, 403);
        db::exec("DELETE FROM meal_records WHERE id = ?", {r->id});
        return Response::json({{"ok", true}, {"stats", stats_json(hall, std::optional<std::string>(r->meal_type))}});
    });

    // live MJPEG of a dining-area camera with the ON / OFF boxes (a still picture while the camera is not running)
    a.route("counter.feed", "/counter/feed/<int:cid>", GET, perm_any({"service", "dining_cams"}, 1), [](Ctx& c) {
        auto cc = models::camera_by_id(view_int(c, "cid"));
        if (!cc || !cc->is_dining_area() || !consts::is_hall(cc->hall)) c.abort(404);
        if (!may_open(c.me(), cc->hall)) c.abort(403);
        auto s = camera::get(pipelines::key_for(cc->hall, cc->slot));
        if (!s || !s->alive()) {
            Response r = Response::text(placeholder(core::trim(cc->url.value_or("")).empty() ? "No camera URL yet" : "Camera stopped"),
                                        "image/jpeg");
            r.headers.emplace_back("Cache-Control", "no-store");
            return r;
        }
        Response r;
        r.stream = camera::mjpeg(s->key());
        r.content_type = "multipart/x-mixed-replace; boundary=frame";
        r.headers = {{"Cache-Control", "no-store"}, {"X-Accel-Buffering", "no"}};
        return r;
    });

    // dining live: every dining-area camera of the hall with its boxes, and who is in view
    a.route("counter.live", "/counter/live", GET, perm_any({"service", "dining_cams"}, 1), [](Ctx& c) {
        std::string hall = hall_arg_of(c);
        Value::List cams;
        for (auto& cc : dining_area_cameras(hall)) cams.push_back(obj::camera(cc));
        Value::List halls;
        for (auto& h : c.me().readable_halls())
            if (may_open(c.me(), h)) halls.push_back(Value(h));
        return c.render("counter/live.html", ctx({{"hall", Value(hall)}, {"cams", Value(std::move(cams))}, {"halls", Value(std::move(halls))},
                                                 {"can_control", Value(perms::can_hall(c.me(), "dining_cams", hall, perms::EDIT))}}));
    });

    a.route("counter.live_state", "/counter/live/state", GET, perm_any({"service", "dining_cams"}, 1), [](Ctx& c) {
        std::string hall = hall_arg_of(c);
        auto meal = meals::counter_meal();
        json cams = json::array();
        json everyone = json::array();
        std::set<int64_t> listed;
        int on = 0, off = 0, unknown = 0;
        for (auto& cc : dining_area_cameras(hall)) {
            auto seen = seen_by(c, cc, meal, 30);
            for (auto& p : seen.people) {
                int64_t uid = p["user_id"].get<int64_t>();
                if (!listed.insert(uid).second) continue;
                std::string st = p["status"].get<std::string>();
                if (st == "off" || st == "suspended") ++off;
                else if (st == "on" || st == "served") ++on;
                everyone.push_back(p);
            }
            unknown += seen.unknown;
            cams.push_back({{"id", cc.id}, {"label", cc.label.value_or(cc.slot)}, {"purpose", cc.purpose},
                            {"counter_no", cc.counter_no ? json(*cc.counter_no) : json(nullptr)}, {"state", seen.state}, {"fps", seen.fps},
                            {"in_view", seen.people.size()}, {"unknown", seen.unknown}});
        }
        int64_t no_meal = meal ? db::scalar_int("SELECT COUNT(id) FROM dining_visits WHERE hall = ? AND date = ? AND meal_type = ? AND entitled = 0",
                                                {hall, core::now().date, *meal}) : 0;
        return Response::json({{"ok", true}, {"time", core::strftime(core::now(), "%I:%M:%S %p")}, {"meal", meal_json(meal)}, {"no_meal", no_meal},
                               {"cameras", cams}, {"people", everyone}, {"on", on}, {"off", off}, {"unknown", unknown},
                               {"stats", stats_json(hall, meal)}});
    });

    // dining watch: for one meal, who came to the dining hall with the meal OFF (with the camera's picture) and what the
    // dining cameras' AI models saw each recognised student do (eating, taking food away …)
    a.route("counter.watch", "/counter/watch", GET, perm_any({"dining_cams", "meals"}, 1), [](Ctx& c) {
        std::vector<std::string> halls;
        for (auto& h : c.me().readable_halls())
            if (may_watch(c.me(), h)) halls.push_back(h);
        if (halls.empty()) c.abort(403);
        std::string hall = c.req.args.get("hall");
        if (!contains(halls, hall)) hall = halls.front();
        auto date = core::Date::parse(c.req.args.get("date")).value_or(core::now().date);
        std::string meal = c.req.args.get("meal");
        if (!consts::is_meal(meal)) {
            auto m = meals::serviceable_meal();
            if (!m) {   // the last meal that has started today
                m = "breakfast";
                for (auto& w : meals::get_schedule())
                    if (core::DateTime::combine(date, w.start) <= core::now()) m = w.key;
            }
            meal = *m;
        }
        db::Params key{hall, date, meal};
        // came with the meal OFF
        Value::List no_meal;
        std::set<int64_t> extra;
        db::each("SELECT user_id FROM meal_records WHERE hall = ? AND date = ? AND meal_type = ? AND entitled = 0", key,
                 [&](const db::Row& r) { extra.insert(r.i(0)); });
        db::each("SELECT id, user_id, seen_at, camera, confidence, snapshot FROM dining_visits WHERE hall = ? AND date = ? AND meal_type = ? "
                 "AND entitled = 0 ORDER BY seen_at", key, [&](const db::Row& r) {
                     auto p = obj::cached_profile_of(r.i("user_id"));
                     if (!p) return;
                     no_meal.push_back(view::Dict::make({{"p", obj::profile(*p)}, {"seen_at", r.odt("seen_at") ? Value(*r.odt("seen_at")) : Value::none()},
                                                         {"camera", Value(r.os("camera").value_or(""))},
                                                         {"confidence", Value(r.of("confidence").value_or(0))},
                                                         {"snap", r.os("snapshot") ? Value(c.url_for("counter.visit_snap", {{"vid", std::to_string(r.i("id"))}})) : Value::none()},
                                                         {"served_extra", Value(extra.count(r.i("user_id")) > 0)}}));
                 });
        // AI activity per student, and what nobody could be linked to
        std::map<int64_t, Value::List> acts;
        std::vector<int64_t> order;
        std::map<std::string, std::set<int64_t>> students_per_label;
        std::map<std::string, int64_t> unlinked;
        db::each("SELECT id, user_id, label, camera_label, confidence, created_at, snapshot FROM ai_events WHERE hall = ? AND meal_date = ? "
                 "AND meal_type = ? ORDER BY created_at", key, [&](const db::Row& r) {
                     std::string lb = r.s("label");
                     if (r.null("user_id")) {
                         ++unlinked[lb];
                         return;
                     }
                     int64_t uid = r.i("user_id");
                     if (!acts.count(uid)) order.push_back(uid);
                     students_per_label[lb].insert(uid);
                     acts[uid].push_back(view::Dict::make({{"label", Value(lb)}, {"camera", Value(r.os("camera_label").value_or(""))},
                                                           {"confidence", Value(r.of("confidence").value_or(0))},
                                                           {"at", r.odt("created_at") ? Value(*r.odt("created_at")) : Value::none()},
                                                           {"snap", r.os("snapshot") ? Value(c.url_for("counter.event_snap", {{"eid", std::to_string(r.i("id"))}})) : Value::none()}}));
                 });
        Value::List activity;
        for (auto uid : order) {
            auto p = obj::cached_profile_of(uid);
            if (!p) continue;
            auto st = meals::student_meal_state(*p, date, meal);
            activity.push_back(view::Dict::make({{"p", obj::profile(*p)}, {"events", Value(std::move(acts[uid]))},
                                                 {"meal_on", Value(st.meal_on)}, {"served", Value(st.record.has_value())}}));
        }
        auto totals = std::make_shared<view::Dict>();
        for (auto& [lb, set] : students_per_label) totals->set(Value(lb), Value(static_cast<int64_t>(set.size())));
        auto loose = std::make_shared<view::Dict>();
        for (auto& [lb, n] : unlinked) loose->set(Value(lb), Value(n));
        int64_t came = db::scalar_int("SELECT COUNT(id) FROM dining_visits WHERE hall = ? AND date = ? AND meal_type = ?", key);
        auto summary = meals::day_summary(hall, date);
        Value::List cams;
        for (auto& cc : dining_area_cameras(hall)) {
            Value::List names;
            for (auto& asg : ai::assignments(cc.id))
                if (asg.enabled)
                    if (auto m = ai::model(asg.model_id); m && !m->builtin) names.push_back(Value(m->name));
            cams.push_back(view::Dict::make({{"cam", obj::camera(cc)}, {"state", Value(camera_state(cc))}, {"models", Value(std::move(names))}}));
        }
        return c.render("counter/watch.html", ctx({{"hall", Value(hall)}, {"halls", obj::strings(halls)}, {"date", Value(date)},
                                                  {"meal", Value(meal)}, {"no_meal", Value(std::move(no_meal))},
                                                  {"activity", Value(std::move(activity))}, {"totals", Value(totals)}, {"loose", Value(loose)},
                                                  {"came", Value(came)}, {"served", Value(summary.meal(meal).served)},
                                                  {"planned", Value(summary.meal(meal).planned)}, {"cams", Value(std::move(cams))}}));
    });

    a.route("counter.visit_snap", "/counter/watch/visit/<int:vid>/snap.jpg", GET, perm_any({"dining_cams", "meals"}, 1), [](Ctx& c) {
        auto row = db::one<std::pair<std::string, std::string>>("SELECT hall, snapshot FROM dining_visits WHERE id = ?", {view_int(c, "vid")},
                                                                [](const db::Row& r) { return std::make_pair(r.s("hall"), r.os("snapshot").value_or("")); });
        if (!row) c.abort(404);
        if (!may_watch(c.me(), row->first)) c.abort(403);
        return snap_file(c, row->second);
    });

    a.route("counter.event_snap", "/counter/watch/event/<int:eid>/snap.jpg", GET, perm_any({"dining_cams", "meals"}, 1), [](Ctx& c) {
        auto row = db::one<std::pair<std::string, std::string>>("SELECT hall, snapshot FROM ai_events WHERE id = ?", {view_int(c, "eid")},
                                                                [](const db::Row& r) { return std::make_pair(r.s("hall"), r.os("snapshot").value_or("")); });
        if (!row) c.abort(404);
        if (!may_watch(c.me(), row->first)) c.abort(403);
        return snap_file(c, row->second);
    });
}

}  // namespace routes
