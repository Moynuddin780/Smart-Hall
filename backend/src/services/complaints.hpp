// Complaint routing: every category of a hall has the people who solve it (an electrician for "Electrical",
// the dining manager for "Food Quality" …). A resident's complaint lands in the task list of those people;
// whoever fixes it ticks it solved and the resident gets a notification. The hall admin and the provost see
// every category. A category nobody solves yet goes to the hall office (the hall admins are notified).
//
//   complaint_handlers (hall, category, user_id)    who solves what, per hall
//   complaint_photos   (complaint_id, file, kind)   "report" = sent with the complaint, "fix" = after the repair
//   complaints.assigned_to                          one person the hall office picked (else the whole category team)
#pragma once
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "db/sqlite.hpp"
#include "http/http.hpp"
#include "models/models.hpp"

namespace complaints {

void create_tables();
void migrate();   // older category keys → the new ones (once)

// ── who solves what ──
std::vector<models::User> handlers(const std::string& hall, const std::string& category);   // active accounts, by name
std::vector<int64_t> handler_ids(const std::string& hall, const std::string& category);
std::map<std::string, std::vector<models::User>> routing(const std::string& hall);         // category → people
void add_handler(const std::string& hall, const std::string& category, int64_t user_id, int64_t by);
void remove_handler(const std::string& hall, const std::string& category, int64_t user_id);
std::vector<std::string> categories_of(int64_t user_id, const std::string& hall);           // what the user solves in a hall
std::vector<std::pair<std::string, std::string>> assignments_of(int64_t user_id);           // (hall, category)
void set_user_categories(int64_t user_id, const std::string& hall, const std::vector<std::string>& cats, int64_t by);
void forget_user(int64_t user_id);   // account deleted: no longer solves anything, assigned complaints go back to the team
// staff who may be picked as solvers in a hall (active, not residents, not the super admin / registrar)
std::vector<models::User> candidates(const std::string& hall);

// ── task lists ──
// complaints this user solves: assigned to them, or (not assigned to anyone) in one of their categories
std::string task_condition(const models::User& u, db::Params& p, const std::string& alias = "c");
bool can_solve(const models::User& u, const models::Complaint& c);       // assigned to them, or (unassigned) their category
bool has_tasks(const models::User& u);                                   // solves something / has something assigned
int64_t open_task_count(const models::User& u);
std::vector<models::User> team_of(const models::Complaint& c);           // the assignee, else the category team

// ── photos ──
struct Photo {
    int64_t id = 0, complaint_id = 0;
    std::string file, kind;
    models::OptInt uploaded_by;
    models::OptDT created_at;
};
std::vector<Photo> photos(int64_t complaint_id);
std::optional<Photo> photo(int64_t photo_id);
// saves up to `limit` images; returns the stored file names (JPEG, longest side 1600 px)
std::vector<std::string> save_photos(int64_t complaint_id, const std::vector<const http::UploadedFile*>& files,
                                     const std::string& kind, int64_t by, int limit);
void delete_complaint(int64_t complaint_id);   // row, timeline and every photo

// ── notifications ──
// a new complaint (or one moved to another category / person): the people who solve it, else the hall office
void notify_team(const models::Complaint& c, const std::string& link, std::optional<int64_t> sender, bool moved = false);
std::vector<int64_t> hall_office(const std::string& hall);   // hall admins (people with complaint "edit" in the hall)

std::string category_text(const std::string& key);           // "💡 Electrical"

}  // namespace complaints
