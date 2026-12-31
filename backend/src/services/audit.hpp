// Activity log: every change made through the website (each POST that a signed-in user sends), plus sign-ins
// and failed sign-ins. Shown to the super admin on the Activity log page; rows older than 180 days are removed.
#pragma once
#include <cstdint>
#include <string>

#include "models/models.hpp"

namespace audit {

void create_tables();
// one entry; user may be empty (failed sign-in)
void log(const std::optional<models::User>& user, const std::string& username, const std::string& endpoint,
         const std::string& action, const std::string& detail, const std::string& ip, int status);
std::string action_label(const std::string& endpoint);   // "students.add" → "Added a student"
std::string area_of(const std::string& endpoint);         // "students"
void cleanup(int keep_days = 180);

}  // namespace audit
