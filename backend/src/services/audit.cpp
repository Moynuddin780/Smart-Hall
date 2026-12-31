#include "services/audit.hpp"

#include <iostream>
#include <map>

#include "core/strings.hpp"
#include "db/sqlite.hpp"

namespace audit {

void create_tables() {
    db::exec_script(R"SQL(
CREATE TABLE IF NOT EXISTS audit_log (
	id INTEGER NOT NULL, user_id INTEGER, username VARCHAR(60), role VARCHAR(30), endpoint VARCHAR(60), action VARCHAR(120),
	detail VARCHAR(300), ip VARCHAR(60), status INTEGER, created_at DATETIME, PRIMARY KEY (id));
CREATE INDEX IF NOT EXISTS ix_audit_log_created_at ON audit_log (created_at);
CREATE INDEX IF NOT EXISTS ix_audit_log_user_id ON audit_log (user_id);
)SQL");
}

std::string action_label(const std::string& ep) {
    static const std::map<std::string, std::string> k = {
        {"auth.login", "Signed in"},
        {"auth.login_failed", "Failed sign-in"},
        {"auth.register", "Registered (sign-in page)"},
        {"auth.forgot", "Asked for a password reset code"},
        {"auth.forgot_verify", "Reset password with a code"},
        {"auth.change_password", "Changed password"},
        {"auth.account", "Updated own account"},
        {"students.add", "Added a student"},
        {"students.edit", "Edited a student"},
        {"students.delete", "Deleted a student"},
        {"students.reset_password", "Reset a student's password"},
        {"students.photos", "Uploaded face photos"},
        {"students.delete_photo", "Deleted a face photo"},
        {"staff.add", "Added a staff account"},
        {"staff.edit", "Edited a staff account"},
        {"staff.delete", "Removed a staff account"},
        {"gate.start", "Started a gate camera"},
        {"gate.stop", "Stopped a gate camera"},
        {"gate.manual", "Logged entry/exit by hand"},
        {"gate.delete_log", "Deleted a movement log"},
        {"gate.resolve_alert", "Resolved an alert"},
        {"gate.resolve_all", "Resolved all alerts"},
        {"meals.manual_mark", "Marked a meal by hand"},
        {"api.override_meal", "Changed a student's meal"},
        {"billing.add_expenses", "Added bazar expenses"},
        {"billing.delete_expense", "Deleted an expense"},
        {"billing.month_settings", "Changed billing month"},
        {"billing.add_payment", "Recorded a payment"},
        {"billing.delete_payment", "Deleted a payment"},
        {"service.start", "Started a meal service"},
        {"service.end", "Ended a meal service"},
        {"service.mark", "Served a meal"},
        {"service.undo", "Undid a served meal"},
        {"kitchen.post_menu", "Posted today's menu"},
        {"routine.edit", "Changed the food routine"},
        {"complaints.update", "Updated a complaint"},
        {"complaints.mine", "Filed a complaint"},
        {"complaints.reopen", "Reopened a complaint"},
        {"board.new", "Posted a notice"},
        {"board.edit", "Edited a notice"},
        {"board.delete", "Deleted a notice"},
        {"notices.compose", "Sent a message"},
        {"settings.index", "Changed system settings"},
        {"cameras.config_api", "Saved camera settings"},
        {"cameras.test", "Tested a camera URL"},
        {"cameras.dining_start", "Started a dining camera"},
        {"cameras.dining_stop", "Stopped a dining camera"},
        {"camsetup.save", "Saved a camera (setup)"},
        {"camsetup.delete", "Removed a camera"},
        {"camsetup.move", "Re-ordered cameras"},
        {"ai.upload", "Uploaded part of an AI model"},
        {"ai.add", "Added an AI model"},
        {"ai.edit", "Edited an AI model"},
        {"ai.delete", "Deleted an AI model"},
        {"ai.test", "Tested an AI model"},
        {"ai.review", "Reviewed AI events"},
        {"ai.delete_event", "Deleted an AI event"},
        {"perms.save", "Changed role permissions"},
        {"perms.reset", "Reset role permissions"},
        {"perms.user_save", "Changed a user's permissions"},
        {"perms.role_add", "Added a custom role"},
        {"perms.role_delete", "Deleted a custom role"},
        {"student.toggle_meal", "Changed own meal"},
        {"student.meal_range", "Changed own meals (range)"},
        {"student.profile", "Updated own profile"},
    };
    auto it = k.find(ep);
    if (it != k.end()) return it->second;
    return ep;
}

std::string area_of(const std::string& ep) {
    auto dot = ep.find('.');
    return dot == std::string::npos ? ep : ep.substr(0, dot);
}

void log(const std::optional<models::User>& user, const std::string& username, const std::string& endpoint,
         const std::string& action, const std::string& detail, const std::string& ip, int status) {
    try {
        db::exec("INSERT INTO audit_log (user_id, username, role, endpoint, action, detail, ip, status, created_at) "
                 "VALUES (?,?,?,?,?,?,?,?,?)",
                 {user ? db::Param(user->id) : db::Param(), user ? user->username : username, user ? user->role : std::string(),
                  endpoint, action.empty() ? action_label(endpoint) : action, detail.substr(0, 300), ip,
                  static_cast<int64_t>(status), core::real_now()});
    } catch (const std::exception& e) {   // the log must never break the request it describes
        std::cerr << "[audit] " << e.what() << std::endl;
    }
}

void cleanup(int keep_days) {
    try {
        db::exec("DELETE FROM audit_log WHERE created_at < ?", {core::real_now() - core::TimeDelta::days(keep_days)});
    } catch (const std::exception& e) {
        std::cerr << "[audit] cleanup: " << e.what() << std::endl;
    }
}

}  // namespace audit
