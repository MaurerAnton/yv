#pragma once

#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace yv {

/// Возможное значение перечисления (аналог PossibleValue из uv-options-metadata).
struct PossibleValue {
    std::string name;
    std::optional<std::string> help;

    bool operator==(const PossibleValue&) const = default;

    std::string to_string() const {
        std::string out = "`\"" + name + "\"`";
        if (help.has_value()) {
            out += ": " + *help;
        }
        return out;
    }
};

/// Метаданные устаревания опции (аналог Deprecated из uv-options-metadata).
struct Deprecated {
    std::optional<std::string> since;
    std::optional<std::string> message;

    bool operator==(const Deprecated&) const = default;
};

/// Метаданные одного поля опции CLI/TOML.
struct OptionField {
    /// Человекочитаемое описание опции.
    std::string doc;

    /// Строковое представление значения по умолчанию (например, "false").
    std::string default_value;

    /// Человекочитаемое имя типа (например, "bool", "string").
    std::string value_type;

    /// Необязательный квалификатор области действия (например, "per-file-ignores").
    std::optional<std::string> scope;

    /// Пример использования в формате TOML.
    std::string example;

    /// Информация об устаревании, если опция устарела.
    std::optional<Deprecated> deprecated;

    /// Возможные значения перечисления, если применимо.
    std::optional<std::vector<PossibleValue>> possible_values;

    /// Если true, опция доступна только в uv.toml, а не в pyproject.toml.
    bool uv_toml_only{false};

    bool operator==(const OptionField&) const = default;

    /// Форматирование поля в соответствии с Display из uv-options-metadata.
    std::string to_string() const {
        std::ostringstream out;
        out << doc << "\n\n";
        out << "Default value: " << default_value << "\n";
        if (possible_values.has_value() && !possible_values->empty()) {
            out << "Possible values:\n\n";
            for (const auto& val : *possible_values) {
                out << "- " << val.to_string() << "\n";
            }
        } else {
            out << "Type: " << value_type << "\n";
        }
        if (deprecated.has_value()) {
            out << "Deprecated";
            if (deprecated->since.has_value()) {
                out << " (since " << *deprecated->since << ")";
            }
            if (deprecated->message.has_value()) {
                out << ": " << *deprecated->message;
            }
            out << "\n";
        }
        out << "Example usage:\n```toml\n" << example << "\n```\n";
        return out.str();
    }
};

// Предварительное объявление
class OptionSet;

/// Интерфейс посетителя метаданных опций.
class OptionsVisitor {
public:
    virtual ~OptionsVisitor() = default;

    /// Вызывается для каждого поля опции.
    virtual void record_field(std::string_view name, const OptionField& field) = 0;

    /// Вызывается для каждой вложенной группы опций.
    virtual void record_set(std::string_view name, const OptionSet& group) = 0;
};

/// Набор опций на основе указателей на функции для ленивого обхода.
class OptionSet {
public:
    using RecordFn = void (*)(OptionsVisitor&);
    using DocFn = const char* (*)();

    /// Создать OptionSet из типа T со статическими методами record/attr.
    template <typename T>
    static OptionSet of() {
        return OptionSet{
            [](OptionsVisitor& v) { T::record(v); },
            []() -> const char* { return T::documentation(); }
        };
    }

    /// Обойти все опции набора через переданного посетителя.
    void record(OptionsVisitor& visitor) const {
        if (record_fn_) {
            record_fn_(visitor);
        }
    }

    /// Вернуть опциональную документацию группы опций.
    const char* documentation() const {
        if (doc_fn_) {
            return doc_fn_();
        }
        return nullptr;
    }

    /// Форматированный вывод имён полей и групп (аналог Display for OptionSet).
    std::string to_string() const;

    /// Собрать все поля с точками-разделителями (аналог SerializeVisitor).
    std::map<std::string, OptionField> serialize_fields() const;

    /// Сравнение по указателям на функции.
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

/// Базовый "трейт" метаданных опций, который реализуют конфигурационные структуры.
struct OptionsMetadataBase {
    /// Извлечь метаданные в OptionSet.
    template <typename T>
    static OptionSet metadata() {
        return OptionSet::of<T>();
    }
};

/// Сборщик всех опций в плоскую карту с точками для вложенных наборов.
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

/// Псевдоним для совместимости с uv_options_metadata::OptionsMetadata<T>.
template <typename T>
struct OptionsMetadata : OptionsMetadataBase {
    static OptionSet metadata() {
        return OptionSet::of<T>();
    }
};

} // namespace yv
