// Command-line tasks (old scripts/import_legacy.py and scripts/warm_faces.py).
#pragma once
#include <string>

namespace cli {

int import_legacy(const std::string& folder);   // "" → ../HallGuard_3
int warm_faces();
int reset_password(const std::string& username);   // asks for the new password on the terminal (or reads it from stdin)

}  // namespace cli
