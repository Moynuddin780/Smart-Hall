#include "services/accounts.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <deque>
#include <map>
#include <mutex>
#include <random>

#include "core/datetime.hpp"
#include "core/strings.hpp"
#include "db/sqlite.hpp"
#include "security/passwords.hpp"
#include "services/messaging.hpp"

namespace accounts {

using models::User;

void create_tables() {
    db::exec_script(R"SQL(
CREATE TABLE IF NOT EXISTS account_requests (
	id INTEGER NOT NULL, kind VARCHAR(10) NOT NULL, status VARCHAR(10) NOT NULL DEFAULT 'pending', role VARCHAR(20),
	hall VARCHAR(20), user_id INTEGER, student_id VARCHAR(60), full_name VARCHAR(120), email VARCHAR(120), phone VARCHAR(30),
	faculty VARCHAR(120), department VARCHAR(120), batch VARCHAR(20), designation VARCHAR(80), room_no VARCHAR(20),
	password_hash VARCHAR(256) NOT NULL, contact_ok BOOLEAN NOT NULL DEFAULT 0, note VARCHAR(255), ip VARCHAR(64),
	created_at DATETIME, handled_by INTEGER, handled_at DATETIME, PRIMARY KEY (id));
CREATE INDEX IF NOT EXISTS ix_account_requests_user_id ON account_requests (user_id);
CREATE TABLE IF NOT EXISTS password_otps (
	id INTEGER NOT NULL, user_id INTEGER NOT NULL, token VARCHAR(64) NOT NULL, code_hash VARCHAR(256) NOT NULL,
	channel VARCHAR(10) NOT NULL, dest VARCHAR(120), attempts INTEGER NOT NULL DEFAULT 0, used BOOLEAN NOT NULL DEFAULT 0,
	ip VARCHAR(64), created_at DATETIME, expires_at DATETIME, PRIMARY KEY (id));
CREATE UNIQUE INDEX IF NOT EXISTS ix_password_otps_token ON password_otps (token);
CREATE INDEX IF NOT EXISTS ix_password_otps_user ON password_otps (user_id, created_at);
)SQL");
}

namespace {

constexpr size_t kBurst = 8;
constexpr auto kWindow = std::chrono::minutes(10);
std::mutex g_mu;
std::map<std::string, std::deque<std::chrono::steady_clock::time_point>> g_hits;

bool rate_limited(const std::string& ip) {
    std::lock_guard lk(g_mu);
    auto now = std::chrono::steady_clock::now();
    if (g_hits.size() > 5000) g_hits.clear();
    auto& q = g_hits[ip];
    while (!q.empty() && now - q.front() > kWindow) q.pop_front();
    if (q.size() >= kBurst) return true;
    q.push_back(now);
    return false;
}

std::string digits(const std::string& s) {
    std::string d;
    for (unsigned char ch : s)
        if (std::isdigit(ch)) d += static_cast<char>(ch);
    return d;
}
bool phone_ok(const std::string& s) {
    if (s.size() > 20) return false;
    for (unsigned char ch : s)
        if (!std::isdigit(ch) && ch != '+' && ch != '-' && ch != ' ') return false;
    auto d = digits(s);
    return d.size() >= 8 && d.size() <= 15;
}
bool email_ok(const std::string& s) {
    auto at = s.find('@');
    return s.size() <= 120 && at != std::string::npos && at > 0 && s.find('.', at) != std::string::npos &&
           s.find_first_of(" \t<>\"'\r\n") == std::string::npos && s.back() != '.';
}
std::string norm(const std::string& s) { return core::lower(core::trim(s)); }

std::string mask_email(const std::string& e) {
    auto at = e.find('@');
    if (at == std::string::npos || at == 0) return "";
    return e.substr(0, 1) + std::string(std::max<size_t>(at - 1, 3), '*') + e.substr(at);
}
std::string mask_phone(const std::string& p) {
    auto d = digits(p);
    if (d.size() < 6) return "";
    return d.substr(0, 3) + std::string(d.size() - 6, '*') + d.substr(d.size() - 3);
}

std::optional<User> find_account(const std::string& ident) {
    if (ident.empty()) return std::nullopt;
    auto u = db::one<User>("SELECT * FROM users WHERE username = ? COLLATE NOCASE OR lower(email) = lower(?) ORDER BY id LIMIT 1",
                           {ident, ident}, User::from_row);
    if (!u) {
        auto sp = db::one<models::StudentProfile>("SELECT * FROM student_profiles WHERE meal_id = ? OR student_id = ? COLLATE NOCASE",
                                                  {core::upper(ident), ident}, models::StudentProfile::from_row);
        if (sp) u = models::user_by_id(sp->user_id);
    }
    return u;
}

std::string password_error(const std::string& pw, const std::string& confirm) {
    if (core::u8_len(pw) < 6) return "Password must be at least 6 characters.";
    if (pw.size() > 128) return "Password is too long (128 characters at most).";
    if (pw != confirm) return "The two passwords do not match.";
    return "";
}

void log_event(const std::string& kind, const User& u, const std::string& ip, const std::string& note) {
    db::exec("INSERT INTO account_requests (kind, status, role, hall, user_id, student_id, full_name, email, phone, password_hash, ip, note, "
             "created_at, handled_at) VALUES (?, 'approved', ?, ?, ?, ?, ?, ?, ?, '', ?, ?, ?, ?)",
             {kind, u.role, u.hall, u.id, u.username, u.full_name, u.email, u.phone, core::u8_take(ip, 64), note, core::now(), core::now()});
}

std::string six_digits() {
    std::string raw = core::random_hex(8);
    uint64_t v = std::stoull(raw.substr(0, 15), nullptr, 16);
    std::string s = std::to_string(v % 1000000);
    return std::string(6 - s.size(), '0') + s;
}

}  // namespace

bool is_registered(const User& u) {
    if (!u.is_resident()) return true;   // staff accounts are made by the office with their own password
    if (u.last_login) return true;
    return db::scalar_int("SELECT COUNT(*) FROM account_requests WHERE kind = 'register' AND status = 'approved' AND user_id = ?", {u.id}) > 0;
}

std::string register_resident(const http::MultiDict& f, const std::string& ip, std::string& login_id) {
    std::string hall = core::trim(f.get("hall"));
    std::string sid = core::trim(f.get("student_id"));
    std::string room = core::trim(f.get("room_no"));
    std::string phone = core::trim(f.get("phone"));
    std::string email = core::lower(core::trim(f.get("email")));
    if (hall.empty()) return "Please choose your hall.";
    if (sid.empty() || sid.size() > 30) return "Please enter your Student ID (or Teacher ID).";
    if (!phone_ok(phone)) return "Please enter a valid mobile number (8–15 digits).";
    if (!email.empty() && !email_ok(email)) return "Please enter a valid e-mail address, or leave it empty.";
    if (auto e = password_error(f.get("password"), f.get("confirm_password")); !e.empty()) return e;
    if (!core::trim(f.get("website")).empty()) return "Registration failed.";
    if (rate_limited(ip)) return "Too many attempts from this device. Please wait a few minutes and try again.";

    auto p = db::one<models::StudentProfile>("SELECT * FROM student_profiles WHERE student_id = ? COLLATE NOCASE", {sid},
                                             models::StudentProfile::from_row);
    auto u = p ? models::user_by_id(p->user_id) : std::nullopt;
    const std::string not_listed = "ID " + sid + " is not in this hall's resident list. Registration opens only after the hall office "
                                   "allots your seat and adds you — please contact the hall office.";
    if (!p || !u || !u->is_resident() || p->hall != hall) return not_listed;
    if (p->room_no && !core::trim(*p->room_no).empty() && norm(*p->room_no) != norm(room))
        return "The details do not match the hall's record (check your hall and room number), or contact the hall office.";
    if (!u->is_active) return "This account is disabled. Please contact the hall office.";
    if (is_registered(*u)) return "ID " + sid + " is already registered. Sign in, or use “Forgot password?”.";
    if (!email.empty() && db::scalar_int("SELECT COUNT(*) FROM users WHERE lower(email) = ? AND id <> ?", {email, u->id}))
        return "This e-mail address already belongs to another account.";

    db::Transaction tx;
    u->set_password(f.get("password"));
    u->must_change_password = false;
    u->phone = phone;
    if (!email.empty()) u->email = email;
    models::update(*u);
    log_event("register", *u, ip, "Registered from the sign-in page");
    tx.commit();
    login_id = u->username;
    return "";
}

Channels channels_for(const std::string& ident) {
    Channels c;
    auto u = find_account(core::u8_take(core::trim(ident), 60));
    if (!u || !u->is_active || u->role == "superadmin" || !is_registered(*u)) return c;
    c.found = true;
    if (u->email && messaging::email_enabled()) c.email = mask_email(*u->email);
    if (u->phone && messaging::sms_enabled()) c.phone = mask_phone(*u->phone);
    return c;
}

std::string send_reset_code(const std::string& ident_raw, const std::string& channel, const std::string& ip, OtpSent& out) {
    std::string ident = core::u8_take(core::trim(ident_raw), 60);
    if (ident.empty()) return "Please enter your username, Student ID or meal ID.";
    if (rate_limited(ip)) return "Too many attempts from this device. Please wait a few minutes and try again.";
    auto u = find_account(ident);
    if (!u || !u->is_active || u->role == "superadmin") return "No registered account was found for “" + ident + "”.";
    if (!is_registered(*u)) return "This ID is not registered yet. Use “Create an account” first.";
    // at most one code a minute and 5 an hour per account
    auto now = core::now();
    if (db::scalar_int("SELECT COUNT(*) FROM password_otps WHERE user_id = ? AND created_at > ?", {u->id, now - core::TimeDelta::minutes(1)}))
        return "A code was just sent. Please wait a minute before asking for another.";
    if (db::scalar_int("SELECT COUNT(*) FROM password_otps WHERE user_id = ? AND created_at > ?", {u->id, now - core::TimeDelta::minutes(60)}) >= 5)
        return "Too many codes were sent for this account. Try again in an hour, or contact the hall office.";
    std::string code = six_digits();
    std::string text = "Smart Hall password reset code: " + code + ". It is valid for 10 minutes. Do not share it with anyone.";
    bool sent = false;
    std::string dest;
    if (channel == "sms") {
        if (!u->phone || !messaging::sms_enabled()) return "SMS is not available for this account. Choose e-mail, or contact the hall office.";
        sent = messaging::send_sms(*u->phone, text);
        dest = mask_phone(*u->phone);
    } else {
        if (!u->email || !messaging::email_enabled()) return "No e-mail address is saved on this account. Choose SMS, or contact the hall office.";
        sent = messaging::send_email(*u->email, "Your Smart Hall password reset code",
                                     "Hello " + u->full_name + ",\n\n" + text + "\n\nIf you did not ask for it, ignore this message.\n\n— Smart Hall");
        dest = mask_email(*u->email);
    }
    if (!sent) return "The code could not be sent right now. Please try again later, or contact the hall office.";
    out.token = core::random_token(40);
    out.dest = dest;
    db::exec("UPDATE password_otps SET used = 1 WHERE user_id = ? AND used = 0", {u->id});
    db::exec("INSERT INTO password_otps (user_id, token, code_hash, channel, dest, ip, created_at, expires_at) VALUES (?,?,?,?,?,?,?,?)",
             {u->id, out.token, security::hash_password(code), channel == "sms" ? "sms" : "email", dest, core::u8_take(ip, 64), now,
              now + core::TimeDelta::minutes(10)});
    return "";
}

std::string reset_with_code(const std::string& token, const std::string& code_raw, const std::string& pw, const std::string& confirm,
                            std::string& username) {
    struct Row { int64_t id, user_id, attempts; bool used; core::DateTime expires; std::string hash; };
    auto r = db::one<Row>("SELECT * FROM password_otps WHERE token = ?", {core::u8_take(token, 64)}, [](const db::Row& x) {
        return Row{x.i("id"), x.i("user_id"), x.i("attempts"), x.b("used"), x.dt("expires_at"), x.s("code_hash")};
    });
    if (!r || r->used) return "This reset session has ended. Please ask for a new code.";
    if (r->expires < core::now()) return "The code has expired. Please ask for a new one.";
    if (r->attempts >= 5) return "Too many wrong codes. Please ask for a new one.";
    std::string code = digits(code_raw);
    if (code.size() != 6 || !security::check_password(r->hash, code)) {
        db::exec("UPDATE password_otps SET attempts = attempts + 1 WHERE id = ?", {r->id});
        int left = static_cast<int>(4 - r->attempts);
        return left > 0 ? "Wrong code. " + std::to_string(left) + " tr" + (left == 1 ? "y" : "ies") + " left." : "Wrong code. Please ask for a new one.";
    }
    if (auto e = password_error(pw, confirm); !e.empty()) return e;
    auto u = models::user_by_id(r->user_id);
    if (!u || !u->is_active) return "This account is not available.";
    db::Transaction tx;
    u->set_password(pw);
    u->must_change_password = false;
    models::update(*u);
    db::exec("UPDATE password_otps SET used = 1 WHERE user_id = ?", {u->id});
    db::exec("DELETE FROM web_sessions WHERE user_id = ?", {u->id});
    log_event("reset", *u, "", "Password reset with a one-time code");
    tx.commit();
    username = u->username;
    return "";
}

}  // namespace accounts
