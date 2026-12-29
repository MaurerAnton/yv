#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace yv::dirs {

/// Домашний каталог пользователя (HOME / USERPROFILE).
std::filesystem::path home();

/// Каталог кэша пользователя ($XDG_CACHE_HOME/uv / ~/.cache/uv; macOS Application Support).
std::filesystem::path user_cache_dir_path();

/// Кэш yv (совместимость с ранее существующим yv::dirs::cache()).
std::filesystem::path cache();

/// Каталог конфигурации пользователя.
std::filesystem::path user_config_dir_path();

/// Конфиг yv (совместимость с ранее существующим yv::dirs::config()).
std::filesystem::path config();

/// Конкретные именованные каталоги из uv-dirs:
std::optional<std::filesystem::path> user_cache_dir();
std::optional<std::filesystem::path> legacy_user_cache_dir();
std::optional<std::filesystem::path> user_state_dir();
std::optional<std::filesystem::path> legacy_user_state_dir();
std::optional<std::filesystem::path> user_data_dir();
std::optional<std::filesystem::path> user_config_dir();
std::optional<std::filesystem::path> user_uv_config_dir();
std::optional<std::filesystem::path> system_config_file();
std::optional<std::filesystem::path> user_executable_directory(std::optional<std::string> override_variable = std::nullopt);
std::optional<std::filesystem::path> user_python_dir();
std::optional<std::filesystem::path> user_tools_dir();
std::optional<std::filesystem::path> user_credentials_dir();

/// Прочитать каталог кэша из переменной окружения (UV_CACHE_DIR / YV_CACHE_DIR / XDG / HOME).
std::optional<std::filesystem::path> cached_dir_from_env();

} // namespace yv::dirs
