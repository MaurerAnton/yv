#include "yv/options_metadata.hpp"

namespace yv {

namespace {

class DisplayVisitor final : public OptionsVisitor {
public:
    explicit DisplayVisitor(std::ostringstream& out) : out_(out) {}

    void record_set(std::string_view name, const OptionSet&) override {
        out_ << name << "\n";
    }

    void record_field(std::string_view name, const OptionField& field) override {
        out_ << name;
        if (field.deprecated.has_value()) {
            out_ << " (deprecated)";
        }
        out_ << "\n";
    }

private:
    std::ostringstream& out_;
};

class FlatMapVisitor final : public OptionsVisitor {
public:
    std::map<std::string, OptionField> entries;

    void record_set(std::string_view name, const OptionSet& set) override {
        std::map<std::string, OptionField> nested;
        for (const auto& [k, v] : set.serialize_fields()) {
            nested[std::string(name) + "." + k] = v;
        }
        for (auto& [k, v] : nested) {
            entries[std::move(k)] = std::move(v);
        }
    }

    void record_field(std::string_view name, const OptionField& field) override {
        entries[std::string(name)] = field;
    }
};

} // anonymous namespace

std::string OptionSet::to_string() const {
    std::ostringstream out;
    DisplayVisitor visitor(out);
    record(visitor);
    return out.str();
}

std::map<std::string, OptionField> OptionSet::serialize_fields() const {
    std::ostringstream scratch;
    DisplayVisitor dv(scratch);
    record(dv); // Проверка обхода
    FlatMapVisitor visitor;
    record(visitor);
    return visitor.entries;
}

} // namespace yv
