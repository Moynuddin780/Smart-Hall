// Permissions dashboard (super admin): what every user level may do (none / view / edit per feature), custom
// user levels, single-user exceptions — and the activity log (who changed what, when).
#include <algorithm>

#include "core/strings.hpp"
#include "routes/routes.hpp"
#include "services/audit.hpp"
#include "services/constants.hpp"
#include "services/permissions.hpp"

namespace routes {

using namespace app;

namespace {
const std::vector<std::string> kSuper{"superadmin"};

json modules_json() {
    json out = json::array();
    for (auto& m : perms::modules())
        out.push_back({{"key", m.key}, {"label", m.label}, {"icon", m.icon}, {"group", m.group}, {"view_hint", m.view_hint},
                       {"edit_hint", m.edit_hint}, {"has_edit", m.has_edit}});
    return out;
}

json roles_json() {
    json out = json::array();
    for (auto& r : perms::matrix_roles()) {
        json levels = json::object(), defaults = json::object();
        for (auto& m : perms::modules()) {
            levels[m.key] = perms::role_level(r.key, m.key);
            defaults[m.key] = perms::default_level(r.key, m.key);
        }
        out.push_back({{"key", r.key}, {"label", r.label}, {"icon", r.icon}, {"hall_bound", r.hall_bound},
                       {"custom", !consts::is_builtin_role(r.key)}, {"levels", levels}, {"defaults", defaults},
                       {"users", db::scalar_int("SELECT COUNT(id) FROM users WHERE role = ? AND is_active = 1", {r.key})}});
    }
    return out;
}

json user_brief(const models::User& u) {
    return {{"id", u.id}, {"username", u.username}, {"name", u.full_name}, {"role", u.role}, {"role_label", u.role_label()},
            {"hall", u.hall.value_or("")}, {"active", u.is_active}, {"overrides", perms::override_count(u.id)}};
}

int level_of(const json& v) {
    if (v.is_number()) return static_cast<int>(v.get<double>());
    if (v.is_string()) {
        std::string s = v.get<std::string>();
        if (s == "edit" || s == "2") return 2;
        if (s == "view" || s == "1") return 1;
    }
    return 0;
}
}  // namespace

void register_perms(App& a) {
    a.route("perms.index", "/admin/permissions", GET, roles_required(kSuper), [](Ctx& c) {
        json staff = json::array();
        for (auto& u : db::all<models::User>("SELECT * FROM users WHERE role NOT IN ('student', 'teacher', 'superadmin') ORDER BY role, hall, full_name", {},
                                             models::User::from_row))
            staff.push_back(user_brief(u));
        json halls = json::object();
        for (auto& h : consts::halls()) halls[h.key] = h.short_name;
        json data = {{"modules", modules_json()}, {"roles", roles_json()}, {"staff", staff}, {"halls", halls}};
        return c.render("admin/permissions.html", ctx({{"data", view::from_json_text(data.dump())}}));
    });

    // {"role": "provost", "levels": {"students": 2, "billing": 1}}
    a.route("perms.save", "/admin/permissions/role", POST, roles_required(kSuper), [](Ctx& c) {
        json d = c.req.get_json().value_or(json::object());
        std::string role = d.value("role", "");
        if (!consts::role(role) || role == "superadmin" || consts::is_resident_role(role) || !d.contains("levels") || !d["levels"].is_object())
            return Response::json({{"ok", false}, {"msg", "Unknown role."}}, 400);
        std::vector<std::string> changed;
        for (auto it = d["levels"].begin(); it != d["levels"].end(); ++it) {
            if (!perms::module(it.key())) continue;
            int lv = level_of(it.value());
            if (lv != perms::role_level(role, it.key())) changed.push_back(it.key() + "=" + perms::level_label(lv));
            perms::set_role_level(role, it.key(), lv, c.me().id);
        }
        if (!changed.empty())
            audit::log(c.user, "", "perms.save", "Changed permissions of " + consts::role(role)->label, core::join(changed, ", "),
                       c.req.remote_addr, 200);
        return Response::json({{"ok", true}, {"roles", roles_json()}});
    });

    a.route("perms.reset", "/admin/permissions/role/reset", POST, roles_required(kSuper), [](Ctx& c) {
        json d = c.req.get_json().value_or(json::object());
        std::string role = d.value("role", "");
        if (!consts::role(role)) return Response::json({{"ok", false}}, 400);
        perms::reset_role(role);
        return Response::json({{"ok", true}, {"roles", roles_json()}});
    });

    // one user's effective levels and exceptions
    a.route("perms.user", "/admin/permissions/user/<int:uid>", GET, roles_required(kSuper), [](Ctx& c) {
        auto u = models::user_by_id(view_int(c, "uid"));
        if (!u || consts::is_resident_role(u->role) || u->role == "superadmin") c.abort(404);
        auto ov = perms::user_overrides(u->id);
        json mods = json::object();
        for (auto& m : perms::modules())
            mods[m.key] = {{"role", perms::role_level(u->role, m.key)}, {"override", ov.count(m.key) ? json(ov[m.key]) : json(nullptr)},
                           {"effective", perms::level(*u, m.key)}};
        return Response::json({{"user", user_brief(*u)}, {"modules", mods}});
    });

    // {"levels": {"students": 2, "billing": null}}   null = follow the role
    a.route("perms.user_save", "/admin/permissions/user/<int:uid>", POST, roles_required(kSuper), [](Ctx& c) {
        auto u = models::user_by_id(view_int(c, "uid"));
        if (!u || consts::is_resident_role(u->role) || u->role == "superadmin") c.abort(404);
        json d = c.req.get_json().value_or(json::object());
        if (d.value("clear", false)) {
            perms::clear_user_overrides(u->id);
        } else if (d.contains("levels") && d["levels"].is_object()) {
            for (auto it = d["levels"].begin(); it != d["levels"].end(); ++it) {
                if (!perms::module(it.key())) continue;
                if (it.value().is_null()) perms::set_user_override(u->id, it.key(), std::nullopt, c.me().id);
                else perms::set_user_override(u->id, it.key(), level_of(it.value()), c.me().id);
            }
        }
        audit::log(c.user, "", "perms.user_save", "Changed permissions of " + u->username, "", c.req.remote_addr, 200);
        return Response::json({{"ok", true}, {"user", user_brief(*u)}});
    });

    a.route("perms.role_add", "/admin/permissions/roles", POST, roles_required(kSuper), [](Ctx& c) {
        json d = c.req.get_json().value_or(json::object());
        std::string err;
        std::string key = perms::add_custom_role(d.value("label", ""), d.value("icon", ""), d.value("hall_bound", true), err);
        if (key.empty()) return Response::json({{"ok", false}, {"msg", err}}, 400);
        // start from a copy of another level when asked
        std::string from = d.value("copy_from", "");
        if (!from.empty() && consts::role(from) && from != "superadmin" && !consts::is_resident_role(from))
            for (auto& m : perms::modules()) perms::set_role_level(key, m.key, perms::role_level(from, m.key), c.me().id);
        return Response::json({{"ok", true}, {"key", key}, {"roles", roles_json()}});
    });

    a.route("perms.role_delete", "/admin/permissions/roles/<key>/delete", POST, roles_required(kSuper), [](Ctx& c) {
        std::string err;
        if (!perms::delete_custom_role(c.req.view_args["key"], err)) return Response::json({{"ok", false}, {"msg", err}}, 400);
        return Response::json({{"ok", true}, {"roles", roles_json()}});
    });

    // ── activity log ──
    a.route("audit.index", "/admin/activity", GET, perm_required("audit", 1), [](Ctx& c) {
        std::string user = core::trim(c.req.args.get("user")), area = c.req.args.get("area"), date = c.req.args.get("date");
        std::string where = " WHERE 1 = 1";
        db::Params p;
        if (!user.empty()) {
            where += " AND lower(username) LIKE lower(?)";
            p.emplace_back("%" + user + "%");
        }
        if (!area.empty()) {
            where += " AND (endpoint LIKE ? OR endpoint = ?)";
            p.emplace_back(area + ".%");
            p.emplace_back(area);
        }
        if (auto d = core::Date::parse(date)) {
            where += " AND created_at >= ? AND created_at <= ?";
            p.emplace_back(core::DateTime::combine(*d, core::Time{}));
            p.emplace_back(core::DateTime::combine(*d, core::Time{23, 59, 59, 999999}));
        } else {
            date.clear();
        }
        int64_t page = std::max<int64_t>(1, page_arg(c));
        const int64_t per = 60;
        int64_t total = db::scalar_int("SELECT COUNT(id) FROM audit_log" + where, p);
        auto pp = p;
        pp.emplace_back(per);
        pp.emplace_back((page - 1) * per);
        json rows = json::array();
        db::each("SELECT * FROM audit_log" + where + " ORDER BY created_at DESC, id DESC LIMIT ? OFFSET ?", pp, [&](const db::Row& r) {
            std::string ep = r.os("endpoint").value_or("");
            rows.push_back({{"time", r.odt("created_at") ? core::strftime(*r.odt("created_at"), "%d %b, %I:%M:%S %p") : ""},
                            {"user", r.os("username").value_or("")},
                            {"role", r.os("role").value_or("")},
                            {"action", r.os("action").value_or(ep)},
                            {"area", audit::area_of(ep)},
                            {"detail", r.os("detail").value_or("")},
                            {"ip", r.os("ip").value_or("")},
                            {"status", r.oi("status").value_or(0)}});
        });
        json areas = json::array();
        db::each("SELECT DISTINCT substr(endpoint, 1, instr(endpoint || '.', '.') - 1) AS a FROM audit_log ORDER BY a", {},
                 [&](const db::Row& r) {
                     if (!r.s("a").empty()) areas.push_back(r.s("a"));
                 });
        json today = {{"changes", db::scalar_int("SELECT COUNT(id) FROM audit_log WHERE created_at >= ? AND endpoint != 'auth.login' "
                                                 "AND endpoint != 'auth.login_failed'",
                                                 {core::DateTime::combine(core::now().date, core::Time{})})},
                      {"logins", db::scalar_int("SELECT COUNT(id) FROM audit_log WHERE created_at >= ? AND endpoint = 'auth.login'",
                                                {core::DateTime::combine(core::now().date, core::Time{})})},
                      {"failed", db::scalar_int("SELECT COUNT(id) FROM audit_log WHERE created_at >= ? AND endpoint = 'auth.login_failed'",
                                                {core::DateTime::combine(core::now().date, core::Time{})})}};
        json data = {{"rows", rows}, {"total", total}, {"page", page}, {"pages", (total + per - 1) / per}, {"areas", areas},
                     {"filters", {{"user", user}, {"area", area}, {"date", date}}}, {"today", today}};
        return c.render("admin/activity.html", ctx({{"data", view::from_json_text(data.dump())}}));
    });
}

}  // namespace routes
