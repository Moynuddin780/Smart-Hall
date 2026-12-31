// smarthall import-legacy [folder]  — HallGuard JSON database + face photos → this database
// smarthall warm-faces              — load the face model and build every student's embedding
// smarthall reset-password <user>   — set a new password from the server (the super admin's way back in)
#include "cli/cli.hpp"

#include <chrono>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <iostream>
#include <termios.h>
#include <unistd.h>
#include <json.hpp>

#include "core/config.hpp"
#include "core/strings.hpp"
#include "models/models.hpp"
#include "security/passwords.hpp"
#include "services/constants.hpp"
#include "services/face.hpp"
#include "services/students.hpp"

namespace cli {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {
std::string str(const json& j, const char* k, const std::string& fallback = "") {
    if (!j.is_object() || !j.contains(k) || j[k].is_null()) return fallback;
    if (j[k].is_string()) return j[k].get<std::string>();
    return j[k].dump();
}
}  // namespace

int import_legacy(const std::string& folder) {
    std::string src = folder.empty() ? fs::path(core::config().base_dir).parent_path().string() + "/HallGuard_3" : folder;
    src = fs::absolute(src).string();
    std::string db_file = src + "/hallguard_db.json";
    std::ifstream f(db_file);
    if (!f) {
        std::cout << "✗ HallGuard database not found: " << db_file << std::endl;
        return 1;
    }
    json legacy = json::parse(f, nullptr, false);
    if (legacy.is_discarded()) {
        std::cout << "✗ Could not read " << db_file << std::endl;
        return 1;
    }
    int staff = 0, n_students = 0, photos = 0, logs = 0, alerts = 0, cameras = 0;

    // ── staff accounts (keep their HallGuard passwords; upgraded on first sign-in) ──
    if (legacy.contains("users") && legacy["users"].is_object()) {
        db::Transaction tx;
        for (auto it = legacy["users"].begin(); it != legacy["users"].end(); ++it) {
            const std::string uname = it.key();
            const json& u = it.value();
            auto existing = models::user_by_username(uname);
            models::User user = existing ? *existing : models::User{};
            if (!existing) {
                user.username = uname;
                user.role = str(u, "role", "admin");
            }
            std::string name = str(u, "name");
            user.full_name = !name.empty() ? name : (!user.full_name.empty() ? user.full_name : uname);
            std::string email = str(u, "email");
            if (!email.empty()) user.email = email;
            std::string role = str(u, "role");
            std::string lh = str(u, "hall");
            if ((role == "admin" || role == "provost") && !lh.empty()) user.hall = lh;
            else user.hall.reset();
            user.role = str(u, "role", user.role);
            user.password_hash = std::string(security::kLegacyPrefix) + str(u, "password");
            if (existing) models::update(user);
            else models::insert(user);
            ++staff;
        }
        tx.commit();
    }

    // ── students + face photos ──
    if (legacy.contains("students") && legacy["students"].is_object()) {
        for (auto it = legacy["students"].begin(); it != legacy["students"].end(); ++it) {
            const std::string sid = it.key();
            const json& s = it.value();
            if (db::scalar_int("SELECT COUNT(*) FROM student_profiles WHERE student_id = ?", {sid})) continue;
            std::string hall = str(s, "hall");
            if (hall != "male" && hall != "female") hall = "male";
            http::MultiDict form;
            form.add("student_id", sid);
            form.add("full_name", str(s, "name", sid));
            for (const char* k : {"room_no", "faculty", "department", "batch", "phone", "email"}) form.add(k, str(s, k));
            std::string created_by = str(s, "created_by");
            auto actor = models::user_by_username(created_by.empty() ? "superadmin" : created_by);
            if (!actor) actor = db::one<models::User>("SELECT * FROM users WHERE role = 'superadmin' ORDER BY id LIMIT 1", {}, models::User::from_row);
            auto [profile, err] = students::create_student(form, hall, *actor);
            if (!err.empty()) {
                std::cout << "  ! " << sid << ": " << err << std::endl;
                continue;
            }
            auto user = *models::user_by_id(profile->user_id);
            user.is_active = !s.contains("active") || s["active"].is_null() || (s["active"].is_boolean() ? s["active"].get<bool>() : true);
            models::update(user);
            if (auto ts = core::DateTime::parse(str(s, "created_at"))) profile->created_at = *ts;
            std::string images_folder = str(s, "images_folder");
            std::vector<std::string> candidates = {
                images_folder, src + "/data/" + fs::path(images_folder).filename().string(),
                src + "/data/" + sid + "_" + core::replace_all(str(s, "name"), " ", "_")};
            for (auto& cand : candidates) {
                std::error_code ec;
                if (cand.empty() || !fs::is_directory(cand, ec)) continue;
                std::string dest = students::face_dir(*profile, true);
                std::vector<fs::path> files;
                for (auto& e : fs::directory_iterator(cand, ec)) files.push_back(e.path());
                std::sort(files.begin(), files.end());
                for (auto& p : files) {
                    std::string ext = core::lower(p.extension().string().substr(p.extension().string().empty() ? 0 : 1));
                    if (std::find(consts::kAllowedImg.begin(), consts::kAllowedImg.end(), ext) == consts::kAllowedImg.end()) continue;
                    fs::copy_file(p, dest + "/" + p.filename().string(), fs::copy_options::overwrite_existing, ec);
                    fs::last_write_time(dest + "/" + p.filename().string(), fs::last_write_time(p, ec), ec);
                    ++photos;
                }
                profile->face_count = static_cast<int64_t>(students::list_face_photos(*profile).size());
                break;
            }
            models::update(*profile);
            ++n_students;
        }
    }

    // ── movement logs ──
    if (legacy.contains("movement_logs") && legacy["movement_logs"].is_array()) {
        std::map<std::string, models::StudentProfile> by_sid;
        for (auto& p : db::all<models::StudentProfile>("SELECT * FROM student_profiles", {}, models::StudentProfile::from_row))
            by_sid[p.student_id] = p;
        db::Transaction tx;
        for (auto& l : legacy["movement_logs"]) {
            auto it = by_sid.find(str(l, "student_id"));
            if (it == by_sid.end()) continue;
            const auto& p = it->second;
            std::optional<core::DateTime> ts;
            if (!str(l, "date").empty() && !str(l, "time").empty()) ts = core::DateTime::parse(str(l, "date") + "T" + str(l, "time"));
            else ts = core::DateTime::parse(str(l, "timestamp"));
            if (!ts) continue;
            std::string direction = str(l, "direction", "in");
            if (db::scalar_int("SELECT COUNT(*) FROM movement_logs WHERE user_id = ? AND timestamp = ? AND direction = ?",
                               {p.user_id, *ts, direction}))
                continue;
            models::MovementLog log;
            log.user_id = p.user_id;
            log.hall = str(l, "hall", p.hall);
            log.direction = direction;
            log.timestamp = *ts;
            if (l.contains("confidence") && l["confidence"].is_number()) log.confidence = l["confidence"].get<double>();
            log.method = str(l, "method", "face");
            if (!str(l, "logged_by").empty()) log.logged_by = str(l, "logged_by");
            models::insert(log);
            ++logs;
        }
        tx.commit();
    }

    // ── alerts ──
    if (legacy.contains("alerts") && legacy["alerts"].is_array()) {
        db::Transaction tx;
        for (auto& a : legacy["alerts"]) {
            models::Alert al;
            if (!str(a, "hall").empty()) al.hall = str(a, "hall");
            al.title = str(a, "title", "Alert");
            al.message = str(a, "message");
            auto ts = core::DateTime::parse(str(a, "timestamp"));
            al.created_at = ts ? *ts : core::now();
            models::insert(al);
            ++alerts;
        }
        tx.commit();
    }

    // ── camera URLs ──
    if (legacy.contains("camera_config") && legacy["camera_config"].is_object()) {
        for (auto it = legacy["camera_config"].begin(); it != legacy["camera_config"].end(); ++it) {
            for (const char* d : {"in", "out"}) {
                std::string url = str(it.value(), d);
                auto c = models::camera_config(it.key(), std::string("gate_") + d);
                if (c && !url.empty() && (!c->url || c->url->empty())) {
                    c->url = url;
                    models::update(*c);
                    ++cameras;
                }
            }
        }
    }

    std::cout << "✓ Import finished: " << staff << " staff, " << n_students << " students, " << photos << " photos, " << logs
              << " logs, " << alerts << " alerts, " << cameras << " cameras" << std::endl;
    std::cout << "  Students sign in with Student ID as both username and first password." << std::endl;
    return 0;
}

int warm_faces() {
    auto t0 = std::chrono::steady_clock::now();
    if (!face::load()) {
        std::cout << "✗ Face model failed to load: " << face::engine_status().error << std::endl;
        return 1;
    }
    int ready = 0;
    std::vector<std::string> missing;
    for (auto& p : db::all<models::StudentProfile>("SELECT * FROM student_profiles ORDER BY id", {}, models::StudentProfile::from_row)) {
        if (face::student_embedding(core::config().faces_dir + "/" + p.face_folder.value_or(""))) ++ready;
        else {
            auto u = models::user_by_id(p.user_id);
            missing.push_back(p.meal_id + " " + (u ? u->full_name : ""));
        }
    }
    auto secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::cout << "✓ Face model ready (" << face::engine_status().gpu << ") — " << ready << " student(s) ready for recognition ("
              << static_cast<int>(secs) << "s)" << std::endl;
    if (!missing.empty()) {
        std::cout << "  ! No usable face photo yet: ";
        for (size_t i = 0; i < missing.size() && i < 10; ++i) std::cout << (i ? ", " : "") << missing[i];
        if (missing.size() > 10) std::cout << " …";
        std::cout << std::endl;
    }
    return 0;
}

namespace {
std::string read_secret(const char* prompt) {
    bool tty = isatty(STDIN_FILENO);
    termios old{};
    if (tty) {
        std::cerr << prompt << std::flush;
        tcgetattr(STDIN_FILENO, &old);
        termios quiet = old;
        quiet.c_lflag &= ~static_cast<tcflag_t>(ECHO);
        tcsetattr(STDIN_FILENO, TCSANOW, &quiet);
    }
    std::string line;
    std::getline(std::cin, line);
    if (tty) {
        tcsetattr(STDIN_FILENO, TCSANOW, &old);
        std::cerr << std::endl;
    }
    if (!line.empty() && line.back() == '\r') line.pop_back();
    return line;
}
}  // namespace

int reset_password(const std::string& username) {
    if (username.empty()) {
        std::cerr << "usage: smarthall reset-password <username>\n";
        return 2;
    }
    auto u = db::one<models::User>("SELECT * FROM users WHERE username = ?", {username}, models::User::from_row);
    if (!u) {
        std::cerr << "No account named " << username << "\n";
        return 1;
    }
    std::string pw = read_secret("New password: ");
    if (isatty(STDIN_FILENO) && read_secret("Repeat it: ") != pw) {
        std::cerr << "The two passwords do not match — nothing changed.\n";
        return 1;
    }
    if (core::u8_len(pw) < 6) {
        std::cerr << "Password must be at least 6 characters — nothing changed.\n";
        return 1;
    }
    u->set_password(pw);
    u->must_change_password = false;
    u->is_active = true;
    models::update(*u);
    db::exec("DELETE FROM web_sessions WHERE user_id = ?", {u->id});
    std::cout << "Password changed for " << u->username << " (" << u->full_name << "). Signed out on every device." << std::endl;
    return 0;
}

}  // namespace cli
