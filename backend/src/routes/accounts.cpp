// Sign-up (only residents already on the hall's list) and forgotten passwords with a one-time code, from the sign-in
// page (services/accounts.*).
#include "core/strings.hpp"
#include "routes/routes.hpp"
#include "services/accounts.hpp"
#include "services/audit.hpp"
#include "services/messaging.hpp"

namespace routes {

using namespace app;

void register_accounts(App& a) {
    a.route("auth.register", "/register", GET_POST, nullptr, [](Ctx& c) {
        if (c.authenticated()) return c.redirect(home_for(c, *c.user));
        if (c.req.method == "POST") {
            std::string login_id;
            std::string err = accounts::register_resident(c.req.form, c.req.remote_addr, login_id);
            std::string sid = core::u8_take(core::trim(c.req.form.get("student_id")), 60);
            audit::log(std::nullopt, sid, "auth.register", "", err.empty() ? "registered" : err.substr(0, 120), c.req.remote_addr,
                       err.empty() ? 200 : 400);
            if (err.empty())
                return c.render("auth/request_sent.html", ctx({{"kind", Value("register")}, {"login_id", Value(login_id)}}));
            c.flash(err, "danger");
            return c.render("auth/register.html", ctx({{"form", form_dict(c.req)}}));
        }
        return c.render("auth/register.html", ctx({{"form", view::Dict::make()}}));
    });

    // step 1: who are you, and where should the code go
    a.route("auth.forgot", "/forgot-password", GET_POST, nullptr, [](Ctx& c) {
        if (c.authenticated()) return c.redirect_to("auth.change_password");
        auto page = [&](const Value& form) {
            return c.render("auth/forgot.html", ctx({{"form", form}, {"email_on", Value(messaging::email_enabled())},
                                                     {"sms_on", Value(messaging::sms_enabled())}}));
        };
        if (c.req.method == "POST") {
            accounts::OtpSent sent;
            std::string ident = c.req.form.get("username");
            std::string err = accounts::send_reset_code(ident, c.req.form.get("channel"), c.req.remote_addr, sent);
            audit::log(std::nullopt, core::u8_take(core::trim(ident), 60), "auth.forgot", "", err.empty() ? "code sent to " + sent.dest : err.substr(0, 120),
                       c.req.remote_addr, err.empty() ? 200 : 400);
            if (err.empty())
                return c.render("auth/verify_code.html", ctx({{"token", Value(sent.token)}, {"dest", Value(sent.dest)},
                                                              {"username", Value(core::trim(ident))}}));
            c.flash(err, "danger");
            return page(form_dict(c.req));
        }
        return page(view::Dict::make({{"username", Value(c.req.args.get("u"))}}));
    });

    // step 2: the code + the new password
    a.route("auth.forgot_verify", "/forgot-password/verify", POST, nullptr, [](Ctx& c) {
        if (c.authenticated()) return c.redirect_to("auth.change_password");
        std::string token = c.req.form.get("token");
        std::string username;
        std::string err = accounts::reset_with_code(token, c.req.form.get("code"), c.req.form.get("password"),
                                                    c.req.form.get("confirm_password"), username);
        audit::log(std::nullopt, username, "auth.forgot_verify", "", err.empty() ? "password reset" : err.substr(0, 120), c.req.remote_addr,
                   err.empty() ? 200 : 400);
        if (err.empty()) return c.render("auth/request_sent.html", ctx({{"kind", Value("reset")}, {"login_id", Value(username)}}));
        c.flash(err, "danger");
        return c.render("auth/verify_code.html", ctx({{"token", Value(token)}, {"dest", Value(c.req.form.get("dest"))},
                                                      {"username", Value(c.req.form.get("username"))}}));
    });
}

}  // namespace routes
