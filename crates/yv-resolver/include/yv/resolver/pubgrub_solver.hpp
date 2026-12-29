#pragma once
// Ядро PubGrub CDCL-солвера (PartialSolution, UnitPropagation, ConflictResolution, DependencyProvider)

#include "yv/resolver/pubgrub_incompatibility.hpp"
#include "yv/resolver/pubgrub_term.hpp"
#include "yv/resolver_types.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace yv::resolver {

/// Ошибка неразрешимости зависимостей с деревом вывода PubGrub.
struct PubGrubError : public std::runtime_error {
    std::shared_ptr<DerivationTree> derivation;

    PubGrubError(const std::string& msg, std::shared_ptr<DerivationTree> tree)
        : std::runtime_error(msg), derivation(std::move(tree)) {}
};

/// Зависимости, возвращаемые провайдером для конкретной версии пакета.
struct DependencyList {
    /// Список (целевой пакет, диапазон допустимых версий, строковый маркер/спецификатор).
    std::vector<std::pair<PubGrubPackage, yv::VersionRanges>> dependencies;
    /// Если версия недоступна (например, yanked / requires-python / отсутствует), причина.
    std::optional<std::string> unavailable_reason;
};

/// Абстрактный поставщик версий и зависимостей для PubGrub CDCL-солвера.
class DependencyProvider {
public:
    virtual ~DependencyProvider() = default;

    /// Вычислить приоритет выбора пакета.
    virtual PubGrubPriority prioritize(const PubGrubPackage& pkg,
                                       const yv::VersionRanges& range) const = 0;

    /// Доступные версии пакета (отсортированы по возрастанию).
    virtual std::vector<yv::Version> available_versions(const PubGrubPackage& pkg) const = 0;

    /// Выбрать наилучшую версию пакета, удовлетворяющую диапазону `range`.
    virtual std::optional<yv::Version> choose_version(const PubGrubPackage& pkg,
                                                      const yv::VersionRanges& range) const = 0;

    /// Получить зависимости конкретной версии пакета.
    virtual DependencyList get_dependencies(const PubGrubPackage& pkg,
                                            const yv::Version& version) const = 0;
};

/// Решение PubGrub: отображение каждого выбранного пакета на конкретную версию.
using PubGrubSolution = std::map<PubGrubPackage, yv::Version>;

/// Назначение в частичном решении (Decision или Derivation) с уровнем решений.
struct Assignment {
    enum class Kind : std::uint8_t { Decision, Derivation };

    Kind kind{Kind::Decision};
    PubGrubPackage package;
    Term term;
    std::size_t decision_level{0};
    /// Для Decision — выбранная версия.
    std::optional<yv::Version> version;
    /// Для Derivation — индекс породившей несовместимости в хранилище солвера.
    std::optional<std::size_t> cause_index;
};

/// Запись несовместимости с её деревом вывода.
struct StoredIncompatibility {
    Incompatibility incompat;
    std::shared_ptr<DerivationTree> derivation;
};

/// PubGrub CDCL (Conflict-Driven Clause Learning) солвер версий.
class PubGrubSolver {
public:
    PubGrubSolver(const DependencyProvider& provider, std::size_t max_iterations = 50000);

    /// Запустить разрешение зависимостей начиная от корневого пакета (версия 0.0.0).
    /// При неразрешимости бросает `PubGrubError` с полным деревом вывода.
    PubGrubSolution solve(const PubGrubPackage& root_pkg, const yv::Version& root_version);

private:
    /// Результат оценки несовместимости на текущем частичном решении.
    enum class IncompatRelation : std::uint8_t {
        Satisfied,
        AlmostSatisfied,
        Contradicted,
        Inconclusive,
    };

    /// Добавить несовместимость и зарегистрировать её по пакетам.
    std::size_t add_incompatibility(Incompatibility inc, std::shared_ptr<DerivationTree> deriv);

    /// Текущее пересечение всех термов для пакета в частичном решении (any, если назначений нет).
    Term current_term(const PubGrubPackage& pkg) const;

    /// Выбрано ли уже конкретное решение (Decision) для пакета.
    std::optional<yv::Version> decided_version(const PubGrubPackage& pkg) const;

    /// Оценить несовместимость; при AlmostSatisfied записывает единственный неудовлетворённый пакет.
    IncompatRelation evaluate_incompatibility(const Incompatibility& inc,
                                              PubGrubPackage& almost_pkg) const;

    /// Распространение ограничений (Unit Propagation).
    /// Возвращает индекс конфликтной несовместимости, либо nullopt если конфликтов нет.
    std::optional<std::size_t> unit_propagation(const PubGrubPackage& changed_pkg);

    /// CDCL разрешение конфликта, обучение новой несовместимости и откат (backtrack).
    std::size_t resolve_conflict(std::size_t conflict_idx);

    /// Откатить частичное решение до указанного decision_level (включительно).
    void backtrack(std::size_t target_level);

    /// Выбрать следующий пакет с положительным термом без Decision.
    std::optional<PubGrubPackage> choose_next_package() const;

    const DependencyProvider& provider_;
    std::size_t max_iterations_{50000};
    std::size_t current_level_{0};
    std::vector<Assignment> assignments_;
    std::vector<StoredIncompatibility> store_;
    std::map<PubGrubPackage, std::vector<std::size_t>> by_package_;
};

/// In-memory реализация DependencyProvider для детерминированных тестов и локальных резолвов.
class InMemoryDependencyProvider : public DependencyProvider {
public:
    struct PackageRelease {
        yv::Version version;
        std::vector<std::pair<PubGrubPackage, yv::VersionRanges>> deps;
        bool yanked{false};
        std::string yanked_reason;
        yv::dist::RequiresPython requires_python;
        std::vector<std::string> hashes;
        std::optional<yv::dist::ExcludeNewer::TimePoint> upload_time;
    };

    explicit InMemoryDependencyProvider(ResolverOptions options = {},
                                        Manifest manifest = {});

    /// Зарегистрировать версию пакета с её зависимостями.
    void add_package(const PubGrubPackage& pkg, PackageRelease release);

    /// Зарегистрировать корневые зависимости.
    void set_root_dependencies(std::vector<std::pair<PubGrubPackage, yv::VersionRanges>> deps);

    /// Зарегистрировать прямую зависимость (для стратегии LowestDirect).
    void mark_direct(const yv::PackageName& name);

    PubGrubPriority prioritize(const PubGrubPackage& pkg,
                               const yv::VersionRanges& range) const override;
    std::vector<yv::Version> available_versions(const PubGrubPackage& pkg) const override;
    std::optional<yv::Version> choose_version(const PubGrubPackage& pkg,
                                              const yv::VersionRanges& range) const override;
    DependencyList get_dependencies(const PubGrubPackage& pkg,
                                    const yv::Version& version) const override;

    const std::map<PubGrubPackage, std::map<yv::Version, PackageRelease>>& registry() const noexcept {
        return packages_;
    }

private:
    ResolverOptions options_;
    Manifest manifest_;
    std::map<PubGrubPackage, std::map<yv::Version, PackageRelease>> packages_;
    std::vector<std::pair<PubGrubPackage, yv::VersionRanges>> root_deps_;
    std::set<yv::PackageName> direct_packages_;
};

} // namespace yv::resolver
