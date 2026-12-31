#include "services/complaints.hpp"

#include <algorithm>
#include <set>

#include "core/strings.hpp"
#include "services/attachments.hpp"
#include "services/constants.hpp"
#include "services/notify.hpp"
#include "services/permissions.hpp"

namespace complaints {

using models::Complaint;
using models::User;

void create_tables() {
    db::exec_script(R"SQL(
CREATE TABLE IF NOT EXISTS complaint_handlers (
	hall VARCHAR(20) NOT NULL, category VARCHAR(30) NOT NULL, user_id INTEGER NOT NULL, created_by INTEGER, created_at DATETIME,
	PRIMARY KEY (hall, category, user_id), FOREIGN KEY(user_id) REFERENCES users (id));
CREATE INDEX IF NOT EXISTS ix_complaint_handlers_user ON complaint_handlers (user_id);
CREATE TABLE IF NOT EXISTS complaint_photos (
	id INTEGER NOT NULL, complaint_id INTEGER NOT NULL, file VARCHAR(255) NOT NULL, kind VARCHAR(10) NOT NULL DEFAULT 'report',
	uploaded_by INTEGER, created_at DATETIME, PRIMARY KEY (id), FOREIGN KEY(complaint_id) REFERENCES complaints (id));
CREATE INDEX IF NOT EXISTS ix_complaint_photos_complaint ON complaint_photos (complaint_id);
CREATE INDEX IF NOT EXISTS ix_complaints_category ON complaints (hall, category);
CREATE INDEX IF NOT EXISTS ix_complaints_assigned_to ON complaints (assigned_to);
)SQL");
}

void migrate() {
    if (db::scalar_int("SELECT COUNT(*) FROM settings WHERE \"key\" = 'complaint_categories_v2'") > 0) return;
    db::Transaction tx;
    // the old form's categories become the new ones; old photos join the photo list
    for (auto& c : consts::complaint_categories()) {
        if (!c.legacy) continue;
        std::string to = consts::complaint_category_alias(c.key);
        if (to != c.key && to != "other") db::exec("UPDATE complaints SET category = ? WHERE category = ?", {to, c.key});
    }
    db::exec("INSERT INTO complaint_photos (complaint_id, file, kind, uploaded_by, created_at) "
             "SELECT id, photo, 'report', user_id, created_at FROM complaints WHERE photo IS NOT NULL AND photo != '' "
             "AND id NOT IN (SELECT complaint_id FROM complaint_photos)");
    db::exec("INSERT INTO settings (\"key\", value) VALUES ('complaint_categories_v2', '1')");
    tx.commit();
}

// ── who solves what ──────────────────────────────────────────────────────────
std::vector<User> handlers(const std::string& hall, const std::string& category) {
    return db::all<User>("SELECT u.* FROM complaint_handlers h JOIN users u ON u.id = h.user_id "
                         "WHERE h.hall = ? AND h.category = ? AND u.is_active = 1 ORDER BY u.full_name",
                         {hall, category}, User::from_row);
}

std::vector<int64_t> handler_ids(const std::string& hall, const std::string& category) {
    std::vector<int64_t> out;
    for (auto& u : handlers(hall, category)) out.push_back(u.id);
    return out;
}

std::map<std::string, std::vector<User>> routing(const std::string& hall) {
    std::map<std::string, std::vector<User>> out;
    db::each("SELECT h.category, u.* FROM complaint_handlers h JOIN users u ON u.id = h.user_id "
             "WHERE h.hall = ? AND u.is_active = 1 ORDER BY u.full_name",
             {hall}, [&](const db::Row& r) { out[r.s("category")].push_back(User::from_row(r)); });
    return out;
}

void add_handler(const std::string& hall, const std::string& category, int64_t user_id, int64_t by) {
    db::exec("INSERT OR IGNORE INTO complaint_handlers (hall, category, user_id, created_by, created_at) VALUES (?,?,?,?,?)",
             {hall, category, user_id, by, core::real_now()});
}

void remove_handler(const std::string& hall, const std::string& category, int64_t user_id) {
    db::exec("DELETE FROM complaint_handlers WHERE hall = ? AND category = ? AND user_id = ?", {hall, category, user_id});
}

std::vector<std::string> categories_of(int64_t user_id, const std::string& hall) {
    std::set<std::string> have;
    db::each("SELECT category FROM complaint_handlers WHERE user_id = ? AND hall = ?", {user_id, hall},
             [&](const db::Row& r) { have.insert(r.s(0)); });
    std::vector<std::string> out;   // in form order
    for (auto& c : consts::complaint_categories())
        if (have.count(c.key)) out.push_back(c.key);
    return out;
}

std::vector<std::pair<std::string, std::string>> assignments_of(int64_t user_id) {
    std::vector<std::pair<std::string, std::string>> out;
    db::each("SELECT hall, category FROM complaint_handlers WHERE user_id = ? ORDER BY hall, category", {user_id},
             [&](const db::Row& r) { out.emplace_back(r.s(0), r.s(1)); });
    return out;
}

void set_user_categories(int64_t user_id, const std::string& hall, const std::vector<std::string>& cats, int64_t by) {
    db::Transaction tx;
    db::exec("DELETE FROM complaint_handlers WHERE user_id = ? AND hall = ?", {user_id, hall});
    for (auto& k : cats)
        if (auto c = consts::complaint_category(k); c && !c->legacy) add_handler(hall, k, user_id, by);
    tx.commit();
}

void forget_user(int64_t user_id) {
    db::exec("DELETE FROM complaint_handlers WHERE user_id = ?", {user_id});
    db::exec("UPDATE complaints SET assigned_to = NULL WHERE assigned_to = ?", {user_id});
}

std::vector<User> candidates(const std::string& hall) {
    return db::all<User>("SELECT * FROM users WHERE is_active = 1 AND role NOT IN ('student', 'teacher', 'superadmin', 'registrar') "
                         "AND (hall = ? OR hall IS NULL OR hall = '') ORDER BY CASE role WHEN 'support' THEN 0 ELSE 1 END, full_name",
                         {hall}, User::from_row);
}

// ── task lists ───────────────────────────────────────────────────────────────
std::string task_condition(const User& u, db::Params& p, const std::string& a) {
    p.emplace_back(u.id);
    p.emplace_back(u.id);
    return "(" + a + ".assigned_to = ? OR (" + a + ".assigned_to IS NULL AND EXISTS (SELECT 1 FROM complaint_handlers h WHERE h.user_id = ? "
           "AND h.hall = " + a + ".hall AND h.category = " + a + ".category)))";
}

bool can_solve(const User& u, const Complaint& c) {
    if (consts::is_resident_role(u.role) || !u.is_active) return false;
    if (c.assigned_to) return *c.assigned_to == u.id;
    return db::scalar_int("SELECT COUNT(*) FROM complaint_handlers WHERE user_id = ? AND hall = ? AND category = ?",
                          {u.id, c.hall, c.category}) > 0;
}

bool has_tasks(const User& u) {
    if (consts::is_resident_role(u.role)) return false;
    return db::scalar_int("SELECT COUNT(*) FROM complaint_handlers WHERE user_id = ?", {u.id}) > 0 ||
           db::scalar_int("SELECT COUNT(*) FROM complaints WHERE assigned_to = ?", {u.id}) > 0;
}

int64_t open_task_count(const User& u) {
    if (consts::is_resident_role(u.role)) return 0;
    db::Params p;
    std::string cond = task_condition(u, p);
    return db::scalar_int("SELECT COUNT(c.id) FROM complaints c WHERE c.status IN ('pending', 'in_progress') AND " + cond, p);
}

std::vector<User> team_of(const Complaint& c) {
    if (c.assigned_to) {
        auto u = models::user_by_id(*c.assigned_to);
        if (u && u->is_active) return {*u};
    }
    return handlers(c.hall, c.category);
}

// ── photos ───────────────────────────────────────────────────────────────────
namespace {
Photo photo_from(const db::Row& r) {
    Photo p;
    p.id = r.i("id");
    p.complaint_id = r.i("complaint_id");
    p.file = r.s("file");
    p.kind = r.s("kind");
    p.uploaded_by = r.oi("uploaded_by");
    p.created_at = r.odt("created_at");
    return p;
}
}  // namespace

std::vector<Photo> photos(int64_t complaint_id) {
    return db::all<Photo>("SELECT * FROM complaint_photos WHERE complaint_id = ? ORDER BY id", {complaint_id}, photo_from);
}

std::optional<Photo> photo(int64_t photo_id) {
    return db::one<Photo>("SELECT * FROM complaint_photos WHERE id = ?", {photo_id}, photo_from);
}

std::vector<std::string> save_photos(int64_t complaint_id, const std::vector<const http::UploadedFile*>& files,
                                     const std::string& kind, int64_t by, int limit) {
    std::vector<std::string> out;
    int64_t have = db::scalar_int("SELECT COUNT(*) FROM complaint_photos WHERE complaint_id = ? AND kind = ?", {complaint_id, kind});
    for (auto* f : files) {
        if (static_cast<int64_t>(out.size()) + have >= limit) break;
        if (!f || f->filename.empty()) continue;
        auto name = attachments::save(f, (kind == "fix" ? "fix" : "cmp") + std::to_string(complaint_id));
        if (!name) continue;
        db::exec("INSERT INTO complaint_photos (complaint_id, file, kind, uploaded_by, created_at) VALUES (?,?,?,?,?)",
                 {complaint_id, *name, kind, by, core::real_now()});
        out.push_back(*name);
    }
    return out;
}

void delete_complaint(int64_t complaint_id) {
    for (auto& p : photos(complaint_id)) attachments::remove(p.file);
    if (auto c = db::one<Complaint>("SELECT * FROM complaints WHERE id = ?", {complaint_id}, Complaint::from_row)) attachments::remove(c->photo);
    db::exec("DELETE FROM complaint_photos WHERE complaint_id = ?", {complaint_id});
    db::exec("DELETE FROM complaint_updates WHERE complaint_id = ?", {complaint_id});
    db::exec("DELETE FROM complaints WHERE id = ?", {complaint_id});
}

// ── notifications ────────────────────────────────────────────────────────────
std::vector<int64_t> hall_office(const std::string& hall) {
    std::vector<int64_t> out;
    for (auto& u : db::all<User>("SELECT * FROM users WHERE is_active = 1 AND hall = ? AND role NOT IN ('student', 'teacher') ORDER BY id",
                                 {hall}, User::from_row))
        if (perms::can(u, "complaints", perms::EDIT)) out.push_back(u.id);
    if (out.empty())   // no hall admin: the super admin
        for (auto& u : db::all<User>("SELECT * FROM users WHERE is_active = 1 AND role = 'superadmin' ORDER BY id", {}, User::from_row))
            out.push_back(u.id);
    return out;
}

std::string category_text(const std::string& key) {
    auto c = consts::complaint_category(key);
    return c ? c->emoji + " " + c->label : key;
}

void notify_team(const Complaint& c, const std::string& link, std::optional<int64_t> sender, bool moved) {
    auto team = team_of(c);
    auto from = models::user_by_id(c.user_id);
    std::string who = from ? from->full_name : "A resident";
    if (from && from->is_teacher()) who += " (teacher)";
    std::string where = c.location && !c.location->empty() ? " · " + *c.location : "";
    std::string body = who + where + "\n\n" + core::u8_take(c.description, 600);
    if (from && from->phone && !from->phone->empty()) body += "\n\nPhone: " + *from->phone;
    std::string urgent = c.priority == "urgent" ? "🚨 Urgent — " : "";
    if (!team.empty()) {
        std::vector<int64_t> ids;
        for (auto& u : team) ids.push_back(u.id);
        notify::send(ids, urgent + (moved ? "Complaint moved to you " : "New complaint ") + c.ticket() + " · " + category_text(c.category) + ": " + c.subject,
                     body, c.priority == "urgent" ? "danger" : "warning", link, sender);
        return;
    }
    // nobody solves this category in the hall yet: the hall office takes it
    notify::send(hall_office(c.hall),
                 urgent + "No solver for " + category_text(c.category) + " — " + c.ticket() + ": " + c.subject,
                 body + "\n\nNobody is set to solve " + consts::complaint_category_label(c.category) + " complaints in " +
                     consts::hall(c.hall)->name + ". Pick someone on the Complaint Routing page, or handle it from the hall office.",
                 "warning", link, sender);
}

}  // namespace complaints
