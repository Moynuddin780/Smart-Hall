#include "services/permissions.hpp"

#include <algorithm>
#include <cctype>
#include <mutex>
#include <shared_mutex>

#include "core/strings.hpp"
#include "db/sqlite.hpp"

namespace perms {

namespace {
// columns of the default table below
const std::vector<std::string> kDefaultRoles = {"admin", "provost", "registrar", "cook", "distributor"};

struct Def {
    Module m;
    std::vector<int> defaults;   // admin, provost, registrar, cook, distributor
};

const std::vector<Def>& defs() {
    static const std::vector<Def> v = {
        {{"dashboard", "Dashboard", "fa-gauge-high", "Overview", "Hall overview: residents, who is inside, meals, complaints", "", false},
         {VIEW, VIEW, VIEW, NONE, NONE}},
        {{"gate_console", "Gate console", "fa-door-open", "Gate · HallGuard", "Watch the live entry / exit cameras",
          "Start / stop gate cameras, log an entry or exit by hand"},
         {EDIT, NONE, NONE, NONE, NONE}},
        {{"movement", "Movement logs & who's inside", "fa-list-ul", "Gate · HallGuard", "See entry / exit history and who is inside",
          "Delete a wrong log"},
         {EDIT, VIEW, VIEW, NONE, NONE}},
        {{"alerts", "Alerts", "fa-triangle-exclamation", "Gate · HallGuard", "See late-night, no-meal and AI alerts", "Resolve alerts"},
         {EDIT, VIEW, VIEW, NONE, NONE}},
        {{"meals", "Meal counts & reports", "fa-utensils", "Dining · SmartDine", "Meal counts, reports, monthly statement",
          "Mark a meal served by hand, change a student's meal"},
         {EDIT, VIEW, VIEW, NONE, NONE}},
        {{"billing", "Meal rate, bazar & bills", "fa-scale-balanced", "Dining · SmartDine", "See bazar costs, meal rate and bills",
          "Add expenses and payments, close a month"},
         {EDIT, VIEW, VIEW, NONE, NONE}},
        {{"service", "Meal counter", "fa-bowl-food", "Dining · SmartDine", "See the serving counter",
          "Serve meals by Meal ID, start / end a meal"},
         {EDIT, NONE, NONE, NONE, EDIT}},
        {{"kitchen", "Kitchen & menu", "fa-kitchen-set", "Dining · SmartDine", "See the cooking count and menu", "Post today's menu"},
         {EDIT, NONE, NONE, EDIT, NONE}},
        {{"routine", "Food routine", "fa-calendar-week", "Dining · SmartDine", "See the weekly routine", "Change the weekly routine"},
         {EDIT, NONE, NONE, NONE, NONE}},
        {{"dining_cams", "Dining cameras", "fa-video", "Dining · SmartDine", "Watch the dining cameras and who came",
          "Start / stop dining cameras"},
         {EDIT, NONE, NONE, NONE, NONE}},
        {{"complaints", "Complaints", "fa-comment-dots", "Hall office", "See every complaint of the hall and who solves each category",
          "Reply, change status or category, choose who solves each category"},
         {EDIT, VIEW, VIEW, NONE, NONE}},
        {{"notice_board", "Notice board posts", "fa-bullhorn", "Hall office", "Everyone can read the board",
          "Post, edit and delete notices"},
         {EDIT, EDIT, EDIT, NONE, NONE}},
        {{"messages", "Send messages", "fa-paper-plane", "Hall office", "", "Send a message to students / staff"},
         {EDIT, NONE, NONE, NONE, NONE}},
        {{"students", "Students", "fa-users", "Residents", "Student list and profiles",
          "Add / edit / delete students, face photos, passwords, ID cards"},
         {EDIT, VIEW, VIEW, NONE, NONE}},
        {{"teachers", "Teachers", "fa-chalkboard-user", "Residents", "Teacher list and profiles",
          "Add / edit / delete teachers who live in the hall, face photos, passwords"},
         {EDIT, VIEW, VIEW, NONE, NONE}},
        {{"live_view", "Live camera wall", "fa-tv", "Cameras & AI", "Watch every camera of the hall on one page", "", false},
         {VIEW, NONE, NONE, NONE, NONE}},
        {{"cameras", "Camera settings", "fa-camera", "Cameras & AI", "See camera status",
          "Change camera URL, stream, resolution, always-on"},
         {EDIT, NONE, NONE, NONE, NONE}},
        {{"camera_setup", "Add cameras & assign AI models", "fa-diagram-project", "Cameras & AI", "See the camera list",
          "Add / remove cameras at any location, choose the AI models of each camera"},
         {NONE, NONE, NONE, NONE, NONE}},
        {{"ai_models", "AI model library", "fa-brain", "Cameras & AI", "See the models", "Upload, test and remove AI models"},
         {NONE, NONE, NONE, NONE, NONE}},
        {{"ai_events", "AI events", "fa-bolt", "Cameras & AI", "See what the AI models detected", "Mark events reviewed, delete"},
         {EDIT, VIEW, VIEW, NONE, NONE}},
        {{"staff", "Staff & users", "fa-user-tie", "Administration", "See staff accounts",
          "Add / edit / disable staff (outside the super admin: cooks, distributors and custom roles of the own hall)"},
         {EDIT, NONE, NONE, NONE, NONE}},
        {{"settings", "System settings", "fa-sliders", "Administration", "", "Meal windows, meal deadline, curfew"},
         {NONE, NONE, NONE, NONE, NONE}},
        {{"audit", "Activity log", "fa-clock-rotate-left", "Administration", "Who did what and when", "", false},
         {NONE, NONE, NONE, NONE, NONE}},
    };
    return v;
}

struct State {
    std::map<std::pair<std::string, std::string>, int> roles;   // (role, module) → level
    std::map<std::pair<int64_t, std::string>, int> users;       // (user, module) → level
};
std::shared_mutex g_mu;
State g_state;
bool g_loaded = false;
thread_local std::string t_current;

void ensure_loaded() {
    {
        std::shared_lock lk(g_mu);
        if (g_loaded) return;
    }
    load();
}

int clamp_level(const Module* m, int lv) {
    lv = std::clamp(lv, 0, 2);
    if (m && !m->has_edit && lv > VIEW) lv = VIEW;
    return lv;
}

std::string slug(const std::string& label) {
    std::string out;
    for (unsigned char ch : core::lower(label)) {
        if (std::isalnum(ch)) out += static_cast<char>(ch);
        else if (!out.empty() && out.back() != '_') out += '_';
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    if (out.size() > 18) out.resize(18);
    while (!out.empty() && out.back() == '_') out.pop_back();
    return out;
}
}  // namespace

const std::vector<Module>& modules() {
    static const std::vector<Module> v = [] {
        std::vector<Module> out;
        for (auto& d : defs()) out.push_back(d.m);
        return out;
    }();
    return v;
}

const Module* module(const std::string& key) {
    for (auto& m : modules())
        if (m.key == key) return &m;
    return nullptr;
}

std::string level_label(int level) { return level >= EDIT ? "Edit" : level == VIEW ? "View" : "None"; }

int default_level(const std::string& role, const std::string& mod) {
    if (role == "superadmin") return EDIT;
    auto it = std::find(kDefaultRoles.begin(), kDefaultRoles.end(), role);
    if (it == kDefaultRoles.end()) return NONE;   // students and custom roles start with nothing
    for (auto& d : defs())
        if (d.m.key == mod) return d.defaults[static_cast<size_t>(it - kDefaultRoles.begin())];
    return NONE;
}

int role_level(const std::string& role, const std::string& mod) {
    if (role == "superadmin") return EDIT;
    if (consts::is_resident_role(role)) return NONE;   // students and teachers use the resident portal
    ensure_loaded();
    std::shared_lock lk(g_mu);
    auto it = g_state.roles.find({role, mod});
    return it == g_state.roles.end() ? default_level(role, mod) : it->second;
}

std::optional<int> user_override(int64_t user_id, const std::string& mod) {
    ensure_loaded();
    std::shared_lock lk(g_mu);
    auto it = g_state.users.find({user_id, mod});
    if (it == g_state.users.end()) return std::nullopt;
    return it->second;
}

int level(const models::User& u, const std::string& mod) {
    if (u.role == "superadmin") return EDIT;
    if (consts::is_resident_role(u.role) || !u.is_active) return NONE;
    if (auto o = user_override(u.id, mod)) return *o;
    return role_level(u.role, mod);
}

bool can(const models::User& u, const std::string& mod, int at_least) { return level(u, mod) >= at_least; }

std::vector<std::string> halls(const models::User& u, const std::string& mod, int at_least) {
    if (level(u, mod) < at_least) return {};
    return u.readable_halls();
}

bool can_hall(const models::User& u, const std::string& mod, const std::string& hall, int at_least) {
    auto v = halls(u, mod, at_least);
    return std::find(v.begin(), v.end(), hall) != v.end();
}

std::vector<consts::Role> matrix_roles() {
    std::vector<consts::Role> out;
    for (auto& r : consts::roles())
        if (r.key != "superadmin" && !consts::is_resident_role(r.key)) out.push_back(r);
    return out;
}

void set_role_level(const std::string& role, const std::string& mod, int lv, int64_t by) {
    const Module* m = module(mod);
    if (!m || role == "superadmin" || consts::is_resident_role(role) || !consts::role(role)) return;
    lv = clamp_level(m, lv);
    db::exec("INSERT INTO role_permissions (role, module, level, updated_by, updated_at) VALUES (?,?,?,?,?) "
             "ON CONFLICT(role, module) DO UPDATE SET level = excluded.level, updated_by = excluded.updated_by, "
             "updated_at = excluded.updated_at",
             {role, mod, static_cast<int64_t>(lv), by, core::real_now()});
    load();
}

void reset_role(const std::string& role) {
    db::exec("DELETE FROM role_permissions WHERE role = ?", {role});
    load();
}

void set_user_override(int64_t user_id, const std::string& mod, std::optional<int> lv, int64_t by) {
    const Module* m = module(mod);
    if (!m) return;
    if (!lv) {
        db::exec("DELETE FROM user_permissions WHERE user_id = ? AND module = ?", {user_id, mod});
    } else {
        db::exec("INSERT INTO user_permissions (user_id, module, level, updated_by, updated_at) VALUES (?,?,?,?,?) "
                 "ON CONFLICT(user_id, module) DO UPDATE SET level = excluded.level, updated_by = excluded.updated_by, "
                 "updated_at = excluded.updated_at",
                 {user_id, mod, static_cast<int64_t>(clamp_level(m, *lv)), by, core::real_now()});
    }
    load();
}

void clear_user_overrides(int64_t user_id) {
    db::exec("DELETE FROM user_permissions WHERE user_id = ?", {user_id});
    load();
}

std::map<std::string, int> user_overrides(int64_t user_id) {
    ensure_loaded();
    std::shared_lock lk(g_mu);
    std::map<std::string, int> out;
    for (auto& [k, v] : g_state.users)
        if (k.first == user_id) out[k.second] = v;
    return out;
}

int64_t override_count(int64_t user_id) { return static_cast<int64_t>(user_overrides(user_id).size()); }

std::string add_custom_role(const std::string& label_in, const std::string& icon, bool hall_bound, std::string& error) {
    std::string label = core::trim(label_in);
    if (label.empty() || core::u8_len(label) > 40) {
        error = "Give the role a name (up to 40 characters).";
        return "";
    }
    std::string key = slug(label);
    if (key.empty() || std::isdigit(static_cast<unsigned char>(key[0]))) key = "role_" + key;
    for (auto& r : consts::roles())
        if (r.key == key || core::lower(r.label) == core::lower(label)) {
            error = "A role with this name already exists.";
            return "";
        }
    std::string ic = core::trim(icon);
    if (ic.empty() || ic.rfind("fa-", 0) != 0 || ic.size() > 40) ic = "fa-user-gear";
    db::exec("INSERT INTO custom_roles (key, label, icon, hall_bound, created_at) VALUES (?,?,?,?,?)",
             {key, label, ic, hall_bound, core::real_now()});
    load();
    return key;
}

bool delete_custom_role(const std::string& key, std::string& error) {
    if (consts::is_builtin_role(key)) {
        error = "Built-in roles cannot be deleted.";
        return false;
    }
    int64_t n = db::scalar_int("SELECT COUNT(id) FROM users WHERE role = ?", {key});
    if (n > 0) {
        error = std::to_string(n) + " user(s) still have this role — give them another role first.";
        return false;
    }
    db::exec("DELETE FROM custom_roles WHERE key = ?", {key});
    db::exec("DELETE FROM role_permissions WHERE role = ?", {key});
    load();
    return true;
}

void set_current(const std::string& mod) { t_current = mod; }
const std::string& current() { return t_current; }

void create_tables() {
    db::exec_script(R"SQL(
CREATE TABLE IF NOT EXISTS role_permissions (
	role VARCHAR(30) NOT NULL, module VARCHAR(30) NOT NULL, level INTEGER NOT NULL, updated_by INTEGER, updated_at DATETIME,
	PRIMARY KEY (role, module));
CREATE TABLE IF NOT EXISTS user_permissions (
	user_id INTEGER NOT NULL, module VARCHAR(30) NOT NULL, level INTEGER NOT NULL, updated_by INTEGER, updated_at DATETIME,
	PRIMARY KEY (user_id, module), FOREIGN KEY(user_id) REFERENCES users (id));
CREATE TABLE IF NOT EXISTS custom_roles (
	key VARCHAR(30) NOT NULL, label VARCHAR(60) NOT NULL, icon VARCHAR(40), hall_bound BOOLEAN NOT NULL DEFAULT 1,
	created_at DATETIME, PRIMARY KEY (key));
)SQL");
}

void load() {
    State st;
    db::each("SELECT role, module, level FROM role_permissions", {}, [&](const db::Row& r) {
        st.roles[{r.s("role"), r.s("module")}] = clamp_level(module(r.s("module")), static_cast<int>(r.i("level")));
    });
    db::each("SELECT user_id, module, level FROM user_permissions", {}, [&](const db::Row& r) {
        st.users[{r.i("user_id"), r.s("module")}] = clamp_level(module(r.s("module")), static_cast<int>(r.i("level")));
    });
    std::vector<consts::Role> custom;
    db::each("SELECT key, label, icon, hall_bound FROM custom_roles ORDER BY created_at, key", {}, [&](const db::Row& r) {
        custom.push_back({r.s("key"), r.s("label"), r.os("icon").value_or("fa-user-gear"), r.b("hall_bound")});
    });
    consts::set_custom_roles(std::move(custom));
    std::unique_lock lk(g_mu);
    g_state = std::move(st);
    g_loaded = true;
}

}  // namespace perms
