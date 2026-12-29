#pragma once

#include <variant>

// Зонтичный заголовок крейта yv-cli (паритет с uv-cli 0.14.0).
#include "yv/cli/types.hpp"
#include "yv/cli/global_args.hpp"
#include "yv/cli/commands.hpp"
#include "yv/cli/parser.hpp"
#include "yv/cli/completions.hpp"

namespace yv::cli {

// Удобная обёртка: возвращает указатель на конкретный тип подкоманды.
template <typename T>
const T* get_if(const CliResult& result) {
    if (const auto* direct = std::get_if<T>(&result.command)) {
        return direct;
    }
    if (const auto* pip = std::get_if<PipCommand>(&result.command)) {
        return std::get_if<T>(pip);
    }
    if (const auto* tool = std::get_if<ToolCommand>(&result.command)) {
        return std::get_if<T>(tool);
    }
    if (const auto* py = std::get_if<PythonCommand>(&result.command)) {
        return std::get_if<T>(py);
    }
    if (const auto* cache = std::get_if<CacheCommand>(&result.command)) {
        return std::get_if<T>(cache);
    }
    if (const auto* auth = std::get_if<AuthCommand>(&result.command)) {
        return std::get_if<T>(auth);
    }
    if (const auto* ws = std::get_if<WorkspaceCommand>(&result.command)) {
        return std::get_if<T>(ws);
    }
    if (const auto* self = std::get_if<SelfCommand>(&result.command)) {
        return std::get_if<T>(self);
    }
    if (const auto* bb = std::get_if<BuildBackendCommand>(&result.command)) {
        return std::get_if<T>(bb);
    }
    return nullptr;
}

}  // namespace yv::cli
