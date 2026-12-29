#pragma once

// yv-lock: операции над Lock — преобразование в Resolution, проверка актуальности
// satisfies(), извлечение предпочтений preferences(), поиск пакетов.

#include "yv/lock/model.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace yv::lock {

// Дополнительные вспомогательные операции над Lock:

/// Проверить, содержит ли пакет заданный extra (нормализованно).
bool package_has_extra(const Package& pkg, std::string_view extra);

/// Проверить, содержит ли пакет заданную группу разработки.
bool package_has_dev_group(const Package& pkg, std::string_view group);

/// Вычислить строку cache-ключа для пакета (для быстрого сравнения/отладки).
std::string package_cache_key(const Package& pkg);

} // namespace yv::lock
