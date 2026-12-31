// Staff accounts, hall by hall: the super admin manages every staff role, a hall admin manages the cooks, meal
// distributors and support staff (electrician, plumber …) of their own hall (old routes/staff.py). The form also
// sets a designation and the complaint categories the person solves (services/complaints.hpp).
#include <set>

#include "core/strings.hpp"
#include "routes/routes.hpp"
#include "services/complaints.hpp"
#include "services/constants.hpp"

namespace routes {

using namespace app;
using models::User;

namespace {
// the super admin manages every staff role (custom roles too); anyone else with the Staff permission
// manages the cooks and meal distributors of their own hall
std::vector<std::string> manageable_roles(const Ctx& c) {
    if (c.me().role == "superadmin") {
        auto v = consts::kStaffRoles;
        for (auto& r : consts::custom_roles()) v.push_back(r.key);
        return v;
    }
    return {"cook", "distributor", "support"};
}

const std::vector<std::string> kDesignations = {"Electrician", "Plumber", "IT / network technician", "Carpenter", "Lift operator",
                                                "Water filter technician", "Dining manager", "Cleaning supervisor", "Cleaner",
                                                "Canteen manager", "Games in-charge", "Common room in-charge", "Reading room in-charge",
                                                "Mosque caretaker", "Civil works", "Office assistant", "Security guard"};

bool can_manage(const Ctx& c, const User& u) {
    if (!contains(manageable_roles(c), u.role) || u.id == c.me().id) return false;
    return c.me().role == "superadmin" || u.hall == c.me().hall;
}

// returns an error message, or "" when the account fields were applied
std::string apply(const Ctx& c, User& u, const http::MultiDict& f, bool creating) {
    std::string name = core::trim(f.get("full_name"));
    if (!name.empty()) u.full_name = name;
    else if (u.full_name.empty()) u.full_name = u.username;
    u.email = or_none(core::trim(f.get("email")));
    u.phone = or_none(core::trim(f.get("phone")));
    u.designation = or_none(core::u8_take(core::trim(f.get("designation")), 80));
    std::string role = f.has("role") ? f.get("role") : u.role;
    if (!contains(manageable_roles(c), role)) return "Invalid role.";
    u.role = role;
    if (consts::role(role)->hall_bound) {
        std::string hall = c.me().role == "superadmin" ? f.get("hall") : c.me().hall_or_empty();
        if (!consts::is_hall(hall)) return "Select a hall for this role.";
        u.hall = hall;
    } else {
        u.hall.reset();
    }
    std::string pw = f.get("password");
    if (creating && core::u8_len(pw) < 6) return "Password must be at least 6 characters.";
    if (!pw.empty()) {
        if (core::u8_len(pw) < 6) return "Password must be at least 6 characters.";
        u.set_password(pw);
    }
    return "";
}

// the complaint categories ticked on the form, for the person's hall
void save_categories(const Ctx& c, const User& u, const http::MultiDict& f) {
    if (!f.has("cats_present")) return;   // the form had no category boxes (role without a hall)
    if (!u.hall || !consts::is_hall(*u.hall) || consts::is_resident_role(u.role)) return;
    for (auto& h : consts::hall_keys())   // moved to another hall: no longer solves the old hall's complaints
        if (h != *u.hall) complaints::set_user_categories(u.id, h, {}, c.me().id);
    complaints::set_user_categories(u.id, *u.hall, f.getlist("cats"), c.me().id);
}

Vars form_vars(const Ctx& c, const Value& u, const Value& form, const std::vector<std::string>& cats = {}) {
    return ctx({{"u", u}, {"roles", consts::string_list(manageable_roles(c))}, {"form", form},
                {"designations", consts::string_list(kDesignations)},
                {"categories", consts::complaint_categories_value()},
                {"form_categories", consts::string_list(consts::active_complaint_categories())},
                {"user_cats", consts::string_list(cats)}});
}
}  // namespace

void register_staff(App& a) {
    a.route("staff.index", "/staff/", GET, perm_required("staff", 1), [](Ctx& c) {
        auto roles = manageable_roles(c);
        std::string sql = "SELECT * FROM users WHERE role IN " + in_list(roles.size());
        auto p = str_params(roles);
        if (c.me().role != "superadmin") {
            sql += " AND hall = ?";
            p.emplace_back(c.me().hall_or_empty());
        }
        sql += " ORDER BY role, hall, full_name";
        auto users = db::all<User>(sql, p, User::from_row);
        // what each person solves (complaint categories of their hall)
        auto cats = std::make_shared<view::Dict>();
        for (auto& u : users)
            if (u.hall) {
                auto v = complaints::categories_of(u.id, *u.hall);
                if (!v.empty()) cats->set(Value(u.id), consts::string_list(v));
            }
        // one section per hall (staff of that hall), then the accounts that work for every hall
        std::vector<std::string> sections = c.me().role == "superadmin" ? consts::hall_keys() : std::vector<std::string>{c.me().hall_or_empty()};
        if (c.me().role == "superadmin") sections.push_back("");
        Value::List out;
        for (auto& h : sections) {
            Value::List groups;
            int64_t n = 0;
            for (auto& r : roles) {
                auto info = consts::role(r);
                if (!info || (h.empty() == info->hall_bound)) continue;   // hall sections: hall-bound roles; last section: the rest
                std::vector<User> of_role;
                for (auto& u : users)
                    if (u.role == r && (h.empty() || u.hall.value_or("") == h)) of_role.push_back(u);
                n += static_cast<int64_t>(of_role.size());
                groups.push_back(Value::tuple({Value(r), consts::roles_value().dict()->get(Value(r)), obj::list(of_role, obj::user)}));
            }
            if (groups.empty()) continue;
            out.push_back(view::Dict::make({{"hall", Value(h)}, {"groups", Value(std::move(groups))}, {"count", Value(n)}}));
        }
        return c.render("staff/index.html", ctx({{"sections", Value(std::move(out))}, {"user_cats", Value(cats)},
                                                {"categories", consts::complaint_categories_value()}}));
    });

    a.route("staff.add", "/staff/add", GET_POST, perm_required("staff", 2), [](Ctx& c) {
        if (c.req.method == "POST") {
            std::string uname = core::trim(c.req.form.get("username"));
            if (uname.empty() || models::user_by_username(uname)) {
                c.flash("Username is empty or already taken.", "danger");
                return c.render("staff/form.html", form_vars(c, Value::none(), form_dict(c.req), c.req.form.getlist("cats")));
            }
            User u;
            u.username = uname;
            u.role = c.req.form.get("role");
            std::string err = apply(c, u, c.req.form, true);
            if (!err.empty()) {
                c.flash(err, "danger");
                return c.render("staff/form.html", form_vars(c, Value::none(), form_dict(c.req), c.req.form.getlist("cats")));
            }
            models::insert(u);
            save_categories(c, u, c.req.form);
            auto solved = u.hall ? complaints::categories_of(u.id, *u.hall) : std::vector<std::string>{};
            c.flash(u.role_label() + " account “" + uname + "” created" +
                        (solved.empty() ? std::string(".") : " — solves " + std::to_string(solved.size()) + " complaint categor" + (solved.size() == 1 ? "y." : "ies.")),
                    "success");
            return c.redirect_to("staff.index");
        }
        return c.render("staff/form.html", form_vars(c, Value::none(), view::Dict::make({{"role", c.req.args.get("role")}})));
    });

    a.route("staff.edit", "/staff/<int:uid>/edit", GET_POST, perm_required("staff", 2), [](Ctx& c) {
        auto u = models::user_by_id(view_int(c, "uid"));
        if (!u) c.abort(404);
        if (!can_manage(c, *u)) c.abort(403);
        if (c.req.method == "POST") {
            User changed = *u;
            std::string err = apply(c, changed, c.req.form, false);
            changed.is_active = c.req.form.get("active") == "on";
            if (!err.empty()) {
                c.flash(err, "danger");
            } else {
                models::update(changed);
                save_categories(c, changed, c.req.form);
                c.flash("Account updated.", "success");
                return c.redirect_to("staff.index");
            }
        }
        return c.render("staff/form.html", form_vars(c, obj::user(*u), view::Dict::make(),
                                                     u->hall ? complaints::categories_of(u->id, *u->hall) : std::vector<std::string>{}));
    });

    a.route("staff.delete", "/staff/<int:uid>/delete", POST, perm_required("staff", 2), [](Ctx& c) {
        auto u = models::user_by_id(view_int(c, "uid"));
        if (!u) c.abort(404);
        if (!can_manage(c, *u)) c.abort(403);
        complaints::forget_user(u->id);
        db::exec("DELETE FROM users WHERE id = ?", {u->id});
        c.flash("Account deleted.", "success");
        return c.redirect_to("staff.index");
    });
}

}  // namespace routes
