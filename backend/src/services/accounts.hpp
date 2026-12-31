// Self-service from the sign-in page.
//  * Register: only residents the hall office already added (seat allocated) can register. The Student/Teacher ID, the
//    hall and (when the office saved one) the room must match the hall's list; the person then sets a password and
//    their contact details, and the account is theirs. Unknown IDs and already-registered accounts are refused.
//  * Forgot password: registered accounts get a 6-digit one-time code (OTP) by e-mail or SMS (services/messaging),
//    valid 10 minutes, 5 tries; the code + a new password reset the password and sign the account out everywhere.
#pragma once
#include <cstdint>
#include <optional>
#include <string>

#include "http/http.hpp"
#include "models/models.hpp"

namespace accounts {

void create_tables();

bool is_registered(const models::User& u);   // signed in before, or registered from the sign-in page

// "" = registered; otherwise the message to show
std::string register_resident(const http::MultiDict& form, const std::string& ip, std::string& login_id);

struct OtpSent {
    std::string token, dest;   // dest masked: "t*****@gmail.com" / "017*****344"
};
// step 1: channel = "email" | "sms"; "" = code sent
std::string send_reset_code(const std::string& ident, const std::string& channel, const std::string& ip, OtpSent& out);
// step 2: "" = password changed
std::string reset_with_code(const std::string& token, const std::string& code, const std::string& pw, const std::string& confirm,
                            std::string& username);
// what the person may pick on step 1 (masked), for the page
struct Channels {
    bool found = false;
    std::string email, phone;   // masked, empty when missing / not configured
};
Channels channels_for(const std::string& ident);

}  // namespace accounts
