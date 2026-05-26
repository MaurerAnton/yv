#pragma once
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace yv {

/// A possible value for an enum option, similar to Clap's PossibleValue.
struct PossibleValue {
    std::string name;
    std::optional<std::string> help;
};

/// Deprecation metadata for an option.
struct Deprecated {
    std::optional<std::string> since;
    std::optional<std::string> message;
};

/// Metadata describing a single CLI option field.
struct OptionField {
    /// Human-readable documentation for the option.
    std::string doc;

    /// String representation of the default value (e.g. "false").
    std::string default_value;

    /// Human-readable type name (e.g. "bool", "string").
    std::string value_type;

    /// Optional scope qualifier (e.g. "per-file-ignores").
    std::optional<std::string> scope;

    /// Example usage in TOML format.
    std::string example;

    /// Deprecation info, if this option is deprecated.
    std::optional<Deprecated> deprecated;

    /// Enumerated possible values, if applicable.
    std::optional<std::vector<PossibleValue>> possible_values;

    /// If true, this option is only available in uv.toml, not pyproject.toml.
    bool uv_toml_only{false};
};

// Forward declaration
class OptionSet;

/// Visitor interface for walking option metadata.
///
/// Implement this to collect or display option metadata.
class OptionsVisitor {
public:
    virtual ~OptionsVisitor() = default;

    /// Called for each individual option field.
    virtual void record_field(std::string_view name, const OptionField& field) = 0;

    /// Called for each nested option set (group of related options).
    virtual void record_set(std::string_view name, const OptionSet& group) = 0;
};

/// A set of options, backed by function pointers for lazy evaluation.
///
/// This mimics Rust's trait-object pattern: an OptionSet stores the
/// record() and documentation() functions of the concrete type.
class OptionSet {
public:
    using RecordFn = void (*)(OptionsVisitor&);
    using DocFn = const char* (*)();

    /// Create an OptionSet from a type T that provides static record/attr methods.
    template <typename T>
    static OptionSet of() {
        return OptionSet{
            [](OptionsVisitor& v) { T::record(v); },
            []() -> const char* { return T::documentation(); }
        };
    }

    /// Visit all options in this set by calling the visitor for each.
    void record(OptionsVisitor& visitor) const {
        if (record_fn_) {
            record_fn_(visitor);
        }
    }

    /// Return optional documentation for this options group.
    const char* documentation() const {
        if (doc_fn_) {
            return doc_fn_();
        }
        return nullptr;
    }

    /// Equality comparison (compares function pointers).
    bool operator==(const OptionSet& other) const {
        return record_fn_ == other.record_fn_ && doc_fn_ == other.doc_fn_;
    }

    bool operator!=(const OptionSet& other) const {
        return !(*this == other);
    }

private:
    OptionSet(RecordFn rf, DocFn df) : record_fn_(rf), doc_fn_(df) {}

    RecordFn record_fn_{nullptr};
    DocFn doc_fn_{nullptr};
};

/// OptionsMetadata is the base "trait" that config structs implement.
///
/// Usage:
///   struct MyConfig {
///       static void record(OptionsVisitor& v) {
///           v.record_field("foo", OptionField{...});
///       }
///       static const char* documentation() { return "My config docs"; }
///   };
///
/// Then: auto meta = OptionsMetadata<MyConfig>::metadata();
struct OptionsMetadataBase {
    /// Extract metadata into an OptionSet.
    template <typename T>
    static OptionSet metadata() {
        return OptionSet::of<T>();
    }
};

/// Helper to collect all options into a flat map, with nested sets flattened
/// using dotted paths (e.g. "parent.child").
class OptionsCollector : public OptionsVisitor {
public:
    void record_field(std::string_view name, const OptionField& field) override {
        std::string key(prefix_);
        if (!key.empty()) key += '.';
        key += name;
        fields_[std::move(key)] = field;
    }

    void record_set(std::string_view name, const OptionSet& group) override {
        std::string saved_prefix = prefix_;
        if (!prefix_.empty()) prefix_ += '.';
        prefix_ += name;
        group.record(*this);
        prefix_ = saved_prefix;
    }

    const std::map<std::string, OptionField>& fields() const { return fields_; }

private:
    std::string prefix_;
    std::map<std::string, OptionField> fields_;
};

} // namespace yv
