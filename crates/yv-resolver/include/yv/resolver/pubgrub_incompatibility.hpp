#pragma once
// Несовместимости PubGrub, дерево вывода (DerivationTree) и репортер конфликтов

#include "yv/resolver/pubgrub_term.hpp"
#include "yv/resolver_types/pubgrub_package.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace yv::resolver {

/// Вид причины несовместимости
enum class IncompatibilityKind : std::uint8_t {
    NotRoot,
    NoVersions,
    FromDependencyOf,
    Unavailable,
    RequiresPython,
    Yanked,
    Custom,
};

/// Несовместимость — набор термов пакетов, которые НЕ могут быть истинны одновременно.
struct Incompatibility {
    std::map<PubGrubPackage, Term> terms;
    IncompatibilityKind kind{IncompatibilityKind::Custom};
    std::string detail;

    /// Терминальная несовместимость (не зависит от решений резолвера)
    bool is_terminal() const noexcept {
        return kind != IncompatibilityKind::FromDependencyOf &&
               kind != IncompatibilityKind::Custom;
    }

    /// Единственный пакет в несовместимости (если размер == 1)
    std::optional<PubGrubPackage> singular_package() const {
        if (terms.size() == 1) {
            return terms.begin()->first;
        }
        return std::nullopt;
    }

    /// Человекочитаемое описание несовместимости
    std::string to_string() const;

    bool operator==(const Incompatibility& other) const {
        return terms == other.terms && kind == other.kind && detail == other.detail;
    }
};

/// Узел дерева вывода конфликта (PubGrub derivation tree)
struct DerivationTree {
    struct ExternalData {
        PubGrubPackage package;
        Term term;
        std::string message;
    };

    struct DerivedData {
        std::shared_ptr<DerivationTree> cause1;
        std::shared_ptr<DerivationTree> cause2;
        std::map<PubGrubPackage, Term> terms;
    };

    std::variant<ExternalData, DerivedData> data;

    static std::shared_ptr<DerivationTree> external(PubGrubPackage package,
                                                    Term term,
                                                    std::string message);
    static std::shared_ptr<DerivationTree> derived(std::shared_ptr<DerivationTree> cause1,
                                                   std::shared_ptr<DerivationTree> cause2,
                                                   std::map<PubGrubPackage, Term> terms);
};

/// Форматирование человекочитаемого объяснения конфликта по дереву вывода
class DefaultStringReporter {
public:
    static std::string report(const DerivationTree& tree);
};

} // namespace yv::resolver
