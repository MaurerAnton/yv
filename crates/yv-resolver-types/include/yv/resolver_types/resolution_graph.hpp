#pragma once
// ResolutionGraph, ResolutionNode, ResolutionEdge и форматирование requirements.txt

#include "yv/distribution_types.hpp"
#include "yv/normalize.hpp"
#include "yv/pep440.hpp"
#include "yv/pep508.hpp"
#include "yv/resolver_types/pubgrub_package.hpp"

#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace yv::resolver {

/// Ребро зависимости в разрешённом графе
struct ResolutionEdge {
    PubGrubPackage from;
    PubGrubPackage to;
    yv::MarkerTree marker;
    yv::VersionSpecifiers specifier;
    std::optional<std::string> url;

    bool operator==(const ResolutionEdge&) const = default;
};

/// Узел разрешённого графа (конкретный пакет + выбранная версия)
struct ResolutionNode {
    PubGrubPackage package;
    yv::Version version;
    yv::dist::PrioritizedDist dist;
    yv::dist::DependencyMetadata metadata;
    std::vector<std::string> hashes;
    yv::MarkerTree markers{yv::MarkerTree::TRUE()};
    std::vector<ResolutionEdge> edges;

    bool operator==(const ResolutionNode&) const = default;
};

/// Полный разрешённый граф зависимостей (DAG)
class ResolutionGraph {
public:
    ResolutionGraph() = default;

    /// Добавить узел (или объединить маркер, если пакет и версия уже есть)
    void add_node(ResolutionNode node);

    /// Найти узел по пакету (без extra/group/marker)
    const ResolutionNode* find_node(const PubGrubPackage& pkg) const;

    /// Все узлы графа
    const std::vector<ResolutionNode>& nodes() const noexcept { return nodes_; }

    /// Список пакетов (узел без зависимостей)
    std::vector<PubGrubPackage> packages() const;

    /// Все рёбра графа
    std::vector<ResolutionEdge> edges() const;

    /// Все прямые требования корневого проекта
    const std::vector<yv::dist::Requirement>& requirements() const noexcept { return requirements_; }
    void set_requirements(std::vector<yv::dist::Requirement> reqs) {
        requirements_ = std::move(reqs);
    }

    /// Корневые метаданные (имя проекта и список зависимостей)
    const std::vector<yv::dist::Requirement>& root_requirements() const noexcept {
        return requirements_;
    }

    /// Топологическая сортировка узлов (зависимости раньше зависимых)
    std::vector<const ResolutionNode*> topological_sort() const;

    /// Преобразовать в yv::dist::Resolution
    yv::dist::Resolution to_dist_resolution() const;

    /// Отрендерить в формат requirements.txt с аннотациями `# via ...` и/или `--hash=sha256:...`
    std::string format_requirements_txt(bool emit_hashes = false,
                                        bool emit_annotations = true,
                                        bool strip_extras = false,
                                        const std::set<yv::PackageName>& no_emit_packages = {}) const;

    bool empty() const noexcept { return nodes_.empty(); }
    std::size_t size() const noexcept { return nodes_.size(); }

private:
    std::vector<ResolutionNode> nodes_;
    std::vector<yv::dist::Requirement> requirements_;
};

} // namespace yv::resolver
