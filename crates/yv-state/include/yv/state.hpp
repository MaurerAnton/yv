#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace yv::state {

/// Категория данных в хранилище состояния (аналог StateBucket из uv-state).
enum class StateBucket {
    /// Установленные управляемые интерпретаторы Python.
    ManagedPython,
    /// Установленные инструменты.
    Tools,
    /// Учётные данные.
    Credentials,
    /// Виртуальные окружения.
    Environments,
    /// Прочие данные Python.
    Python,
};

/// Строковое имя подкаталога корзины (паритет с uv-state).
inline const char* bucket_name(StateBucket bucket) {
    switch (bucket) {
        case StateBucket::ManagedPython:
        case StateBucket::Python:
            return "python";
        case StateBucket::Tools:
            return "tools";
        case StateBucket::Credentials:
            return "credentials";
        case StateBucket::Environments:
            return "environments";
    }
    return "python";
}

/// Абстракция хранилища состояния (аналог StateStore из uv-state).
class StateStore {
public:
    StateStore() = default;

    /// Создать хранилище состояния по пользовательскому пути.
    static StateStore from_path(std::filesystem::path root);

    /// Создать временное хранилище состояния (удаляется при уничтожении).
    static StateStore temp();

    /// Выбрать хранилище состояния по настройкам пользователя:
    /// 1. явный state_dir;
    /// 2. legacy_user_state_dir() (если каталог уже существует);
    /// 3. user_state_dir();
    /// 4. локальный каталог ".uv".
    static StateStore from_settings(std::optional<std::filesystem::path> state_dir = std::nullopt);

    /// Псевдоним для совместимости.
    static StateStore from_settings_or_default(std::optional<std::filesystem::path> state_dir = std::nullopt) {
        return from_settings(std::move(state_dir));
    }

    /// Путь к подкаталогу указанной корзины.
    std::filesystem::path bucket(StateBucket state_bucket) const;

    /// Убедиться, что корневой каталог существует.
    bool init() const;

    /// Корневой путь хранилища.
    const std::filesystem::path& root() const { return root_; }

    /// Проверить, является ли хранилище временным.
    bool is_temp() const { return is_temp_; }

private:
    std::filesystem::path root_;
    bool is_temp_{false};
};

// Совместимость со старыми функциями из yv::state:
std::filesystem::path state_dir();
std::filesystem::path cache_dir();
std::filesystem::path data_dir();

} // namespace yv::state
