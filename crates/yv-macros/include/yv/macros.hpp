#pragma once

#include <cstdio>
#include <cstdlib>
#include <utility>

// Вспомогательные макросы и концепты C++20 (аналог crates/uv-macros).

// Запрет копирования для классов/структур.
#define YV_NONCOPYABLE(Type) \
    Type(const Type&) = delete; \
    Type& operator=(const Type&) = delete

// Преобразование токена/выражения в строковый литерал.
#define YV_STRINGIFY_IMPL(x) #x
#define YV_STRINGIFY(x) YV_STRINGIFY_IMPL(x)

// Конкатенация токенов на этапе препроцессора.
#define YV_CONCAT_IMPL(a, b) a##b
#define YV_CONCAT(a, b) YV_CONCAT_IMPL(a, b)

// Подсказки ветвления для компилятора.
#define YV_LIKELY(x) __builtin_expect(!!(x), 1)
#define YV_UNLIKELY(x) __builtin_expect(!!(x), 0)

// Отметка недостижимой ветки.
#if defined(__GNUC__) || defined(__clang__)
#define YV_UNREACHABLE() __builtin_unreachable()
#else
#define YV_UNREACHABLE() std::abort()
#endif

// Отладочный noinline-атрибут (аналог DebugNoInline из uv-macros).
#if defined(__GNUC__) || defined(__clang__)
#define YV_DEBUG_NOINLINE __attribute__((noinline))
#elif defined(_MSC_VER)
#define YV_DEBUG_NOINLINE __declspec(noinline)
#else
#define YV_DEBUG_NOINLINE
#endif

// Генерация полей сравнения/сериализации ключа кэша.
#define YV_CACHE_KEY_FIELDS(Type, ...) \
    static constexpr const char* cache_key_fields() { return #__VA_ARGS__; }

// Генерация метаданных одного поля опции CLI/TOML.
#define YV_OPTIONS_METADATA_FIELD(v, doc, def_val, value_type, example) \
    v.record_field(#v, ::yv::OptionField{ \
        .doc = doc, \
        .default_value = def_val, \
        .value_type = value_type, \
        .scope = std::nullopt, \
        .example = example, \
        .deprecated = std::nullopt, \
        .possible_values = std::nullopt, \
        .uv_toml_only = false, \
    })

namespace yv::macros {

/// Концепт, проверяющий отсутствие копирования (non-copyable тип).
template <typename T>
concept NonCopyable = !std::is_copy_constructible_v<T> && !std::is_copy_assignable_v<T>;

/// Концепт, проверяющий наличие статического метода record(OptionsVisitor&).
template <typename T>
concept HasOptionsRecord = requires(::std::string_view name) {
    { T::record(std::declval<struct OptionsVisitor&>()) } -> std::same_as<void>;
};

} // namespace yv::macros
