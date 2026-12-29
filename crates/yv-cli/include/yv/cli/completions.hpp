#pragma once

#include "yv/cli/types.hpp"

#include <string>

namespace yv::cli {

// Генерация скрипта автодополнения оболочки для указанного шелла.
std::string generate_shell_completion(ShellKind shell);

}  // namespace yv::cli
