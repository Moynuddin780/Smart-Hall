// Who may use which feature: a level per module (none / view / edit) for every role, set by the super
// admin on the Permissions page, plus optional overrides for single users. Hall scope stays as before:
// hall-bound roles act on their own hall, the super admin and the registrar on every hall.
//
//   level(user, module)  = user override → role setting → built-in default (the old fixed rules)
//   the super admin always has "edit" on everything (the page itself is super-admin only)
//
// Route guards (app::perm_required) also remember the module of the request, so
// User::writable_halls() / can_write_hall() answer for that module.
#pragma once
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "models/models.hpp"
#include "services/constants.hpp"

namespace perms {

enum Level : int { NONE = 0, VIEW = 1, EDIT = 2 };

struct Module {
    std::string key, label, icon, group, view_hint, edit_hint;
    bool has_edit = true;   // false: a page you can only look at (view = full use)
};

const std::vector<Module>& modules();
const Module* module(const std::string& key);
std::string level_label(int level);

int default_level(const std::string& role, const std::string& module);
int role_level(const std::string& role, const std::string& module);          // saved setting or default
std::optional<int> user_override(int64_t user_id, const std::string& module);
int level(const models::User& u, const std::string& module);
bool can(const models::User& u, const std::string& module, int at_least = VIEW);
// halls the user may act on in a module at the given level (readable halls when allowed, else none)
std::vector<std::string> halls(const models::User& u, const std::string& module, int at_least = EDIT);
bool can_hall(const models::User& u, const std::string& module, const std::string& hall, int at_least = EDIT);

// roles that appear as columns of the matrix (everyone except the super admin and students)
std::vector<consts::Role> matrix_roles();
void set_role_level(const std::string& role, const std::string& module, int level, int64_t by);
void reset_role(const std::string& role);
void set_user_override(int64_t user_id, const std::string& module, std::optional<int> level, int64_t by);
void clear_user_overrides(int64_t user_id);
std::map<std::string, int> user_overrides(int64_t user_id);
int64_t override_count(int64_t user_id);

// custom roles ("Security guard", "Accountant" …): stored in the database, mirrored into consts::roles()
std::string add_custom_role(const std::string& label, const std::string& icon, bool hall_bound, std::string& error);
bool delete_custom_role(const std::string& key, std::string& error);

// the module the current request runs under (set by the guard; "" = none → old role rules)
void set_current(const std::string& module);
const std::string& current();

void load();                       // read settings + custom roles (start-up, and after every change)
void create_tables();

}  // namespace perms
