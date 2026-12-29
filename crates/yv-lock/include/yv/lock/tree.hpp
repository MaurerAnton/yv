#pragma once

// yv-lock: рендеринг дерева зависимостей (аналог `uv tree`) с Unicode-рамками,
// поддержкой --invert, --depth, --prune, --package, дедупликации `(*)`.

#include "yv/lock/model.hpp"
#include "yv/pep508.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace yv::lock {

struct TreeOptions {
    std::optional<std::size_t> depth;   // ограничение глубины (nullopt = безлимит)
    bool invert{false};                 // показать обратные зависимости
    bool prune{false};                  // обрезать некорневые ветви (показать только от корней)
    std::vector<std::string> packages;  // фильтр отображаемых пакетов (--package)
    bool no_dedupe{false};              // отключить маркер дедупликации `(*)`
    bool universal{false};              // показать все ветки без фильтрации по окружению
    bool show_sizes{false};             // показывать размер в байтах
    std::optional<yv::MarkerEnvironment> marker_env;
    std::vector<std::string> extras;
    std::vector<std::string> groups;
};

/// Отрендерить дерево зависимостей в строку.
std::string render_tree(const Lock& lock, const TreeOptions& options = TreeOptions{});

/// Совместитель: рендеринг с подсказкой усечения `(truncated)`.
std::string render_tree(const Lock& lock,
                        const TreeOptions& options,
                        bool* truncated_out);

} // namespace yv::lock
