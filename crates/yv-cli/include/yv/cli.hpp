#pragma once

#include <type_traits>
#include <variant>

// Зонтичный заголовок крейта yv-cli (паритет с uv-cli 0.14.0).
#include "yv/cli/types.hpp"
#include "yv/cli/global_args.hpp"
#include "yv/cli/commands.hpp"
#include "yv/cli/parser.hpp"
#include "yv/cli/completions.hpp"

namespace yv::cli {

namespace detail {

template <typename T, typename Variant>
struct is_variant_alternative : std::false_type {};

template <typename T, typename... Ts>
struct is_variant_alternative<T, std::variant<Ts...>>
    : std::bool_constant<(std::is_same_v<T, Ts> || ...)> {};

template <typename T, typename Variant>
inline constexpr bool is_variant_alternative_v = is_variant_alternative<T, Variant>::value;

}  // namespace detail

// Удобная обёртка: возвращает указатель на конкретный тип подкоманды.
template <typename T>
const T* get_if(const CliResult& result) {
    using TopVariant = std::decay_t<decltype(result.command)>;
    if constexpr (detail::is_variant_alternative_v<T, TopVariant>) {
        if (const auto* direct = std::get_if<T>(&result.command)) {
            return direct;
        }
    }
    if constexpr (detail::is_variant_alternative_v<T, PipCommand>) {
        if (const auto* pip = std::get_if<PipCommand>(&result.command)) {
            return std::get_if<T>(pip);
        }
    }
    if constexpr (detail::is_variant_alternative_v<T, ToolCommand>) {
        if (const auto* tool = std::get_if<ToolCommand>(&result.command)) {
            return std::get_if<T>(tool);
        }
    }
    if constexpr (detail::is_variant_alternative_v<T, PythonCommand>) {
        if (const auto* py = std::get_if<PythonCommand>(&result.command)) {
            return std::get_if<T>(py);
        }
    }
    if constexpr (detail::is_variant_alternative_v<T, CacheCommand>) {
        if (const auto* cache = std::get_if<CacheCommand>(&result.command)) {
            return std::get_if<T>(cache);
        }
    }
    if constexpr (detail::is_variant_alternative_v<T, AuthCommand>) {
        if (const auto* auth = std::get_if<AuthCommand>(&result.command)) {
            return std::get_if<T>(auth);
        }
    }
    if constexpr (detail::is_variant_alternative_v<T, WorkspaceCommand>) {
        if (const auto* ws = std::get_if<WorkspaceCommand>(&result.command)) {
            return std::get_if<T>(ws);
        }
    }
    if constexpr (detail::is_variant_alternative_v<T, SelfCommand>) {
        if (const auto* self = std::get_if<SelfCommand>(&result.command)) {
            return std::get_if<T>(self);
        }
    }
    if constexpr (detail::is_variant_alternative_v<T, BuildBackendCommand>) {
        if (const auto* bb = std::get_if<BuildBackendCommand>(&result.command)) {
            return std::get_if<T>(bb);
        }
    }
    return nullptr;
}

}  // namespace yv::cli
