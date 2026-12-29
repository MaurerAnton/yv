#include "yv/configuration/groups_extras.hpp"

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace yv::configuration {

namespace {

std::string lookup_env_var(const std::string& key,
                           const std::map<std::string, std::string>& env,
                           const std::map<std::string, std::string>& parsed_so_far) {
    if (auto it = parsed_so_far.find(key); it != parsed_so_far.end()) {
        return it->second;
    }
    if (auto it = env.find(key); it != env.end()) {
        return it->second;
    }
    if (const char* c = std::getenv(key.c_str())) {
        return std::string(c);
    }
    return {};
}

/// Раскрытие `$VAR` и `${VAR}` в значениях `.env` файла.
std::string expand_dotenv_vars(const std::string& value,
                               const std::map<std::string, std::string>& base_env,
                               const std::map<std::string, std::string>& parsed_so_far) {
    std::string out;
    out.reserve(value.size());
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '\\' && i + 1 < value.size() && value[i + 1] == '$') {
            out.push_back('$');
            ++i;
            continue;
        }
        if (value[i] != '$') {
            out.push_back(value[i]);
            continue;
        }
        if (i + 1 < value.size() && value[i + 1] == '{') {
            const auto close = value.find('}', i + 2);
            if (close != std::string::npos) {
                const std::string key = value.substr(i + 2, close - (i + 2));
                const auto def_pos = key.find(":-");
                if (def_pos != std::string::npos) {
                    const std::string name = key.substr(0, def_pos);
                    const std::string def_val = key.substr(def_pos + 2);
                    const std::string resolved = lookup_env_var(name, base_env, parsed_so_far);
                    out += resolved.empty() ? def_val : resolved;
                } else {
                    out += lookup_env_var(key, base_env, parsed_so_far);
                }
                i = close;
                continue;
            }
            out.push_back('$');
            continue;
        }
        std::size_t j = i + 1;
        while (j < value.size() &&
               (std::isalnum(static_cast<unsigned char>(value[j])) || value[j] == '_')) {
            ++j;
        }
        if (j == i + 1) {
            out.push_back('$');
            continue;
        }
        const std::string key = value.substr(i + 1, j - (i + 1));
        out += lookup_env_var(key, base_env, parsed_so_far);
        i = j - 1;
    }
    return out;
}

std::string trim_ascii(std::string_view sv) {
    std::size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) ++start;
    std::size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1]))) --end;
    return std::string(sv.substr(start, end - start));
}

} // namespace

EnvFile::EnvFile(std::string p) : path(p), paths{std::filesystem::path(std::move(p))} {}

EnvFile EnvFile::from_args(const std::vector<std::string>& env_files, bool no_env_file) {
    if (no_env_file || env_files.empty()) {
        return EnvFile{};
    }
    std::vector<std::filesystem::path> parsed;
    // Разбиение по пробельным символам с поддержкой экранирования через `\`.
    for (const auto& entry : env_files) {
        std::string current;
        bool escape = false;
        for (char c : entry) {
            if (escape) {
                current.push_back(c);
                escape = false;
            } else if (c == '\\') {
                escape = true;
            } else if (std::isspace(static_cast<unsigned char>(c))) {
                if (!current.empty()) {
                    parsed.emplace_back(current);
                    current.clear();
                }
            } else {
                current.push_back(c);
            }
        }
        if (escape) {
            current.push_back('\\');
        }
        if (!current.empty()) {
            parsed.emplace_back(current);
        }
    }
    EnvFile result;
    result.paths = parsed;
    if (!result.paths.empty()) {
        result.path = result.paths.front().string();
    }
    return result;
}

std::map<std::string, std::string> EnvFile::parse_dotenv(
    std::string_view content,
    const std::map<std::string, std::string>& base_env) {
    std::map<std::string, std::string> result;
    std::istringstream input{std::string(content)};
    std::string line;

    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string trimmed = trim_ascii(line);
        if (trimmed.empty() || trimmed[0] == '#') continue;

        if (trimmed.starts_with("export ") || trimmed.starts_with("export\t")) {
            trimmed = trim_ascii(std::string_view(trimmed).substr(6));
        }

        const auto eq = trimmed.find('=');
        if (eq == std::string::npos) continue;

        std::string key = trim_ascii(std::string_view(trimmed).substr(0, eq));
        if (key.empty()) continue;

        std::string_view raw_val(trimmed.data() + eq + 1, trimmed.size() - eq - 1);
        std::size_t vstart = 0;
        while (vstart < raw_val.size() &&
               std::isspace(static_cast<unsigned char>(raw_val[vstart]))) {
            ++vstart;
        }
        raw_val.remove_prefix(vstart);

        if (raw_val.empty()) {
            result[key] = "";
            continue;
        }

        const char quote = raw_val[0];
        if (quote == '\'' || quote == '"') {
            std::string val;
            for (std::size_t i = 1; i < raw_val.size(); ++i) {
                const char c = raw_val[i];
                if (c == quote) break;
                if (quote == '"' && c == '\\' && i + 1 < raw_val.size()) {
                    const char next = raw_val[i + 1];
                    if (next == 'n') { val.push_back('\n'); ++i; continue; }
                    if (next == 'r') { val.push_back('\r'); ++i; continue; }
                    if (next == 't') { val.push_back('\t'); ++i; continue; }
                    if (next == '"' || next == '\\' || next == '$') {
                        val.push_back(next);
                        ++i;
                        continue;
                    }
                }
                val.push_back(c);
            }
            if (quote == '"') {
                val = expand_dotenv_vars(val, base_env, result);
            }
            result[key] = std::move(val);
        } else {
            std::string raw_str(raw_val);
            bool in_escape = false;
            for (std::size_t i = 0; i < raw_str.size(); ++i) {
                if (in_escape) {
                    in_escape = false;
                    continue;
                }
                if (raw_str[i] == '\\') {
                    in_escape = true;
                    continue;
                }
                if (raw_str[i] == '#' &&
                    (i == 0 || std::isspace(static_cast<unsigned char>(raw_str[i - 1])))) {
                    raw_str.resize(i);
                    break;
                }
            }
            std::string val = trim_ascii(raw_str);
            val = expand_dotenv_vars(val, base_env, result);
            result[key] = std::move(val);
        }
    }
    return result;
}

std::map<std::string, std::string> EnvFile::parse_file(
    const std::filesystem::path& file_path,
    const std::map<std::string, std::string>& base_env) {
    std::ifstream in(file_path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("Failed to read environment file: " + file_path.string());
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return parse_dotenv(ss.str(), base_env);
}

} // namespace yv::configuration
