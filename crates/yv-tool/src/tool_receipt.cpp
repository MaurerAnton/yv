// Реализация ToolOptions, ToolSpec и чтения/записи `uv-receipt.toml` через toml11
// (порт uv-tool/src/receipt.rs и uv-tool/src/tool.rs).
#include "yv/tool/tool_receipt.hpp"

#include <toml.hpp>

#include <algorithm>
#include <fstream>
#include <sstream>

namespace yv::tool {
namespace {

/// Экранировать строку для записи в TOML basic-string.
std::string escape_toml_string(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 2);
    out.push_back('"');
    for (unsigned char ch : s) {
        switch (ch) {
            case '\\': out += "\\\\"; break;
            case '"': out += "\\\""; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (ch < 0x20 || ch == 0x7f) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04X", ch);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(ch));
                }
        }
    }
    out.push_back('"');
    return out;
}

/// Записать массив строк с многострочным форматированием (аналог each_element_on_its_line_array).
void write_array(std::ostringstream& out, std::string_view key,
                 const std::vector<std::string>& values) {
    out << key << " = [";
    if (values.size() == 1) {
        out << escape_toml_string(values[0]);
    } else if (values.size() > 1) {
        out << "\n";
        for (const auto& v : values) {
            out << "    " << escape_toml_string(v) << ",\n";
        }
    }
    out << "]\n";
}

/// Прочитать необязательную строку из таблицы TOML (toml11: search в as_table()).
std::optional<std::string> read_opt_string(const toml::value& tbl,
                                           std::string_view key,
                                           std::string_view key2 = {}) {
    if (!tbl.is_table()) return std::nullopt;
    const auto& t = tbl.as_table();
    auto it = t.find(std::string(key));
    if (it == t.end() && !key2.empty()) {
        it = t.find(std::string(key2));
    }
    if (it == t.end()) return std::nullopt;
    if (it->second.is_string()) return it->second.as_string().str;
    return std::nullopt;
}

/// Прочитать массив строк из таблицы TOML (поддерживаются строки и inline-таблицы).
std::vector<std::string> read_string_array(const toml::value& tbl, std::string_view key) {
    std::vector<std::string> result;
    if (!tbl.is_table()) return result;
    const auto& t = tbl.as_table();
    auto it = t.find(std::string(key));
    if (it == t.end() || !it->second.is_array()) return result;
    for (const auto& elem : it->second.as_array()) {
        if (elem.is_string()) {
            result.push_back(elem.as_string().str);
        } else if (elem.is_table()) {
            const auto& et = elem.as_table();
            auto name_it = et.find("name");
            if (name_it != et.end() && name_it->second.is_string()) {
                std::string req = name_it->second.as_string().str;
                auto extras_it = et.find("extras");
                if (extras_it != et.end() && extras_it->second.is_array()) {
                    for (const auto& e : extras_it->second.as_array()) {
                        if (e.is_string()) {
                            req += "[" + e.as_string().str + "]";
                        }
                    }
                }
                auto spec_it = et.find("specifier");
                if (spec_it != et.end() && spec_it->second.is_string()) {
                    req += spec_it->second.as_string().str;
                }
                result.push_back(std::move(req));
            }
        }
    }
    return result;
}

/// Прочитать точки входа из массива таблиц `entrypoints = [...]`.
std::vector<ToolEntrypoint> read_entrypoints(const toml::value& tbl) {
    std::vector<ToolEntrypoint> eps;
    if (!tbl.is_table()) return eps;
    const auto& t = tbl.as_table();
    auto it = t.find("entrypoints");
    if (it == t.end() || !it->second.is_array()) return eps;
    for (const auto& elem : it->second.as_array()) {
        if (!elem.is_table()) continue;
        const auto& et = elem.as_table();
        ToolEntrypoint ep;
        auto name_it = et.find("name");
        if (name_it != et.end() && name_it->second.is_string()) {
            ep.name = name_it->second.as_string().str;
        }
        auto ip_it = et.find("install-path");
        if (ip_it == et.end()) ip_it = et.find("install_path");
        if (ip_it != et.end() && ip_it->second.is_string()) {
            ep.install_path = std::filesystem::path(ip_it->second.as_string().str);
        }
        auto from_it = et.find("from");
        if (from_it != et.end() && from_it->second.is_string()) {
            ep.from = from_it->second.as_string().str;
        }
        eps.push_back(std::move(ep));
    }
    return eps;
}

/// Прочитать опции инструмента из подтаблицы `options` (или `tool-options`).
ToolOptions read_options(const toml::value& tbl) {
    ToolOptions opts;
    if (!tbl.is_table()) return opts;
    const auto& t = tbl.as_table();
    auto it = t.find("options");
    if (it == t.end() || !it->second.is_table()) return opts;
    const toml::value* opt_tbl = &it->second;

    auto read_bool = [&](std::string_view key, bool& dst) {
        if (!opt_tbl->is_table()) return;
        const auto& ot = opt_tbl->as_table();
        auto bit = ot.find(std::string(key));
        if (bit != ot.end() && bit->second.is_boolean()) {
            dst = bit->second.as_boolean();
        }
    };
    read_bool("prerelease", opts.prerelease);
    read_bool("no-build", opts.no_build);
    read_bool("no-binary", opts.no_binary);
    read_bool("no-build-isolation", opts.no_build_isolation);
    read_bool("no-build-package", opts.no_build_package);
    read_bool("no-config", opts.no_config);
    read_bool("no-sources", opts.no_sources);
    read_bool("all-extras", opts.all_extras);
    read_bool("no-deps", opts.no_deps);
    read_bool("reinstall", opts.reinstall);
    read_bool("no-cache", opts.no_cache);
    read_bool("compile-bytecode", opts.compile_bytecode);
    read_bool("offline", opts.offline);

    opts.index_url = read_opt_string(*opt_tbl, "index-url", "index_url");
    opts.extra_index_url = read_opt_string(*opt_tbl, "extra-index-url", "extra_index_url");
    opts.index_strategy = read_opt_string(*opt_tbl, "index-strategy", "index_strategy");
    opts.python_preference = read_opt_string(*opt_tbl, "python-preference", "python_preference");
    return opts;
}

} // namespace

bool ToolOptions::is_default() const noexcept {
    return *this == ToolOptions{};
}

ToolSpec ToolSpec::create(std::vector<std::string> requirements_,
                          std::vector<std::string> constraints_,
                          std::vector<std::string> overrides_,
                          std::vector<std::string> excludes_,
                          std::vector<std::string> build_constraints_,
                          std::optional<std::string> python_,
                          std::vector<ToolEntrypoint> entrypoints_,
                          ToolOptions options_) {
    std::sort(entrypoints_.begin(), entrypoints_.end());
    ToolSpec spec;
    spec.requirements = std::move(requirements_);
    spec.constraints = std::move(constraints_);
    spec.overrides = std::move(overrides_);
    spec.excludes = std::move(excludes_);
    spec.build_constraints = std::move(build_constraints_);
    spec.python = std::move(python_);
    spec.entrypoints = std::move(entrypoints_);
    spec.options = options_;
    return spec;
}

ToolReceipt ToolReceipt::from_tool(ToolSpec spec) {
    ToolReceipt r;
    r.tool = std::move(spec);
    return r;
}

ToolReceipt ToolReceipt::from_string(std::string raw) {
    ToolReceipt receipt;
    receipt.raw = raw;
    try {
        auto root = toml::parse_str(raw);
        const toml::value* tool_tbl = nullptr;
        if (root.is_table()) {
            const auto& rt = root.as_table();
            auto it = rt.find("tool");
            if (it != rt.end() && it->second.is_table()) {
                tool_tbl = &it->second;
            }
        }
        if (!tool_tbl) {
            throw ReceiptError(ReceiptError::Kind::Parse,
                               "Missing [tool] table in uv-receipt.toml");
        }

        ToolSpec spec;
        spec.requirements = read_string_array(*tool_tbl, "requirements");
        spec.constraints = read_string_array(*tool_tbl, "constraints");
        spec.overrides = read_string_array(*tool_tbl, "overrides");
        spec.excludes = read_string_array(*tool_tbl, "excludes");
        spec.build_constraints = read_string_array(*tool_tbl, "build-constraint-dependencies");
        spec.python = read_opt_string(*tool_tbl, "python");
        spec.entrypoints = read_entrypoints(*tool_tbl);
        spec.options = read_options(*tool_tbl);
        receipt.tool = std::move(spec);
        return receipt;
    } catch (const ReceiptError&) {
        throw;
    } catch (const std::exception& ex) {
        throw ReceiptError(ReceiptError::Kind::Parse,
                           std::string("Failed to parse uv-receipt.toml: ") + ex.what());
    }
}

ToolReceipt ToolReceipt::from_path(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw ReceiptError(ReceiptError::Kind::Io,
                           "Failed to open `" + path.string() + "`");
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return from_string(ss.str());
}

std::string ToolReceipt::to_toml() const {
    std::ostringstream out;
    out << "[tool]\n";

    if (!tool.requirements.empty()) {
        write_array(out, "requirements", tool.requirements);
    }
    if (!tool.constraints.empty()) {
        write_array(out, "constraints", tool.constraints);
    }
    if (!tool.overrides.empty()) {
        write_array(out, "overrides", tool.overrides);
    }
    if (!tool.excludes.empty()) {
        write_array(out, "excludes", tool.excludes);
    }
    if (!tool.build_constraints.empty()) {
        write_array(out, "build-constraint-dependencies", tool.build_constraints);
    }
    if (tool.python.has_value()) {
        out << "python = " << escape_toml_string(*tool.python) << "\n";
    }

    // Секция entrypoints записывается всегда (паритет с uv-tool/src/tool.rs).
    out << "entrypoints = [";
    if (!tool.entrypoints.empty()) {
        out << "\n";
        for (const auto& ep : tool.entrypoints) {
            out << "    { name = " << escape_toml_string(ep.name)
                << ", install-path = " << escape_toml_string(ep.display_path());
            if (ep.from.has_value()) {
                out << ", from = " << escape_toml_string(*ep.from);
            }
            out << " },\n";
        }
    }
    out << "]\n";

    if (!tool.options.is_default()) {
        out << "\n[tool.options]\n";
        const auto& o = tool.options;
        if (o.prerelease) out << "prerelease = true\n";
        if (o.no_build) out << "no-build = true\n";
        if (o.no_binary) out << "no-binary = true\n";
        if (o.no_build_isolation) out << "no-build-isolation = true\n";
        if (o.no_build_package) out << "no-build-package = true\n";
        if (o.no_config) out << "no-config = true\n";
        if (o.no_sources) out << "no-sources = true\n";
        if (o.all_extras) out << "all-extras = true\n";
        if (o.no_deps) out << "no-deps = true\n";
        if (o.reinstall) out << "reinstall = true\n";
        if (o.no_cache) out << "no-cache = true\n";
        if (o.compile_bytecode) out << "compile-bytecode = true\n";
        if (o.offline) out << "offline = true\n";
        if (o.index_url) out << "index-url = " << escape_toml_string(*o.index_url) << "\n";
        if (o.extra_index_url) {
            out << "extra-index-url = " << escape_toml_string(*o.extra_index_url) << "\n";
        }
        if (o.index_strategy) {
            out << "index-strategy = " << escape_toml_string(*o.index_strategy) << "\n";
        }
        if (o.python_preference) {
            out << "python-preference = " << escape_toml_string(*o.python_preference) << "\n";
        }
    }

    return out.str();
}

bool Tool::is_valid() const noexcept {
    return !name.empty() && !receipt.tool.requirements.empty() &&
           !receipt.tool.entrypoints.empty();
}

} // namespace yv::tool
