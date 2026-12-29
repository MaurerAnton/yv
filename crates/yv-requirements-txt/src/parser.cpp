// Реализация парсера и рекурсивного резолвера requirements.txt (порт uv-requirements-txt/src/lib.rs).

#include "yv/requirements_txt.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <set>
#include <sstream>

namespace yv::requirements_txt {

namespace {

std::string trim_copy(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
        s.remove_prefix(1);
    }
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
        s.remove_suffix(1);
    }
    return std::string(s);
}

std::string to_lower_copy(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

// Снять комментарий `# ...` вне кавычек (только если `#` в начале или после пробела).
std::string strip_inline_comment(std::string_view line) {
    bool in_single = false;
    bool in_double = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        char ch = line[i];
        if (ch == '\'' && !in_double) {
            in_single = !in_single;
        } else if (ch == '"' && !in_single) {
            in_double = !in_double;
        } else if (ch == '#' && !in_single && !in_double) {
            if (i == 0 || std::isspace(static_cast<unsigned char>(line[i - 1]))) {
                return std::string(line.substr(0, i));
            }
        }
    }
    return std::string(line);
}

// Разрешить путь относительно каталога ссылающегося файла.
std::filesystem::path resolve_relative(const std::filesystem::path& base_dir,
                                       const std::string& raw_path) {
    std::filesystem::path p(raw_path);
    if (p.is_absolute() || base_dir.empty()) {
        return p.lexically_normal();
    }
    return (base_dir / p).lexically_normal();
}

// Разделить "ключ=значение" для длинных опций.
bool split_opt_eq(std::string_view token, std::string_view& key, std::string_view& val) {
    if (!token.starts_with("--")) {
        return false;
    }
    auto eq = token.find('=');
    if (eq == std::string_view::npos) {
        return false;
    }
    key = token.substr(0, eq);
    val = token.substr(eq + 1);
    return true;
}

// Рекурсивный парсер с отслеживанием посещённых файлов и обработкой -r / -c.
struct RecursiveParser {
    const std::filesystem::path& working_dir;
    std::set<std::string> visited;
    RequirementsTxt result;

    explicit RecursiveParser(const std::filesystem::path& wd) : working_dir(wd) {}

    void parse_file(const std::filesystem::path& file_path,
                    const std::filesystem::path& relative_to,
                    bool is_constraint,
                    std::size_t include_line) {
        auto resolved = resolve_relative(relative_to, file_path.string());
        std::string key;
        std::error_code ec;
        auto canon = std::filesystem::weakly_canonical(resolved, ec);
        key = ec ? resolved.string() : canon.string();

        if (visited.contains(key)) {
            throw RequirementsTxtParserError(
                RequirementsTxtParserError::Kind::RecursiveCycle,
                "Recursive requirements inclusion detected: `" + key + "`",
                resolved,
                include_line,
                1);
        }
        visited.insert(key);

        std::ifstream in(resolved);
        if (!in.is_open()) {
            throw RequirementsTxtParserError(
                RequirementsTxtParserError::Kind::MissingFile,
                "Failed to read requirements file `" + resolved.string() + "`",
                resolved,
                include_line,
                1);
        }
        std::string content((std::istreambuf_iterator<char>(in)),
                            std::istreambuf_iterator<char>());
        auto base_dir = resolved.has_parent_path() ? resolved.parent_path() : relative_to;
        if (base_dir.empty()) {
            base_dir = working_dir;
        }
        parse_content(content, resolved, base_dir, is_constraint);
    }

    void parse_content(std::string_view content,
                       const std::filesystem::path& file_path,
                       const std::filesystem::path& base_dir,
                       bool is_constraint) {
        auto lines = RequirementsTxt::split_logical_lines(content);
        for (const auto& ll : lines) {
            std::string line = trim_copy(ll.text);
            if (line.empty()) {
                continue;
            }
            parse_statement(line, file_path, base_dir, ll.line_number, ll.column, is_constraint);
        }
    }

    void record_entry(RequirementEntry entry, bool editable, bool is_constraint) {
        if (is_constraint) {
            result.constraints_mut().push_back(std::move(entry));
        } else if (editable) {
            result.editables_mut().push_back(std::move(entry));
        } else {
            result.requirements_mut().push_back(std::move(entry));
        }
    }

    void parse_statement(const std::string& line,
                         const std::filesystem::path& file_path,
                         const std::filesystem::path& base_dir,
                         std::size_t line_no,
                         std::size_t column,
                         bool is_constraint) {
        // 1. Editable: `-e <target>` / `--editable <target>`
        if (line.starts_with("-e ") || line.starts_with("--editable ") ||
            line.starts_with("-e=") || line.starts_with("--editable=")) {
            auto sep = line.find_first_of(" =");
            std::string target = trim_copy(line.substr(sep + 1));
            if (target.empty()) {
                throw RequirementsTxtParserError(
                    RequirementsTxtParserError::Kind::InvalidOption,
                    "Missing path or URL for `--editable`",
                    file_path, line_no, column);
            }
            // Снять POSIX-кавычки, если строка в кавычках.
            if (auto unq = RequirementsTxt::unquote(target)) {
                target = *unq;
            }
            try {
                auto req = RequirementsTxtRequirement::parse(target, base_dir, true);
                RequirementEntry entry;
                entry.requirement = std::move(req);
                entry.editable = true;
                entry.origin = RequirementOrigin{file_path, line_no, column};
                record_entry(std::move(entry), true, is_constraint);
            } catch (const std::exception& ex) {
                throw RequirementsTxtParserError(
                    RequirementsTxtParserError::Kind::InvalidRequirement,
                    std::string("Invalid editable requirement: ") + ex.what(),
                    file_path, line_no, column, target);
            }
            return;
        }

        // 2. Includes: `-r <file>`, `--requirement <file>`, `-c <file>`, `--constraint <file>`
        auto handle_include = [&](bool as_constraint) -> bool {
            bool is_r = line.starts_with("-r ") || line.starts_with("--requirement ") ||
                        line.starts_with("-r=") || line.starts_with("--requirement=");
            bool is_c = line.starts_with("-c ") || line.starts_with("--constraint ") ||
                        line.starts_with("-c=") || line.starts_with("--constraint=");
            if (!(as_constraint ? is_c : is_r)) {
                return false;
            }
            auto sep = line.find_first_of(" =");
            std::string path_str = trim_copy(line.substr(sep + 1));
            if (auto unq = RequirementsTxt::unquote(path_str)) {
                path_str = *unq;
            }
            if (path_str.empty()) {
                throw RequirementsTxtParserError(
                    RequirementsTxtParserError::Kind::InvalidOption,
                    "Missing filename for requirements include option",
                    file_path, line_no, column);
            }
            parse_file(std::filesystem::path(path_str), base_dir,
                       is_constraint || as_constraint, line_no);
            return true;
        };
        if (handle_include(false) || handle_include(true)) {
            return;
        }

        // 3. Глобальные pip-опции (в том числе с `=`)
        if (line.starts_with("-") && !line.starts_with("-e")) {
            parse_pip_option(line, file_path, base_dir, line_no, column);
            return;
        }

        // 4. Неизвестные опции, начинающиеся с `--`
        if (line.starts_with("--")) {
            auto sep = line.find_first_of(" =");
            std::string opt = sep == std::string::npos ? line : line.substr(0, sep);
            throw RequirementsTxtParserError(
                RequirementsTxtParserError::Kind::UnsupportedOption,
                "Unsupported option in requirements file: `" + opt + "`",
                file_path, line_no, column);
        }

        // 5. Обычная строка требования с возможными хвостовыми `--hash=...`
        auto tokens = split_shell_tokens(line);
        std::string req_str;
        std::vector<std::string> hashes;

        for (std::size_t i = 0; i < tokens.size(); ++i) {
            const auto& tok = tokens[i];
            if (tok == "--hash" && i + 1 < tokens.size()) {
                auto h = parse_hash_option(tokens[++i]);
                if (!h) {
                    throw RequirementsTxtParserError(
                        RequirementsTxtParserError::Kind::InvalidOption,
                        "Invalid `--hash` format: `" + tokens[i] + "`",
                        file_path, line_no, column);
                }
                hashes.push_back(*h);
            } else if (tok.starts_with("--hash=")) {
                auto h = parse_hash_option(tok.substr(7));
                if (!h) {
                    throw RequirementsTxtParserError(
                        RequirementsTxtParserError::Kind::InvalidOption,
                        "Invalid `--hash` format: `" + tok + "`",
                        file_path, line_no, column);
                }
                hashes.push_back(*h);
            } else {
                if (!req_str.empty()) {
                    req_str += " ";
                }
                // Восстанавливаем строку требования без порчи кавычек URL/маркеров
                req_str += tok;
            }
        }

        if (req_str.empty()) {
            return;
        }

        try {
            auto req = RequirementsTxtRequirement::parse(req_str, base_dir, false);
            RequirementEntry entry;
            entry.requirement = std::move(req);
            entry.hashes = std::move(hashes);
            entry.editable = false;
            entry.origin = RequirementOrigin{file_path, line_no, column};
            record_entry(std::move(entry), false, is_constraint);
        } catch (const std::exception& ex) {
            throw RequirementsTxtParserError(
                RequirementsTxtParserError::Kind::InvalidRequirement,
                std::string("Invalid requirement: ") + ex.what(),
                file_path, line_no, column, req_str);
        }
    }

    void parse_pip_option(const std::string& line,
                          const std::filesystem::path& file_path,
                          const std::filesystem::path& base_dir,
                          std::size_t line_no,
                          std::size_t column) {
        std::string key;
        std::string value;
        auto space = line.find_first_of(" =");
        if (space != std::string::npos) {
            key = line.substr(0, space);
            // Если разделитель `=`, берём всё после него
            if (line[space] == '=') {
                value = trim_copy(line.substr(space + 1));
            } else {
                std::string rest = trim_copy(line.substr(space + 1));
                // Для --hash продолжаем разбор в parse_statement
                if (key == "--hash") {
                    auto tokens = split_shell_tokens(line);
                    if (tokens.size() >= 2) {
                        auto h = parse_hash_option(tokens[1]);
                        if (!h) {
                            throw RequirementsTxtParserError(
                                RequirementsTxtParserError::Kind::InvalidOption,
                                "Invalid `--hash` format: `" + tokens[1] + "`",
                                file_path, line_no, column);
                        }
                    }
                    return;
                }
                value = rest;
            }
        } else {
            key = line;
        }

        if (key == "--index-url" || key == "-i") {
            if (value.empty()) {
                throw RequirementsTxtParserError(
                    RequirementsTxtParserError::Kind::InvalidOption,
                    "Missing URL for `" + key + "`", file_path, line_no, column);
            }
            result.pip_options_mut().index_url = value;
        } else if (key == "--extra-index-url") {
            if (value.empty()) {
                throw RequirementsTxtParserError(
                    RequirementsTxtParserError::Kind::InvalidOption,
                    "Missing URL for `--extra-index-url`", file_path, line_no, column);
            }
            result.pip_options_mut().extra_index_urls.push_back(value);
        } else if (key == "--no-index") {
            result.pip_options_mut().no_index = true;
        } else if (key == "--find-links" || key == "-f") {
            if (value.empty()) {
                throw RequirementsTxtParserError(
                    RequirementsTxtParserError::Kind::InvalidOption,
                    "Missing value for `" + key + "`", file_path, line_no, column);
            }
            result.pip_options_mut().find_links.push_back(value);
        } else if (key == "--trusted-host") {
            result.pip_options_mut().trusted_hosts.push_back(value);
        } else if (key == "--pre") {
            result.pip_options_mut().pre = true;
        } else if (key == "--no-deps") {
            result.pip_options_mut().no_deps = true;
        } else if (key == "--require-hashes") {
            result.pip_options_mut().require_hashes = true;
        } else if (key == "--no-cache-dir") {
            result.pip_options_mut().no_cache_dir = true;
        } else if (key == "--system") {
            result.pip_options_mut().system = true;
        } else if (key == "--break-system-packages") {
            result.pip_options_mut().break_system_packages = true;
        } else if (key == "--only-binary") {
            if (value.empty()) {
                throw RequirementsTxtParserError(
                    RequirementsTxtParserError::Kind::InvalidOption,
                    "Missing value for `--only-binary`", file_path, line_no, column);
            }
            result.pip_options_mut().only_binary = value;
        } else if (key == "--no-binary") {
            if (value.empty()) {
                throw RequirementsTxtParserError(
                    RequirementsTxtParserError::Kind::InvalidOption,
                    "Missing value for `--no-binary`", file_path, line_no, column);
            }
            result.pip_options_mut().no_binary = value;
        } else if (key == "--python-version") {
            result.pip_options_mut().python_version = value;
        } else if (key == "--platform") {
            result.pip_options_mut().platform = value;
        } else if (key == "--implementation") {
            result.pip_options_mut().implementation = value;
        } else if (key == "--abi") {
            result.pip_options_mut().abi = value;
        } else if (key == "--hash") {
            if (!parse_hash_option(value)) {
                throw RequirementsTxtParserError(
                    RequirementsTxtParserError::Kind::InvalidOption,
                    "Invalid `--hash` format: `" + value + "`",
                    file_path, line_no, column);
            }
        } else {
            (void)base_dir;
            throw RequirementsTxtParserError(
                RequirementsTxtParserError::Kind::UnsupportedOption,
                "Unsupported option in requirements file: `" + key + "`",
                file_path, line_no, column);
        }
    }
};

} // namespace

// ============================================================
// PipOptions
// ============================================================

void PipOptions::merge_from(const PipOptions& other) {
    if (other.index_url.has_value()) {
        index_url = other.index_url;
    }
    extra_index_urls.insert(extra_index_urls.end(),
                            other.extra_index_urls.begin(),
                            other.extra_index_urls.end());
    if (other.no_index) {
        no_index = true;
    }
    find_links.insert(find_links.end(), other.find_links.begin(), other.find_links.end());
    trusted_hosts.insert(trusted_hosts.end(),
                         other.trusted_hosts.begin(),
                         other.trusted_hosts.end());
    if (other.pre) {
        pre = true;
    }
    if (other.no_deps) {
        no_deps = true;
    }
    if (other.no_cache_dir) {
        no_cache_dir = true;
    }
    if (other.require_hashes) {
        require_hashes = true;
    }
    if (other.system) {
        system = true;
    }
    if (other.break_system_packages) {
        break_system_packages = true;
    }
    if (other.no_binary.has_value()) {
        no_binary = other.no_binary;
    }
    if (other.only_binary.has_value()) {
        only_binary = other.only_binary;
    }
    if (other.python_version.has_value()) {
        python_version = other.python_version;
    }
    if (other.platform.has_value()) {
        platform = other.platform;
    }
    if (other.implementation.has_value()) {
        implementation = other.implementation;
    }
    if (other.abi.has_value()) {
        abi = other.abi;
    }
}

// ============================================================
// Ошибки парсера
// ============================================================

RequirementsTxtParserError::RequirementsTxtParserError(Kind k,
                                                       std::string msg,
                                                       std::filesystem::path f,
                                                       std::size_t ln,
                                                       std::size_t col,
                                                       std::string det)
    : std::runtime_error(std::move(msg)),
      kind(k),
      file(std::move(f)),
      line(ln),
      column(col),
      detail(std::move(det)) {}

std::string RequirementsTxtParserError::to_string() const {
    std::ostringstream oss;
    oss << what();
    if (!file.empty()) {
        oss << " (" << file.string();
        if (line > 0) {
            oss << ":" << line;
            if (column > 1) {
                oss << ":" << column;
            }
        }
        oss << ")";
    }
    if (!detail.empty()) {
        oss << ": `" << detail << "`";
    }
    return oss.str();
}

// ============================================================
// Вспомогательные функции
// ============================================================

std::optional<std::string> parse_hash_option(std::string_view value) {
    // Ожидается `<algorithm>:<digest>`, например `sha256:abcdef...`.
    auto colon = value.find(':');
    if (colon == std::string_view::npos || colon == 0 || colon + 1 >= value.size()) {
        return std::nullopt;
    }
    std::string algo = to_lower_copy(trim_copy(value.substr(0, colon)));
    std::string digest = to_lower_copy(trim_copy(value.substr(colon + 1)));
    if (algo.empty() || digest.empty()) {
        return std::nullopt;
    }
    for (char c : algo) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') {
            return std::nullopt;
        }
    }
    for (char c : digest) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') {
            return std::nullopt;
        }
    }
    return algo + ":" + digest;
}

bool is_vcs_url(std::string_view s) {
    return s.starts_with("git+") || s.starts_with("hg+") ||
           s.starts_with("svn+") || s.starts_with("bzr+");
}

bool is_direct_url_or_path(std::string_view s) {
    if (s.empty()) {
        return false;
    }
    if (is_vcs_url(s)) {
        return true;
    }
    if (s.starts_with("http://") || s.starts_with("https://") ||
        s.starts_with("file://") || s.starts_with("ftp://")) {
        return true;
    }
    if (s.starts_with("./") || s.starts_with("../") || s.starts_with("/") ||
        s.starts_with(".\\") || s.starts_with("..\\")) {
        return true;
    }
    // Путь с разделителем, например `packages/foo` или `foo/bar.git`
    if (s.find('/') != std::string_view::npos || s.find('\\') != std::string_view::npos) {
        // Но не PEP 508 с extras/маркером/версией
        if (s.find('[') == std::string_view::npos &&
            s.find(';') == std::string_view::npos &&
            s.find_first_of("<>=") == std::string_view::npos) {
            return true;
        }
    }
    return false;
}

// ============================================================
// RequirementsTxt
// ============================================================

std::vector<RequirementsTxt::LogicalLine> RequirementsTxt::split_logical_lines(
    std::string_view content) {
    std::vector<LogicalLine> out;
    std::istringstream iss{std::string(content)};
    std::string raw_line;
    std::size_t line_no = 0;

    std::string accumulated;
    std::size_t acc_start_line = 0;
    bool continuing = false;
    bool acc_continued = false;

    while (std::getline(iss, raw_line)) {
        ++line_no;
        if (!raw_line.empty() && raw_line.back() == '\r') {
            raw_line.pop_back();
        }

        std::string cleaned = strip_inline_comment(raw_line);
        bool has_continuation = false;
        // Определяем продолжение строки: символ `\` в самом конце (нечётное число `\`).
        if (!cleaned.empty() && cleaned.back() == '\\') {
            std::size_t bs_count = 0;
            for (std::size_t i = cleaned.size(); i > 0 && cleaned[i - 1] == '\\'; --i) {
                ++bs_count;
            }
            if (bs_count % 2 == 1) {
                cleaned.pop_back();
                has_continuation = true;
            }
        }

        if (!continuing) {
            acc_start_line = line_no;
            accumulated = cleaned;
            acc_continued = has_continuation;
        } else {
            accumulated += cleaned;
            acc_continued = acc_continued || has_continuation;
        }
        continuing = has_continuation;

        if (!continuing) {
            std::string trimmed = trim_copy(accumulated);
            if (!trimmed.empty()) {
                LogicalLine ll;
                ll.text = std::move(trimmed);
                ll.line_number = acc_start_line;
                ll.column = 1;
                ll.continued = acc_continued;
                out.push_back(std::move(ll));
            }
            accumulated.clear();
            acc_continued = false;
        }
    }

    // Если файл заканчивается продолжением строки, сохраняем накопленный текст без падения.
    if (continuing) {
        std::string trimmed = trim_copy(accumulated);
        if (!trimmed.empty()) {
            LogicalLine ll;
            ll.text = std::move(trimmed);
            ll.line_number = acc_start_line;
            ll.column = 1;
            ll.continued = true;
            out.push_back(std::move(ll));
        }
    }

    return out;
}

RequirementsTxt RequirementsTxt::parse(const std::filesystem::path& path,
                                       const std::filesystem::path& working_dir) {
    RecursiveParser parser(working_dir);
    std::filesystem::path base = working_dir;
    if (path.has_parent_path()) {
        base = path.parent_path();
    }
    parser.parse_file(path, base, false, 0);
    return parser.result;
}

RequirementsTxt RequirementsTxt::parse_str(std::string_view content,
                                           const std::filesystem::path& working_dir,
                                           const std::filesystem::path& relative_to) {
    RecursiveParser parser(working_dir);
    std::filesystem::path base = relative_to.empty() ? working_dir : relative_to;
    parser.parse_content(content, relative_to, base, false);
    return parser.result;
}

std::vector<RequirementEntry> RequirementsTxt::all_entries() const {
    std::vector<RequirementEntry> out;
    out.reserve(requirements_.size() + editables_.size() + constraints_.size());
    out.insert(out.end(), requirements_.begin(), requirements_.end());
    out.insert(out.end(), editables_.begin(), editables_.end());
    out.insert(out.end(), constraints_.begin(), constraints_.end());
    return out;
}

} // namespace yv::requirements_txt
