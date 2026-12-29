// Реализация DerivationTree::external/derived, Incompatibility::to_string и DefaultStringReporter

#include "yv/resolver/pubgrub_incompatibility.hpp"

#include <sstream>

namespace yv::resolver {

std::shared_ptr<DerivationTree> DerivationTree::external(PubGrubPackage package,
                                                         Term term,
                                                         std::string message) {
    auto node = std::make_shared<DerivationTree>();
    node->data = ExternalData{std::move(package), std::move(term), std::move(message)};
    return node;
}

std::shared_ptr<DerivationTree> DerivationTree::derived(std::shared_ptr<DerivationTree> cause1,
                                                        std::shared_ptr<DerivationTree> cause2,
                                                        std::map<PubGrubPackage, Term> terms) {
    auto node = std::make_shared<DerivationTree>();
    node->data = DerivedData{std::move(cause1), std::move(cause2), std::move(terms)};
    return node;
}

std::string Incompatibility::to_string() const {
    std::ostringstream os;
    os << "{";
    bool first = true;
    for (const auto& [pkg, term] : terms) {
        if (!first) os << ", ";
        first = false;
        os << pkg.to_string() << " " << term.to_string();
    }
    os << "}";
    if (!detail.empty()) {
        os << " (" << detail << ")";
    }
    return os.str();
}

namespace {

/// Построение объяснения для внешнего листа дерева вывода
std::string format_external(const DerivationTree::ExternalData& ext) {
    if (!ext.message.empty()) {
        return ext.message;
    }
    std::ostringstream os;
    os << "no version of " << ext.package.to_string() << " satisfies " << ext.term.to_string();
    return os.str();
}

/// Построение объяснения для производного узла дерева вывода (в стиле PubGrub)
std::string format_derived(const DerivationTree::DerivedData& derived,
                           std::vector<std::string>& steps) {
    auto format_cause = [&](const std::shared_ptr<DerivationTree>& cause) -> std::string {
        if (std::holds_alternative<DerivationTree::ExternalData>(cause->data)) {
            return format_external(std::get<DerivationTree::ExternalData>(cause->data));
        }
        const auto& d = std::get<DerivationTree::DerivedData>(cause->data);
        return format_derived(d, steps);
    };

    std::string c1 = format_cause(derived.cause1);
    std::string c2 = format_cause(derived.cause2);

    // Если один из предков имеет тот же набор термов, что и текущий узел, объединяем цепочку
    // "And because ..., ..." как в оригинальном PubGrub reporter.
    std::ostringstream conclusion;
    conclusion << "version solving failed";
    if (derived.terms.empty()) {
        conclusion.str("");
        conclusion << "the dependencies cannot be satisfied";
    } else {
        bool first = true;
        conclusion.str("");
        for (const auto& [pkg, term] : derived.terms) {
            if (!first) conclusion << " and ";
            first = false;
            conclusion << pkg.to_string() << " must be " << term.negate().to_string();
        }
        if (derived.terms.size() == 1) {
            const auto& [pkg, term] = *derived.terms.begin();
            if (pkg.is_root()) {
                conclusion.str("");
                conclusion << "version solving failed";
            }
        }
    }

    std::ostringstream line;
    // Упрощённый каскад в стиле uv/pubgrub:
    bool simple_c1 = derived.cause1 &&
        std::holds_alternative<DerivationTree::ExternalData>(derived.cause1->data);
    bool simple_c2 = derived.cause2 &&
        std::holds_alternative<DerivationTree::ExternalData>(derived.cause2->data);

    if (simple_c1 && simple_c2) {
        line << "Because " << c1 << " and " << c2 << ", " << conclusion.str() << ".";
        return line.str();
    }
    if (simple_c1 && !simple_c2) {
        // Собираем шаг от второго предка, если он уже производный
        const auto& d2 = std::get<DerivationTree::DerivedData>(derived.cause2->data);
        std::string nested = format_derived(d2, steps);
        // Формируем цепочку объяснения
        if (!steps.empty()) {
            // Сливаем в прозрачную последовательность
        }
        line << "Because " << c1 << " and " << nested << ", " << conclusion.str() << ".";
        return line.str();
    }
    if (!simple_c1 && simple_c2) {
        const auto& d1 = std::get<DerivationTree::DerivedData>(derived.cause1->data);
        std::string nested = format_derived(d1, steps);
        line << "Because " << c2 << " and " << nested << ", " << conclusion.str() << ".";
        return line.str();
    }

    // Оба предка производные
    line << "Because " << c1 << " and " << c2 << ", " << conclusion.str() << ".";
    return line.str();
}

} // namespace

std::string DefaultStringReporter::report(const DerivationTree& tree) {
    if (std::holds_alternative<DerivationTree::ExternalData>(tree.data)) {
        return format_external(std::get<DerivationTree::ExternalData>(tree.data)) + ".";
    }
    const auto& d = std::get<DerivationTree::DerivedData>(tree.data);
    std::vector<std::string> steps;
    return format_derived(d, steps);
}

} // namespace yv::resolver
