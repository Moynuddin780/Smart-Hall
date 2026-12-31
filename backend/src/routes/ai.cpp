// AI model library (upload / register / test / remove models) and AI events (what the models found).
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <mutex>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "core/strings.hpp"
#include "routes/routes.hpp"
#include "services/ai.hpp"
#include "services/audit.hpp"
#include "services/constants.hpp"
#include "services/permissions.hpp"
#include "services/pipelines.hpp"

namespace routes {

using namespace app;
namespace fs = std::filesystem;

namespace {
constexpr int64_t kMaxModelBytes = 1024LL * 1024 * 1024;   // 1 GB per model file

std::string text(const json& j, const char* key) {
    if (!j.is_object() || !j.contains(key) || j[key].is_null()) return "";
    return core::trim(j[key].is_string() ? j[key].get<std::string>() : j[key].dump());
}

std::string b64(const std::string& in) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((in.size() + 2) / 3 * 4);
    size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        const uint32_t v = (uint8_t(in[i]) << 16) | (uint8_t(in[i + 1]) << 8) | uint8_t(in[i + 2]);
        out += t[v >> 18], out += t[(v >> 12) & 63], out += t[(v >> 6) & 63], out += t[v & 63];
    }
    if (i + 1 == in.size()) {
        const uint32_t v = uint8_t(in[i]) << 16;
        out += t[v >> 18], out += t[(v >> 12) & 63], out += "==";
    } else if (i + 2 == in.size()) {
        const uint32_t v = (uint8_t(in[i]) << 16) | (uint8_t(in[i + 1]) << 8);
        out += t[v >> 18], out += t[(v >> 12) & 63], out += t[(v >> 6) & 63], out += '=';
    }
    return out;
}

// "My Model v2 (best).onnx" → "My_Model_v2_best.onnx", unique inside data/models
std::string clean_file_name(const std::string& name) {
    std::string base = fs::path(name).filename().string(), out;
    for (char ch : base) out += (std::isalnum(static_cast<unsigned char>(ch)) || ch == '.' || ch == '-' || ch == '_') ? ch : '_';
    while (!out.empty() && (out[0] == '.' || out[0] == '_')) out.erase(0, 1);
    if (out.empty()) out = "model";
    std::string stem = fs::path(out).stem().string(), ext = core::lower(fs::path(out).extension().string());
    std::string candidate = stem + ext;
    for (int n = 2; fs::exists(ai::models_dir() + "/" + candidate); ++n) candidate = stem + "_" + std::to_string(n) + ext;
    return candidate;
}

bool good_upload_id(const std::string& id) {
    if (id.size() < 8 || id.size() > 40) return false;
    return std::all_of(id.begin(), id.end(), [](char ch) { return std::isalnum(static_cast<unsigned char>(ch)); });
}

void restart_cameras_of(int64_t model_id, const std::vector<int64_t>& extra = {}) {
    auto ids = ai::cameras_using(model_id);
    ids.insert(ids.end(), extra.begin(), extra.end());
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    for (auto id : ids)
        if (auto cc = models::camera_by_id(id)) pipelines::restart_if_running(cc->hall, cc->slot);
}

// fills a model from the posted fields; returns an error message or ""
std::string apply(ai::Model& m, const json& d, bool creating) {
    std::string name = text(d, "name"), task = text(d, "task"), format = text(d, "format");
    if (d.contains("name")) {
        if (name.empty() || core::u8_len(name) > 80) return "Give the model a name (up to 80 characters).";
        m.name = name;
    }
    if (!m.builtin) {
        if (d.contains("task")) {
            if (task != "detect" && task != "classify") return "Choose what the model does.";
            m.task = task;
        }
        if (d.contains("format")) {
            if (format.empty()) format = "auto";
            if (format != "auto" && format != "yolov5" && format != "yolov8" && format != "end2end" && format != "classify")
                return "Unknown output format.";
            m.format = format;
        }
        if (creating || d.contains("file")) {
            std::string file = text(d, "file");
            std::string path = ai::resolve_file(file);
            if (path.empty()) return "Model file not found — upload it again.";
            m.file = file;
            std::error_code ec;
            m.file_size = static_cast<int64_t>(fs::file_size(path, ec));
        }
        if (d.contains("labels")) m.labels = core::join(vision::parse_labels(text(d, "labels")), "\n");
        if (d.contains("threshold") && d["threshold"].is_number()) m.threshold = std::clamp(d["threshold"].get<double>(), 0.05, 0.99);
    }
    if (d.contains("enabled") && d["enabled"].is_boolean()) m.enabled = d["enabled"].get<bool>();
    if (d.contains("notes")) m.notes = text(d, "notes").substr(0, 500);
    return "";
}

json library_json() {
    json lib = json::array();
    for (auto& m : ai::all_models()) lib.push_back(ai::model_json(m, true));
    return lib;
}

struct EventQuery {
    std::string where;
    db::Params p;
    json f;
};

EventQuery event_query(Ctx& c) {
    auto halls = perms::halls(c.me(), "ai_events", perms::VIEW);
    EventQuery q;
    std::string hall = c.req.args.get("hall"), label = core::trim(c.req.args.get("label")), date = c.req.args.get("date"),
                status = c.req.args.get("status"), model = c.req.args.get("model"), camera = c.req.args.get("camera");
    if (!hall.empty() && std::find(halls.begin(), halls.end(), hall) != halls.end()) halls = {hall};
    else hall.clear();
    q.where = " WHERE hall IN " + in_list(halls.size());
    q.p = str_params(halls);
    if (halls.empty()) q.where = " WHERE 1 = 0";
    if (!label.empty()) {
        q.where += " AND label = ?";
        q.p.emplace_back(label);
    }
    if (auto d = core::Date::parse(date)) {
        q.where += " AND created_at >= ? AND created_at <= ?";
        q.p.emplace_back(core::DateTime::combine(*d, core::Time{}));
        q.p.emplace_back(core::DateTime::combine(*d, core::Time{23, 59, 59, 999999}));
    } else {
        date.clear();
    }
    if (status == "new" || status == "reviewed") {
        q.where += std::string(" AND reviewed = ") + (status == "new" ? "0" : "1");
    } else {
        status.clear();
    }
    if (!model.empty() && core::is_digits(model)) {
        q.where += " AND model_id = ?";
        q.p.emplace_back(std::stoll(model));
    } else {
        model.clear();
    }
    if (!camera.empty() && core::is_digits(camera)) {
        q.where += " AND camera_id = ?";
        q.p.emplace_back(std::stoll(camera));
    } else {
        camera.clear();
    }
    q.f = {{"hall", hall}, {"label", label}, {"date", date}, {"status", status}, {"model", model}, {"camera", camera}};
    return q;
}

json event_json(const db::Row& r) {
    return {{"id", r.i("id")},
            {"camera_id", r.oi("camera_id").value_or(0)},
            {"hall", r.s("hall")},
            {"camera", r.os("camera_label").value_or("")},
            {"location", r.os("location").value_or("")},
            {"model", r.os("model_name").value_or("")},
            {"label", r.s("label")},
            {"count", r.oi("count").value_or(1)},
            {"confidence", r.of("confidence").value_or(0)},
            {"snapshot", r.os("snapshot").has_value()},
            {"time", r.odt("created_at") ? core::strftime(*r.odt("created_at"), "%d %b %Y, %I:%M:%S %p") : ""},
            {"reviewed", r.b("reviewed")}};
}
}  // namespace

void register_ai(App& a) {
    // ── model library ──
    a.route("ai.models", "/ai/models", GET, perm_required("ai_models", 1), [](Ctx& c) {
        json data = {{"models", library_json()},
                     {"files", ai::unregistered_files()},
                     {"backends", vision::detector_backends()},
                     {"editor", perms::can(c.me(), "ai_models", perms::EDIT)},
                     {"max_mb", kMaxModelBytes / (1024 * 1024)}};
        return c.render("ai/models.html", ctx({{"data", view::from_json_text(data.dump())}, {"engine", engine_value()}}));
    });

    a.route("ai.models_api", "/ai/models/api", GET, perm_any({"ai_models", "camera_setup"}, 1), [](Ctx&) {
        return Response::json({{"models", library_json()}, {"files", ai::unregistered_files()}});
    });

    // chunked upload: fields upload_id, offset, last (0/1), name; file field "chunk" (≤ 8 MB each)
    a.route("ai.upload", "/ai/models/upload", POST, perm_required("ai_models", 2), [](Ctx& c) {
        std::string id = c.req.form.get("upload_id"), name = c.req.form.get("name");
        const auto* chunk = c.req.file("chunk");
        if (!good_upload_id(id) || !chunk) return Response::json({{"ok", false}, {"msg", "Bad upload."}}, 400);
        std::string ext = core::lower(fs::path(name).extension().string());
        if (ext != ".dxnn" && ext != ".onnx") return Response::json({{"ok", false}, {"msg", "Only .dxnn (NPU) and .onnx (CPU) files."}}, 400);
        int64_t offset = 0;
        try {
            offset = std::stoll(c.req.form.get("offset", "0"));
        } catch (...) {
            return Response::json({{"ok", false}, {"msg", "Bad offset."}}, 400);
        }
        const std::string part = ai::models_dir() + "/.upload-" + id + ".part";
        std::error_code ec;
        const int64_t have = fs::exists(part, ec) ? static_cast<int64_t>(fs::file_size(part, ec)) : 0;
        if (offset != have) return Response::json({{"ok", false}, {"msg", "Upload out of order — start again."}, {"have", have}}, 409);
        if (have + static_cast<int64_t>(chunk->content.size()) > kMaxModelBytes)
            return Response::json({{"ok", false}, {"msg", "Model files must be under 1 GB."}}, 413);
        {
            std::ofstream f(part, std::ios::binary | std::ios::app);
            f.write(chunk->content.data(), static_cast<std::streamsize>(chunk->content.size()));
            if (!f) return Response::json({{"ok", false}, {"msg", "Could not save the file (disk full?)."}}, 500);
        }
        if (c.req.form.get("last") != "1") return Response::json({{"ok", true}, {"have", have + static_cast<int64_t>(chunk->content.size())}});
        std::string file = clean_file_name(name);
        fs::rename(part, ai::models_dir() + "/" + file, ec);
        if (ec) return Response::json({{"ok", false}, {"msg", "Could not store the file: " + ec.message()}}, 500);
        // a peek at the model: class names stored in it, input size
        json info = json::object();
        try {
            vision::DetectorConfig dc;
            dc.path = ai::models_dir() + "/" + file;
            auto det = vision::open_detector(dc);
            info = {{"ok", true}, {"summary", det->summary()}, {"labels", det->embedded_labels()}, {"output", det->output_info()}};
        } catch (const std::exception& e) {
            info = {{"ok", false}, {"error", e.what()}};
        }
        audit::log(c.user, "", "ai.upload", "Uploaded an AI model file", file, c.req.remote_addr, 200);
        return Response::json({{"ok", true}, {"done", true}, {"file", file}, {"size", fs::file_size(ai::models_dir() + "/" + file, ec)},
                               {"peek", info}});
    });

    a.route("ai.add", "/ai/models/add", POST, perm_required("ai_models", 2), [](Ctx& c) {
        json d = c.req.get_json().value_or(json::object());
        ai::Model m;
        m.uploaded_by = c.me().id;
        if (!d.contains("task")) d["task"] = "detect";
        std::string err = apply(m, d, true);
        if (!err.empty()) return Response::json({{"ok", false}, {"msg", err}}, 400);
        ai::save(m);
        std::string open_err;
        auto det = ai::detector(m.id, open_err);
        if (det && m.labels.empty() && !det->embedded_labels().empty()) {   // class names from the model file
            m.labels = core::join(det->embedded_labels(), "\n");
            ai::save(m);
        }
        return Response::json({{"ok", true}, {"model", ai::model_json(*ai::model(m.id), true)}, {"warning", open_err}});
    });

    a.route("ai.edit", "/ai/models/<int:mid>/edit", POST, perm_required("ai_models", 2), [](Ctx& c) {
        auto m = ai::model(view_int(c, "mid"));
        if (!m) c.abort(404);
        json d = c.req.get_json().value_or(json::object());
        std::string err = apply(*m, d, false);
        if (!err.empty()) return Response::json({{"ok", false}, {"msg", err}}, 400);
        ai::save(*m);
        if (!m->builtin) restart_cameras_of(m->id);
        std::string open_err;
        if (!m->builtin && m->enabled) ai::detector(m->id, open_err);
        return Response::json({{"ok", true}, {"model", ai::model_json(*m, true)}, {"warning", open_err}});
    });

    a.route("ai.delete", "/ai/models/<int:mid>/delete", POST, perm_required("ai_models", 2), [](Ctx& c) {
        auto m = ai::model(view_int(c, "mid"));
        if (!m) c.abort(404);
        if (m->builtin) return Response::json({{"ok", false}, {"msg", "The built-in face model cannot be removed."}}, 400);
        auto cams = ai::cameras_using(m->id);
        ai::remove(m->id);
        restart_cameras_of(0, cams);
        return Response::json({{"ok", true}});
    });

    // try a model on a picture: multipart "image" (+ optional threshold) → boxes drawn, list of detections
    a.route("ai.test", "/ai/models/<int:mid>/test", POST, perm_required("ai_models", 1), [](Ctx& c) {
        auto m = ai::model(view_int(c, "mid"));
        if (!m) c.abort(404);
        if (m->builtin) return Response::json({{"ok", false}, {"msg", "Test the face model from a camera instead."}}, 400);
        const auto* f = c.req.file("image");
        if (!f || f->content.empty()) return Response::json({{"ok", false}, {"msg", "Choose a picture."}}, 400);
        cv::Mat img = cv::imdecode(std::vector<uchar>(f->content.begin(), f->content.end()), cv::IMREAD_COLOR);
        if (img.empty() || img.total() > 40'000'000) return Response::json({{"ok", false}, {"msg", "This is not a picture we can read."}}, 400);
        if (img.cols > 1920) cv::resize(img, img, cv::Size(1920, static_cast<int>(img.rows * 1920.0 / img.cols)), 0, 0, cv::INTER_AREA);
        double thr = m->threshold;
        try {
            if (!c.req.form.get("threshold").empty()) thr = std::clamp(std::stod(c.req.form.get("threshold")), 0.05, 0.99);
        } catch (...) {
        }
        std::string err;
        auto det = ai::detector(m->id, err);
        if (!det) return Response::json({{"ok", false}, {"msg", "The model could not be opened: " + err}}, 400);
        std::vector<vision::Detection> dets;
        auto t0 = std::chrono::steady_clock::now();
        try {
            dets = det->detect(img, static_cast<float>(thr));
        } catch (const std::exception& e) {
            return Response::json({{"ok", false}, {"msg", std::string("The model failed on this picture: ") + e.what()}}, 400);
        }
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        json list = json::array();
        const double fs = std::max(0.6, img.cols / 1000.0);
        const int th = std::max(1, static_cast<int>(std::round(fs * 1.6))), lw = std::max(2, img.cols / 480);
        static const cv::Scalar kColors[] = {cv::Scalar(0, 140, 255), cv::Scalar(255, 120, 0), cv::Scalar(200, 0, 200),
                                             cv::Scalar(0, 190, 190), cv::Scalar(60, 180, 75), cv::Scalar(120, 60, 255)};
        for (auto& d : dets) {
            std::string lb = m->label_of(d.cls);
            list.push_back({{"label", lb}, {"score", std::round(d.score * 1000.0) / 1000.0},
                            {"box", {std::lround(d.tlbr[0]), std::lround(d.tlbr[1]), std::lround(d.tlbr[2]), std::lround(d.tlbr[3])}}});
            const cv::Scalar col = kColors[static_cast<size_t>(std::max(0, d.cls)) % 6];
            if (m->task == "classify") {
                std::string s = lb + " " + core::fixed(d.score, 2);
                cv::rectangle(img, cv::Point(0, 0), cv::Point(img.cols, static_cast<int>(48 * fs)), cv::Scalar(20, 20, 20), -1);
                cv::putText(img, s, cv::Point(static_cast<int>(12 * fs), static_cast<int>(34 * fs)), cv::FONT_HERSHEY_SIMPLEX, fs, col, th, cv::LINE_AA);
                continue;
            }
            cv::Rect box(cv::Point(static_cast<int>(d.tlbr[0]), static_cast<int>(d.tlbr[1])),
                         cv::Point(static_cast<int>(d.tlbr[2]), static_cast<int>(d.tlbr[3])));
            cv::rectangle(img, box, col, lw);
            std::string s = lb + " " + core::fixed(d.score, 2);
            int base = 0;
            cv::Size ts = cv::getTextSize(s, cv::FONT_HERSHEY_SIMPLEX, fs * 0.7, th, &base);
            const int pad = static_cast<int>(5 * fs), top = std::max(box.y - ts.height - 2 * pad, 0);
            cv::rectangle(img, cv::Point(box.x, top), cv::Point(box.x + ts.width + 2 * pad, top + ts.height + 2 * pad), col, -1);
            cv::putText(img, s, cv::Point(box.x + pad, top + ts.height + pad), cv::FONT_HERSHEY_SIMPLEX, fs * 0.7, cv::Scalar(255, 255, 255), th,
                        cv::LINE_AA);
        }
        std::vector<uchar> buf;
        cv::imencode(".jpg", img, buf, {cv::IMWRITE_JPEG_QUALITY, 82});
        return Response::json({{"ok", true}, {"ms", std::round(ms * 10.0) / 10.0}, {"backend", det->backend()},
                               {"output", det->output_info()}, {"detections", list},
                               {"image", "data:image/jpeg;base64," + b64(std::string(buf.begin(), buf.end()))}});
    });

    // ── AI events ──
    a.route("ai.events", "/ai/events", GET, perm_required("ai_events", 1), [](Ctx& c) {
        auto q = event_query(c);
        int64_t page = std::max<int64_t>(1, page_arg(c));
        const int64_t per = 48;
        int64_t total = db::scalar_int("SELECT COUNT(id) FROM ai_events" + q.where, q.p);
        json rows = json::array();
        auto p = q.p;
        p.emplace_back(per);
        p.emplace_back((page - 1) * per);
        db::each("SELECT * FROM ai_events" + q.where + " ORDER BY created_at DESC LIMIT ? OFFSET ?", p,
                 [&](const db::Row& r) { rows.push_back(event_json(r)); });
        // today's counts by class, for the tiles
        auto halls = perms::halls(c.me(), "ai_events", perms::VIEW);
        json today = json::array();
        if (!halls.empty()) {
            auto tp = str_params(halls);
            tp.emplace_back(core::DateTime::combine(core::now().date, core::Time{}));
            db::each("SELECT label, COUNT(id) AS n, SUM(CASE WHEN reviewed = 0 THEN 1 ELSE 0 END) AS fresh FROM ai_events WHERE hall IN " +
                         in_list(halls.size()) + " AND created_at >= ? GROUP BY label ORDER BY n DESC LIMIT 8",
                     tp, [&](const db::Row& r) { today.push_back({{"label", r.s("label")}, {"n", r.i("n")}, {"fresh", r.i("fresh")}}); });
        }
        json labels = json::array(), cams = json::array(), mods = json::array();
        if (!halls.empty()) {
            db::each("SELECT DISTINCT label FROM ai_events WHERE hall IN " + in_list(halls.size()) + " ORDER BY label", str_params(halls),
                     [&](const db::Row& r) { labels.push_back(r.s("label")); });
            for (auto& h : halls)
                for (auto& cc : models::cameras_of(h)) cams.push_back({{"id", cc.id}, {"label", cc.label.value_or(cc.slot)}, {"hall", h}});
        }
        for (auto& m : ai::all_models())
            if (!m.builtin) mods.push_back({{"id", m.id}, {"name", m.name}});
        json data = {{"events", rows}, {"total", total}, {"page", page}, {"pages", (total + per - 1) / per}, {"filters", q.f},
                     {"today", today}, {"labels", labels}, {"cameras", cams}, {"models", mods},
                     {"halls", halls}, {"editor", perms::can(c.me(), "ai_events", perms::EDIT)}};
        return c.render("ai/events.html", ctx({{"data", view::from_json_text(data.dump())}}));
    });

    a.route("ai.event_snap", "/ai/events/<int:eid>/snap.jpg", GET, perm_required("ai_events", 1), [](Ctx& c) {
        auto row = db::one<std::pair<std::string, std::string>>("SELECT hall, snapshot FROM ai_events WHERE id = ?", {view_int(c, "eid")},
                                                                [](const db::Row& r) {
                                                                    return std::make_pair(r.s("hall"), r.os("snapshot").value_or(""));
                                                                });
        if (!row || row->second.empty()) c.abort(404);
        if (!perms::can_hall(c.me(), "ai_events", row->first, perms::VIEW)) c.abort(403);
        if (row->second.find("..") != std::string::npos) c.abort(404);
        std::string p = ai::events_dir() + "/" + row->second;
        if (!fs::is_regular_file(p)) c.abort(404);
        auto r = Response::file(p, "", false, -1);
        r.headers.emplace_back("Cache-Control", "private, max-age=3600");
        return r;
    });

    // {"ids": [1, 2]} or {"all": true} (the events matching the current filter of the user's halls)
    a.route("ai.review", "/ai/events/review", POST, perm_required("ai_events", 2), [](Ctx& c) {
        json d = c.req.get_json().value_or(json::object());
        auto halls = c.me().writable_halls();
        if (halls.empty()) return Response::json({{"ok", false}}, 403);
        int64_t n = 0;
        if (d.is_object() && d.value("all", false)) {
            auto p = str_params(halls);
            p.insert(p.begin(), db::Param(core::real_now()));
            p.insert(p.begin(), db::Param(c.me().id));
            db::exec("UPDATE ai_events SET reviewed = 1, reviewed_by = ?, reviewed_at = ? WHERE reviewed = 0 AND hall IN " + in_list(halls.size()), p);
            n = db::changes();
        } else if (d.is_object() && d.contains("ids") && d["ids"].is_array()) {
            db::Transaction tx;
            for (auto& v : d["ids"]) {
                if (!v.is_number_integer()) continue;
                auto p = str_params(halls);
                p.insert(p.begin(), db::Param(v.get<int64_t>()));
                p.insert(p.begin(), db::Param(core::real_now()));
                p.insert(p.begin(), db::Param(c.me().id));
                db::exec("UPDATE ai_events SET reviewed = 1, reviewed_by = ?, reviewed_at = ? WHERE id = ? AND hall IN " + in_list(halls.size()), p);
                n += db::changes();
            }
            tx.commit();
        }
        return Response::json({{"ok", true}, {"reviewed", n}});
    });

    a.route("ai.delete_event", "/ai/events/<int:eid>/delete", POST, perm_required("ai_events", 2), [](Ctx& c) {
        auto row = db::one<std::pair<std::string, std::string>>("SELECT hall, snapshot FROM ai_events WHERE id = ?", {view_int(c, "eid")},
                                                                [](const db::Row& r) {
                                                                    return std::make_pair(r.s("hall"), r.os("snapshot").value_or(""));
                                                                });
        if (!row) c.abort(404);
        require_hall_write(c, row->first);
        std::error_code ec;
        if (!row->second.empty() && row->second.find("..") == std::string::npos) fs::remove(ai::events_dir() + "/" + row->second, ec);
        db::exec("DELETE FROM ai_events WHERE id = ?", {view_int(c, "eid")});
        return Response::json({{"ok", true}});
    });

    a.route("ai.export", "/ai/events/export", GET, perm_required("ai_events", 1), [](Ctx& c) {
        auto q = event_query(c);
        std::string out = "\xEF\xBB\xBF" + csv_row({"Time", "Hall", "Camera", "Location", "Model", "Detected", "Count", "Confidence", "Reviewed"});
        db::each("SELECT * FROM ai_events" + q.where + " ORDER BY created_at DESC LIMIT 20000", q.p, [&](const db::Row& r) {
            out += csv_row({r.odt("created_at") ? core::strftime(*r.odt("created_at"), "%Y-%m-%d %H:%M:%S") : "", r.s("hall"),
                            r.os("camera_label").value_or(""), r.os("location").value_or(""), r.os("model_name").value_or(""), r.s("label"),
                            std::to_string(r.oi("count").value_or(1)), core::fixed(r.of("confidence").value_or(0), 3),
                            r.b("reviewed") ? "yes" : "no"});
        });
        return csv_response(out, "ai_events_" + core::now().date.iso() + ".csv");
    });
}

}  // namespace routes
