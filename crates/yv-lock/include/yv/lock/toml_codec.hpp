#pragma once

// yv-lock: TOML-кодек для `uv.lock` (парсинг и каноническая сериализация через toml11).

#include "yv/lock/model.hpp"

#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>

namespace yv::lock {

class LockParseError : public std::runtime_error {
public:
    explicit LockParseError(const std::string& msg) : std::runtime_error(msg) {}
};

/// Разобрать TOML-документ `uv.lock` v1 в структуру Lock.
Lock parse_lock_toml(std::string_view content);

/// Сериализовать Lock в канонический TOML-документ `uv.lock` v1.
std::string serialize_lock_toml(const Lock& lock);

/// Прочитать `uv.lock` с диска.
Lock read_lock_file(const std::filesystem::path& path);

/// Атомарно записать `uv.lock` на диск через yv::fs_util::write_atomic.
void write_lock_file_atomic(const std::filesystem::path& path, const Lock& lock);

// Удобные методы-обёртки на Lock (через свободные функции выше, без дублирования).
Lock Lock_from_toml(std::string_view content);
std::string Lock_to_toml(const Lock& lock);
Lock Lock_from_file(const std::filesystem::path& path);

} // namespace yv::lock
