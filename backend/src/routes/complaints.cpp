// Complaints. Students and teachers tick the problems they have (Electrical, Plumbing, Lift …), write the details
// and add photos; every ticked category becomes its own complaint and lands in the task list of the people who
// solve that category in the hall (services/complaints.hpp). They tick it solved and the resident is notified.
// The hall office (admin: edit, provost / registrar: view) sees every category, moves complaints to another
// category or person, and picks who solves what on the Complaint Routing page.
#include <filesystem>
#include <set>

#include "core/strings.hpp"
#include "routes/routes.hpp"
#include "services/attachments.hpp"
#include "services/complaints.hpp"
#include "services/constants.hpp"
#include "services/notify.hpp"
#include "services/permissions.hpp"

namespace routes {

using namespace app;
using models::Complaint;

namespace {
struct Access {
    bool owner = false;        // the resident who sent it
    bool handler = false;      // solves it now (assigned to them / their category)
    bool solved_it = false;    // solved it earlier (may still look at it)
    bool viewer = false, writer = false;   // hall office: complaints view / edit in the hall
};

Access access_of(Ctx& c, const Complaint& x) {
    Access a;
    const auto& me = c.me();
    if (me.is_resident()) {
        a.owner = x.user_id == me.id;
        return a;
    }
    a.handler = complaints::can_solve(me, x);
    a.solved_it = x.handled_by && *x.handled_by == me.id;
    a.viewer = perms::can_hall(me, "complaints", x.hall, perms::VIEW);
    a.writer = perms::can_hall(me, "complaints", x.hall, perms::EDIT);
    return a;
}

Complaint load(Ctx& c, int64_t cid, Access& a) {
    auto x = db::one<Complaint>("SELECT * FROM complaints WHERE id = ?", {cid}, Complaint::from_row);
    if (!x) c.abort(404);
    a = access_of(c, *x);
    if (!a.owner && !a.handler && !a.solved_it && !a.viewer) c.abort(403);
    if (a.viewer) use_module("complaints");   // the page's forms follow the complaints permission
    return *x;
}

bool can_reopen(const Complaint& x) {
    return x.status == "resolved" && x.resolved_at &&
           core::now() - *x.resolved_at <= core::TimeDelta::days(consts::kComplaintReopenDays);
}

void add_update(int64_t complaint_id, const models::OptStr& status, const models::OptStr& note, int64_t by) {
    models::ComplaintUpdate u;
    u.complaint_id = complaint_id;
    u.status = status;
    u.note = note;
    u.by_id = by;
    models::insert(u);
}

std::string detail_url(Ctx& c, int64_t id) { return c.url_for("complaints.detail", {{"cid", std::to_string(id)}}); }

std::string person_label(const models::User& u) {
    return u.full_name + (u.designation && !u.designation->empty() ? " (" + *u.designation + ")" : "");
}

std::string first_line(const std::string& text) {
    auto nl = text.find('\n');
    std::string s = core::trim(nl == std::string::npos ? text : text.substr(0, nl));
    if (core::u8_len(s) > 100) s = core::u8_take(s, 97) + "…";
    return s;
}

// the resident hears about every step: in process, solved, closed, a reply. `who` = "the hall office" or the solver
void tell_resident(Ctx& c, const Complaint& x, bool status_changed, const std::string& note, const std::string& who) {
    if (!status_changed && note.empty()) return;
    std::string title;
    if (status_changed) {
        if (x.status == "resolved") title = "✅ Solved: " + x.subject;
        else if (x.status == "in_progress") title = "In process: " + x.subject;
        else if (x.status == "rejected") title = "Closed: " + x.subject;
        else title = "Update on " + x.ticket();
    } else {
        title = "Reply on " + x.ticket() + ": " + x.subject;
    }
    std::string label = consts::complaint_status_label(x.status);
    std::string msg;
    if (status_changed) {
        msg = "Your complaint " + x.ticket() + " (" + complaints::category_text(x.category) + ") is now \"" + label + "\" — by " + who + ".";
    } else {
        std::string w = who;
        if (!w.empty() && w.rfind("the ", 0) == 0) w[0] = 'T';
        msg = w + " replied on " + x.ticket() + ".";
    }
    if (!note.empty()) msg += "\n\n" + note;
    if (x.status == "resolved")
        msg += "\n\nIf the problem is still there, you can reopen it within " + std::to_string(consts::kComplaintReopenDays) + " days.";
    notify::send({x.user_id}, title, msg, x.status == "resolved" ? "success" : "info", detail_url(c, x.id), c.me().id);
}

// the hall-office list: filters shared by the page and the CSV export
struct Filtered {
    std::vector<std::string> halls;
    std::string hall_filter;
    std::vector<Complaint> rows;
    std::string status, category, who, q;
};

Filtered filtered(Ctx& c) {
    Filtered f;
    auto ha = hall_arg(c);
    f.halls = ha.halls;
    f.hall_filter = ha.filter;
    std::string sql = "SELECT c.* FROM complaints c JOIN users u ON c.user_id = u.id LEFT JOIN student_profiles s ON s.user_id = u.id"
                      " WHERE c.hall IN " + in_list(f.halls.size());
    auto p = str_params(f.halls);
    f.status = c.req.args.get("status", "open");
    if (f.status == "open") sql += " AND c.status IN ('pending', 'in_progress')";
    else if (consts::is_complaint_status(f.status)) {
        sql += " AND c.status = ?";
        p.emplace_back(f.status);
    }
    f.category = c.req.args.get("category");
    if (consts::is_complaint_category(f.category)) {
        sql += " AND c.category = ?";
        p.emplace_back(f.category);
    } else {
        f.category.clear();
    }
    f.who = c.req.args.get("who");
    if (f.who == "student" || f.who == "teacher") {
        sql += " AND u.role = ?";
        p.emplace_back(f.who);
    } else {
        f.who.clear();
    }
    f.q = core::trim(c.req.args.get("q"));
    if (!f.q.empty()) {
        std::string like = "%" + f.q + "%";
        sql += " AND (lower(c.subject) LIKE lower(?) OR lower(c.description) LIKE lower(?) OR lower(u.full_name) LIKE lower(?)"
               " OR lower(s.student_id) LIKE lower(?) OR lower(c.location) LIKE lower(?))";
        for (int i = 0; i < 5; ++i) p.emplace_back(like);
    }
    sql += " ORDER BY c.created_at DESC";
    f.rows = db::all<Complaint>(sql, p, Complaint::from_row);
    if (f.status == "open" || f.status == "pending" || f.status == "in_progress") {
        auto rank = [](const std::string& pr) { return pr == "urgent" ? 0 : pr == "high" ? 1 : pr == "normal" ? 2 : 3; };
        std::stable_sort(f.rows.begin(), f.rows.end(), [&](const Complaint& a, const Complaint& b) {
            if (rank(a.priority) != rank(b.priority)) return rank(a.priority) < rank(b.priority);   // most urgent, oldest first
            return a.created_at.value_or(core::DateTime{}) < b.created_at.value_or(core::DateTime{});
        });
    }
    return f;
}

Value users_value(const std::vector<models::User>& v) { return obj::list(v, obj::user); }

// category → people who solve it, for one hall (template: routing[cat] = [users])
Value routing_value(const std::string& hall) {
    auto d = std::make_shared<view::Dict>();
    for (auto& [cat, users] : complaints::routing(hall)) d->set(Value(cat), users_value(users));
    return Value(d);
}

Value photos_value(Ctx& c, const Complaint& x) {
    Value::List report, fix;
    for (auto& p : complaints::photos(x.id)) {
        auto v = view::Dict::make({{"id", Value(p.id)},
                                   {"url", Value(c.url_for("complaints.photo_file", {{"cid", std::to_string(x.id)}, {"phid", std::to_string(p.id)}}))},
                                   {"kind", Value(p.kind)},
                                   {"created_at", p.created_at ? Value(*p.created_at) : Value::none()}});
        (p.kind == "fix" ? fix : report).push_back(v);
    }
    if (report.empty() && x.photo && !x.photo->empty())   // a complaint of an older version
        report.push_back(view::Dict::make({{"id", Value(0)}, {"url", Value(c.url_for("complaints.photo", {{"cid", std::to_string(x.id)}}))},
                                           {"kind", Value("report")}, {"created_at", Value::none()}}));
    return view::Dict::make({{"report", Value(std::move(report))}, {"fix", Value(std::move(fix))}});
}

// a handler marks a complaint in process / solved (one by one or many at once)
void solve(Ctx& c, Complaint& x, const std::string& status, const std::string& note, const std::vector<std::string>& fix_photos) {
    bool changed = status != x.status;
    x.updated_at = core::now();
    x.handled_by = c.me().id;
    if (!note.empty()) x.admin_note = note;
    if (changed) {
        x.status = status;
        if (status == "resolved") x.resolved_at = core::now();
        else x.resolved_at.reset();
    }
    std::string text = note;
    if (!fix_photos.empty()) text += (text.empty() ? "" : "\n") + std::string("📷 ") + std::to_string(fix_photos.size()) + " photo(s) after the work.";
    models::update(x);
    add_update(x.id, changed ? models::OptStr(status) : std::nullopt, or_none(text), c.me().id);
    tell_resident(c, x, changed, note, person_label(c.me()));
}
}  // namespace

void register_complaints(App& a) {
    // ── residents: new complaints (tick every problem) + my complaints ──
    a.route("complaints.mine", "/complaints/mine", GET_POST, roles_required({"student", "teacher"}), [](Ctx& c) {
        auto p = models::profile_by_user(c.me().id);
        if (!p) c.abort(404);
        if (c.req.method == "POST") {
            struct Item {
                std::string category, subject, details, location;
                bool urgent = false;
                std::vector<const http::UploadedFile*> files;
            };
            std::vector<Item> items;
            std::string error;
            const auto& f = c.req.form;
            if (f.has("cats")) {   // the tick-box form: one complaint per ticked category
                std::set<std::string> seen;
                for (auto& k : f.getlist("cats")) {
                    auto cat = consts::complaint_category(k);
                    if (!cat || cat->legacy || !seen.insert(k).second) continue;
                    Item it;
                    it.category = k;
                    it.details = core::u8_take(core::trim(f.get("d_" + k)), 4000);
                    if (it.details.empty()) {
                        error = "Write the details for " + cat->label + " in the box under it.";
                        break;
                    }
                    it.subject = core::u8_take(core::trim(f.get("s_" + k)), 150);
                    if (it.subject.empty()) it.subject = first_line(it.details);
                    it.location = core::u8_take(core::trim(f.get("loc_" + k)), 80);
                    it.urgent = !f.get("urgent_" + k).empty();
                    it.files = c.req.file_list("ph_" + k);
                    items.push_back(std::move(it));
                }
                if (items.empty() && error.empty()) error = "Tick at least one problem and write its details.";
            } else {   // a single complaint (the older form, scripts)
                Item it;
                it.category = consts::complaint_category_alias(f.get("category", "other"));
                it.details = core::u8_take(core::trim(f.get("description")), 4000);
                it.subject = core::u8_take(core::trim(f.get("subject")), 150);
                if (it.subject.empty() && !it.details.empty()) it.subject = first_line(it.details);
                it.location = core::u8_take(core::trim(f.get("location")), 80);
                it.urgent = !f.get("urgent").empty();
                if (auto* ph = c.req.file("photo")) it.files.push_back(ph);
                for (auto* ph : c.req.file_list("photos")) it.files.push_back(ph);
                auto cat = consts::complaint_category(it.category);
                if (!cat || cat->legacy || it.subject.empty() || it.details.empty())
                    error = "Choose a category and write a subject and the details.";
                else
                    items.push_back(std::move(it));
            }
            if (!error.empty()) {
                c.flash(error, "warning");
                return c.redirect_to("complaints.mine");
            }
            std::vector<Complaint> made;
            int skipped_photos = 0;
            {
                db::Transaction tx;
                for (auto& it : items) {
                    Complaint x;
                    x.user_id = c.me().id;
                    x.hall = p->hall;
                    x.category = it.category;
                    x.subject = it.subject;
                    x.description = it.details;
                    if (!it.location.empty()) x.location = it.location;
                    else if (p->room_no && !p->room_no->empty()) x.location = "Room " + *p->room_no;
                    x.priority = it.urgent ? "urgent" : "normal";
                    models::insert(x);
                    int offered = 0;
                    for (auto* ph : it.files) offered += ph && !ph->filename.empty();
                    auto saved = complaints::save_photos(x.id, it.files, "report", c.me().id, consts::kComplaintMaxPhotos);
                    skipped_photos += std::max(0, std::min(offered, consts::kComplaintMaxPhotos) - static_cast<int>(saved.size()));
                    if (!saved.empty()) {
                        x.photo = saved.front();   // older pages and exports show the first photo
                        db::exec("UPDATE complaints SET photo = ? WHERE id = ?", {x.photo, x.id});
                    }
                    add_update(x.id, std::string("pending"), std::string("Complaint submitted."), c.me().id);
                    made.push_back(x);
                }
                tx.commit();
            }
            std::string list;
            for (auto& x : made) {
                complaints::notify_team(x, detail_url(c, x.id), c.me().id);
                auto team = complaints::team_of(x);
                list += (list.empty() ? "" : " · ") + x.ticket() + " " + complaints::category_text(x.category) + " → " +
                        (team.empty() ? std::string("hall office") : team.size() == 1 ? person_label(team.front()) : std::to_string(team.size()) + " people");
            }
            c.flash((made.size() == 1 ? "Complaint " : std::to_string(made.size()) + " complaints ") + std::string("submitted: ") + list +
                        ". You will get a notification when " + (made.size() == 1 ? "it is" : "each one is") + " solved.",
                    "success");
            if (skipped_photos) c.flash(std::to_string(skipped_photos) + " photo(s) were skipped — use JPG/PNG images, up to " +
                                            std::to_string(consts::kComplaintMaxPhotos) + " per problem.", "warning");
            if (made.size() == 1) return c.redirect(detail_url(c, made.front().id));
            return c.redirect_to("complaints.mine");
        }
        auto rows = db::all<Complaint>("SELECT * FROM complaints WHERE user_id = ? ORDER BY created_at DESC", {c.me().id}, Complaint::from_row);
        int64_t open = 0, solved = 0;
        for (auto& x : rows) {
            if (x.is_open()) ++open;
            else if (x.status == "resolved") ++solved;
        }
        return c.render("complaints/mine.html", ctx({{"rows", obj::list(rows, obj::complaint)},
                                                    {"p", obj::profile(*p)},
                                                    {"open_n", Value(open)},
                                                    {"solved_n", Value(solved)},
                                                    {"max_photos", Value(consts::kComplaintMaxPhotos)},
                                                    {"categories", consts::complaint_categories_value()},
                                                    {"form_categories", consts::string_list(consts::active_complaint_categories())}}));
    });

    a.route("complaints.reopen", "/complaints/<int:cid>/reopen", POST, roles_required({"student", "teacher"}), [](Ctx& c) {
        int64_t cid = view_int(c, "cid");
        Access ac;
        auto x = load(c, cid, ac);
        if (!ac.owner) c.abort(403);
        if (!can_reopen(x)) {
            c.flash("This complaint can no longer be reopened — please submit a new one.", "warning");
            return c.redirect(detail_url(c, cid));
        }
        std::string note = core::u8_take(core::trim(c.req.form.get("note")), 1000);
        if (note.empty()) note = "The problem is not solved yet.";
        x.status = "pending";
        x.resolved_at.reset();
        x.updated_at = core::now();
        {
            db::Transaction tx;
            models::update(x);
            add_update(x.id, std::string("pending"), "Reopened by " + std::string(c.me().is_teacher() ? "teacher" : "student") + ": " + note, c.me().id);
            tx.commit();
        }
        auto team = complaints::team_of(x);
        std::vector<int64_t> ids;
        for (auto& u : team) ids.push_back(u.id);
        if (ids.empty()) ids = complaints::hall_office(x.hall);
        notify::send(ids, "↩ Reopened " + x.ticket() + " · " + complaints::category_text(x.category) + ": " + x.subject,
                     c.me().full_name + " says it is not fixed yet:\n\n" + note, "warning", detail_url(c, x.id), c.me().id);
        c.flash(x.ticket() + " reopened. It is back in the task list of the people who solve it.", "info");
        return c.redirect(detail_url(c, cid));
    });

    // ── people who solve complaints (electrician, plumber …): my tasks ──
    a.route("complaints.tasks", "/complaints/tasks", GET, login_required(), [](Ctx& c) {
        const auto& me = c.me();
        if (me.is_resident()) return c.redirect_to("complaints.mine");
        std::string tab = c.req.args.get("tab", "open");
        if (tab != "solved") tab = "open";
        db::Params p;
        std::string cond = complaints::task_condition(me, p);
        std::string sql = "SELECT c.* FROM complaints c WHERE ";
        if (tab == "open") {
            sql += "c.status IN ('pending', 'in_progress') AND " + cond;
        } else {   // what I solved, and solved items of my categories (last 60 days)
            p.emplace_back(me.id);
            p.emplace_back(core::now() - core::TimeDelta::days(60));
            sql += "c.status IN ('resolved', 'rejected') AND (" + cond + " OR c.handled_by = ?) AND c.updated_at >= ?";
        }
        sql += " ORDER BY c.created_at " + std::string(tab == "open" ? "ASC" : "DESC");
        auto rows = db::all<Complaint>(sql, p, Complaint::from_row);
        if (tab == "open") {
            auto rank = [](const Complaint& x) { return x.priority == "urgent" ? 0 : x.priority == "high" ? 1 : 2; };
            std::stable_sort(rows.begin(), rows.end(), [&](const Complaint& x, const Complaint& y) { return rank(x) < rank(y); });
        }
        // what I solve, per hall
        Value::List mine;
        std::map<std::string, std::vector<std::string>> by_hall;
        for (auto& [h, cat] : complaints::assignments_of(me.id)) by_hall[h].push_back(cat);
        for (auto& [h, cats] : by_hall) mine.push_back(view::Dict::make({{"hall", Value(h)}, {"cats", consts::string_list(cats)}}));
        db::Params p2;
        std::string cond2 = complaints::task_condition(me, p2);
        auto month_start = core::DateTime::combine(core::now().date.first_of_month(), core::Time{});
        p2.emplace_back(me.id);
        p2.emplace_back(month_start);
        int64_t solved_month = db::scalar_int("SELECT COUNT(c.id) FROM complaints c WHERE c.status = 'resolved' AND (" + cond2 +
                                                  " OR c.handled_by = ?) AND c.resolved_at >= ?", p2);
        Value::List items;
        for (auto& x : rows) {
            items.push_back(view::Dict::make({{"c", obj::complaint(x)}, {"photos", photos_value(c, x)}}));
        }
        return c.render("complaints/tasks.html",
                        ctx({{"items", Value(std::move(items))},
                             {"tab", Value(tab)},
                             {"mine", Value(std::move(mine))},
                             {"open_n", Value(complaints::open_task_count(me))},
                             {"solved_month", Value(solved_month)},
                             {"overdue_before", Value(core::now() - core::TimeDelta::days(consts::kComplaintOverdueDays))},
                             {"categories", consts::complaint_categories_value()}}));
    });

    a.route("complaints.task_update", "/complaints/<int:cid>/task", POST, login_required(), [](Ctx& c) {
        int64_t cid = view_int(c, "cid");
        Access ac;
        auto x = load(c, cid, ac);
        if (!ac.handler) c.abort(403);
        std::string back = safe_next(c, detail_url(c, cid));
        std::string status = c.req.form.get("status", x.status);
        if (status != "in_progress" && status != "resolved") status = x.status;
        std::string note = core::u8_take(core::trim(c.req.form.get("note")), 2000);
        if (!x.is_open() && status != "resolved") {
            c.flash(x.ticket() + " is already closed.", "info");
            return c.redirect(back);
        }
        std::vector<std::string> fix;
        {
            db::Transaction tx;
            fix = complaints::save_photos(x.id, c.req.file_list("photos"), "fix", c.me().id, consts::kComplaintMaxPhotos);
            if (status == x.status && note.empty() && fix.empty()) {
                c.flash("Nothing to update.", "info");
                return c.redirect(back);
            }
            solve(c, x, status, note, fix);
            tx.commit();
        }
        auto who = models::user_by_id(x.user_id);
        c.flash(x.ticket() + (x.status == "resolved" ? " marked solved ✓" : " is now in process") + std::string(". ") +
                    (who ? who->full_name : std::string("The resident")) + " was notified.",
                "success");
        return c.redirect(back);
    });

    a.route("complaints.tasks_solve", "/complaints/tasks/solve", POST, login_required(), [](Ctx& c) {
        if (c.me().is_resident()) c.abort(403);
        std::string note = core::u8_take(core::trim(c.req.form.get("note")), 2000);
        std::string status = c.req.form.get("status", "resolved") == "in_progress" ? "in_progress" : "resolved";
        int done = 0, skipped = 0;
        for (auto& v : c.req.form.getlist("ids")) {
            std::string t = core::trim(v);
            if (!core::is_digits(t) || t.size() > 15) continue;
            auto x = db::one<Complaint>("SELECT * FROM complaints WHERE id = ?", {std::stoll(t)}, Complaint::from_row);
            if (!x || !x->is_open() || !complaints::can_solve(c.me(), *x) || x->status == status) {
                ++skipped;
                continue;
            }
            db::Transaction tx;
            solve(c, *x, status, note, {});
            tx.commit();
            ++done;
        }
        if (done)
            c.flash(std::to_string(done) + " complaint(s) " + (status == "resolved" ? "marked solved ✓" : "marked in process") +
                        ". Each resident was notified." + (skipped ? " " + std::to_string(skipped) + " skipped." : ""),
                    "success");
        else
            c.flash("Tick the complaints first.", "warning");
        return c.redirect(safe_next(c, c.url_for("complaints.tasks")));
    });

    // ── hall office ──
    a.route("complaints.index", "/complaints/", GET, perm_required("complaints", 1), [](Ctx& c) {
        auto f = filtered(c);
        std::vector<std::string> count_halls = f.hall_filter.empty() ? f.halls : std::vector<std::string>{f.hall_filter};
        auto counts = std::make_shared<view::Dict>();
        db::each("SELECT status, COUNT(id) FROM complaints WHERE hall IN " + in_list(count_halls.size()) + " GROUP BY status",
                 str_params(count_halls), [&](const db::Row& r) { counts->set(Value(r.s(0)), Value(r.i(1))); });
        // board: every category with its open / solved counts and the people who solve it
        std::map<std::string, std::pair<int64_t, int64_t>> per_cat;   // (open, solved)
        db::each("SELECT category, SUM(status IN ('pending', 'in_progress')), SUM(status = 'resolved') FROM complaints WHERE hall IN " +
                     in_list(count_halls.size()) + " GROUP BY category",
                 str_params(count_halls), [&](const db::Row& r) { per_cat[r.s(0)] = {r.null(1) ? 0 : r.i(1), r.null(2) ? 0 : r.i(2)}; });
        std::map<std::string, std::map<std::string, std::vector<models::User>>> routes_of;   // hall → category → people
        for (auto& h : count_halls) routes_of[h] = complaints::routing(h);
        Value::List board;
        for (auto& cat : consts::complaint_categories()) {
            auto pc = per_cat.find(cat.key);
            int64_t open = pc == per_cat.end() ? 0 : pc->second.first, solved = pc == per_cat.end() ? 0 : pc->second.second;
            if (cat.legacy && open + solved == 0) continue;
            Value::List people;
            int64_t halls_without = 0;
            for (auto& h : count_halls) {
                auto& r = routes_of[h];
                auto it = r.find(cat.key);
                if (it == r.end() || it->second.empty()) {
                    ++halls_without;
                    continue;
                }
                for (auto& u : it->second) people.push_back(view::Dict::make({{"name", Value(u.full_name)}, {"hall", Value(h)}}));
            }
            board.push_back(view::Dict::make({{"key", Value(cat.key)}, {"label", Value(cat.label)}, {"emoji", Value(cat.emoji)},
                                              {"open", Value(open)}, {"solved", Value(solved)}, {"people", Value(std::move(people))},
                                              {"unrouted", Value(halls_without > 0 && !cat.legacy)}, {"legacy", Value(cat.legacy)}}));
        }
        // the solver of each listed complaint
        auto solvers = std::make_shared<view::Dict>();
        for (auto& x : f.rows) {
            std::string text;
            if (x.assigned_to) {
                if (auto u = obj::cached_user(*x.assigned_to)) text = u->full_name;
            } else {
                auto& r = routes_of.count(x.hall) ? routes_of[x.hall] : (routes_of[x.hall] = complaints::routing(x.hall));
                auto it = r.find(x.category);
                if (it != r.end())
                    for (auto& u : it->second) text += (text.empty() ? "" : ", ") + u.full_name;
            }
            solvers->set(Value(x.id), text.empty() ? Value::none() : Value(text));
        }
        auto fv = view::Dict::make({{"status", f.status}, {"category", f.category}, {"who", f.who}, {"q", f.q}});
        return c.render("complaints/index.html",
                        ctx({{"rows", obj::list(f.rows, obj::complaint)},
                             {"f", fv},
                             {"hall_filter", Value(f.hall_filter)},
                             {"counts", Value(counts)},
                             {"board", Value(std::move(board))},
                             {"solvers", Value(solvers)},
                             {"overdue_before", Value(core::now() - core::TimeDelta::days(consts::kComplaintOverdueDays))},
                             {"categories", consts::complaint_categories_value()}}));
    });

    a.route("complaints.export", "/complaints/export", GET, perm_required("complaints", 1), [](Ctx& c) {
        auto f = filtered(c);
        std::string out = "\xEF\xBB\xBF";   // Excel opens UTF-8 correctly
        out += csv_row({"Ticket", "Submitted", "Hall", "From", "ID", "Name", "Room", "Category", "Subject", "Details", "Location", "Priority",
                        "Status", "Solved by / assigned to", "Last reply", "Solved at", "Photos"});
        for (auto& x : f.rows) {
            auto u = obj::cached_user(x.user_id);
            auto sp = obj::cached_profile_of(x.user_id);
            std::string handler;
            if (x.handled_by) {
                if (auto h = obj::cached_user(*x.handled_by)) handler = h->full_name;
            } else {
                for (auto& t : complaints::team_of(x)) handler += (handler.empty() ? "" : ", ") + t.full_name;
            }
            out += csv_row({x.ticket(), x.created_at ? core::strftime(*x.created_at, "%Y-%m-%d %H:%M") : "", x.hall,
                            u && u->is_teacher() ? "Teacher" : "Student", sp ? sp->student_id : "", u ? u->full_name : "",
                            sp ? sp->room_no.value_or("") : "", consts::complaint_category_label(x.category), x.subject, x.description,
                            x.location.value_or(""), consts::complaint_priority_label(x.priority), consts::complaint_status_label(x.status),
                            handler, x.admin_note.value_or(""), x.resolved_at ? core::strftime(*x.resolved_at, "%Y-%m-%d %H:%M") : "",
                            std::to_string(complaints::photos(x.id).size())});
        }
        return csv_response(out, "complaints_" + (f.hall_filter.empty() ? std::string("all") : f.hall_filter) + "_" +
                                     core::strftime(core::now(), "%Y%m%d") + ".csv");
    });

    a.route("complaints.detail", "/complaints/<int:cid>", GET, login_required(), [](Ctx& c) {
        Access ac;
        auto x = load(c, view_int(c, "cid"), ac);
        Value candidates = Value::none();
        if (ac.writer) candidates = users_value(complaints::candidates(x.hall));
        return c.render("complaints/detail.html", ctx({{"c", obj::complaint(x)},
                                                      {"photos", photos_value(c, x)},
                                                      {"team", users_value(complaints::team_of(x))},
                                                      {"statuses", consts::complaint_status_value()},
                                                      {"priorities", consts::complaint_priority_value()},
                                                      {"categories", consts::complaint_categories_value()},
                                                      {"form_categories", consts::string_list(consts::active_complaint_categories())},
                                                      {"candidates", candidates},
                                                      {"max_photos", Value(consts::kComplaintMaxPhotos)},
                                                      {"can_write", Value(ac.writer)},
                                                      {"can_solve", Value(ac.handler && !ac.writer)},
                                                      {"is_owner", Value(ac.owner)},
                                                      {"can_reopen", Value(ac.owner && can_reopen(x))}}));
    });

    a.route("complaints.update", "/complaints/<int:cid>/update", POST, perm_required("complaints", 2), [](Ctx& c) {
        int64_t cid = view_int(c, "cid");
        Access ac;
        auto x = load(c, cid, ac);
        if (!ac.writer) c.abort(403);
        std::string back = safe_next(c, detail_url(c, cid));
        std::string status = c.req.form.get("status", x.status);
        std::string note = core::u8_take(core::trim(c.req.form.get("note")), 2000);
        std::string priority = c.req.form.get("priority", x.priority);
        std::string category = c.req.form.get("category", x.category);
        if (!consts::is_complaint_status(status) || !consts::is_complaint_priority(priority) || !consts::is_complaint_category(category))
            c.abort(400);
        // the person it goes to: "" = everyone who solves the category
        models::OptInt assigned = x.assigned_to;
        if (c.req.form.has("assigned_to")) {
            std::string v = core::trim(c.req.form.get("assigned_to"));
            assigned.reset();
            if (core::is_digits(v) && v.size() < 16) {
                int64_t uid = std::stoll(v);
                bool ok = false;
                for (auto& u : complaints::candidates(x.hall)) ok |= u.id == uid;
                if (!ok) c.abort(400);
                assigned = uid;
            }
        }
        bool changed = status != x.status;
        bool moved = category != x.category || assigned != x.assigned_to;
        if (!changed && !moved && note.empty() && priority == x.priority) {
            c.flash("Nothing to update.", "info");
            return c.redirect(back);
        }
        std::string moved_text;
        if (category != x.category) moved_text = "Category: " + complaints::category_text(x.category) + " → " + complaints::category_text(category) + ". ";
        if (assigned != x.assigned_to) {
            auto u = assigned ? models::user_by_id(*assigned) : std::nullopt;
            moved_text += u ? "Assigned to " + person_label(*u) + ". " : std::string("Back to everyone who solves the category. ");
        }
        x.priority = priority;
        x.category = category;
        x.assigned_to = assigned;
        x.updated_at = core::now();
        if (changed || !note.empty()) x.handled_by = c.me().id;
        if (!note.empty()) x.admin_note = note;
        if (changed) {
            x.status = status;
            if (status == "resolved") x.resolved_at = core::now();
            else x.resolved_at.reset();
        }
        {
            db::Transaction tx;
            models::update(x);
            std::string text = moved_text + note;
            add_update(x.id, changed ? models::OptStr(status) : std::nullopt, or_none(core::trim(text)), c.me().id);
            tx.commit();
        }
        if (moved && x.is_open()) complaints::notify_team(x, detail_url(c, x.id), c.me().id, true);
        tell_resident(c, x, changed, note, "the hall office");
        std::string label = consts::complaint_status_label(x.status);
        if (changed || !note.empty()) c.flash(x.ticket() + " updated — " + label + ". The resident was notified.", "success");
        else c.flash(x.ticket() + " updated." + (moved ? " The people who solve it now were notified." : ""), "success");
        return c.redirect(back);
    });

    // who solves which category, per hall
    a.route("complaints.routing", "/complaints/routing", GET_POST, perm_required("complaints", 1), [](Ctx& c) {
        auto halls = c.me().readable_halls();
        std::string hall = c.req.values("hall");
        if (c.req.method == "POST" && !contains(halls, hall)) c.abort(403);   // never fall back to another hall on a change
        if (!contains(halls, hall)) hall = halls.empty() ? "" : halls.front();
        if (hall.empty()) c.abort(403);
        bool can_edit = perms::can_hall(c.me(), "complaints", hall, perms::EDIT);
        if (c.req.method == "POST") {
            if (!can_edit) c.abort(403);
            std::string action = c.req.form.get("action");
            std::string cat = c.req.form.get("category");
            auto cc = consts::complaint_category(cat);
            std::string uid_s = core::trim(c.req.form.get("user_id"));
            if (!cc || cc->legacy || !core::is_digits(uid_s) || uid_s.size() > 15) c.abort(400);
            int64_t uid = std::stoll(uid_s);
            auto u = models::user_by_id(uid);
            if (!u) c.abort(404);
            if (action == "add") {
                bool ok = false;
                for (auto& x : complaints::candidates(hall)) ok |= x.id == uid;
                if (!ok) c.abort(400);
                complaints::add_handler(hall, cat, uid, c.me().id);
                int64_t waiting = db::scalar_int("SELECT COUNT(id) FROM complaints WHERE hall = ? AND category = ? AND assigned_to IS NULL "
                                                 "AND status IN ('pending', 'in_progress')", {hall, cat});
                if (waiting)
                    notify::send({uid}, "You now solve " + complaints::category_text(cat) + " complaints",
                                 std::to_string(waiting) + " open complaint(s) of " + consts::hall(hall)->name + " are waiting in your task list.",
                                 "info", c.url_for("complaints.tasks"), c.me().id);
                c.flash(u->full_name + " now solves " + complaints::category_text(cat) + " complaints of " + consts::hall(hall)->name + ".", "success");
            } else if (action == "remove") {
                complaints::remove_handler(hall, cat, uid);
                c.flash(u->full_name + " no longer gets " + complaints::category_text(cat) + " complaints.", "info");
            } else {
                c.abort(400);
            }
            return c.redirect_to("complaints.routing", {{"hall", hall}});
        }
        // open complaints per category (to show what waits for a solver)
        auto open = std::make_shared<view::Dict>();
        db::each("SELECT category, COUNT(id) FROM complaints WHERE hall = ? AND status IN ('pending', 'in_progress') GROUP BY category", {hall},
                 [&](const db::Row& r) { open->set(Value(r.s(0)), Value(r.i(1))); });
        Value::List rows;
        int64_t unrouted = 0;
        auto current = complaints::routing(hall);
        for (auto& cat : consts::complaint_categories())
            if (!cat.legacy) {
                rows.push_back(Value(cat.key));
                unrouted += current.count(cat.key) == 0;
            }
        return c.render("complaints/routing.html", ctx({{"hall", Value(hall)},
                                                       {"halls", obj::strings(halls)},
                                                       {"rows", Value(std::move(rows))},
                                                       {"routing", routing_value(hall)},
                                                       {"open", Value(open)},
                                                       {"candidates", users_value(complaints::candidates(hall))},
                                                       {"can_edit_routing", Value(can_edit)},
                                                       {"unrouted_n", Value(unrouted)},
                                                       {"categories", consts::complaint_categories_value()}}));
    });

    // photos: the first photo of a complaint (older links) and every photo by id
    a.route("complaints.photo", "/complaints/<int:cid>/photo", GET, login_required(), [](Ctx& c) {
        Access ac;
        auto x = load(c, view_int(c, "cid"), ac);
        std::string file = x.photo.value_or("");
        if (file.empty())
            for (auto& p : complaints::photos(x.id)) {
                file = p.file;
                break;
            }
        if (file.empty()) c.abort(404);
        std::string path = attachments::path_of(file);
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec)) c.abort(404);
        return Response::file(path, "", false, 300);
    });

    a.route("complaints.photo_file", "/complaints/<int:cid>/photos/<int:phid>", GET, login_required(), [](Ctx& c) {
        Access ac;
        auto x = load(c, view_int(c, "cid"), ac);
        auto p = complaints::photo(view_int(c, "phid"));
        if (!p || p->complaint_id != x.id) c.abort(404);
        std::string path = attachments::path_of(p->file);
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec)) c.abort(404);
        return Response::file(path, "", false, 300);
    });
}

}  // namespace routes
