#pragma once

#include "yv/cli/commands.hpp"

#include <string>
#include <vector>

namespace yv::cli {

// Результат безопасного разбора аргументов без завершения процесса.
struct ParseResult {
    bool ok = false;
    CliResult value;
    std::string error;
    int exit_code = 0;
};

// Разбор argv (с автоматической обработкой алиаса uvx/yvx -> tool run).
ParseResult parse(int argc, const char* const* argv);

// Разбор из вектора аргументов (argv[0] — имя программы).
ParseResult parse(const std::vector<std::string>& args);

// Основная точка входа с поддержкой переменных окружения UV_* и YV_*.
ParseResult parse(int argc, const char* const* argv,
                  const std::vector<std::string>& env_strings);

}  // namespace yv::cli
