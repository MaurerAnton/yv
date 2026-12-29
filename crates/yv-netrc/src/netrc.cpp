#include "yv/netrc.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <iostream>
#include <sstream>

namespace yv::netrc {

// ============================================================================
// Lexer — ported from uv-netrc/src/lex.rs
// ============================================================================

class Lexer {
public:
    explicit Lexer(std::string_view content)
        : content_(content)
        , pos_(0)
        , lineno_(1)
    {}

    uint32_t lineno() const { return lineno_; }

    /// Read the rest of the current line (excluding newline).
    std::string read_line() {
        std::string result;
        while (pos_ < content_.size()) {
            char ch = content_[pos_++];
            if (ch == '\n') {
                lineno_++;
                return result;
            }
            result.push_back(ch);
        }
        return result;
    }

    /// Get the next whitespace-delimited token.
    /// Handles quoted strings (double-quote) and backslash escapes.
    std::string get_token() {
        // Check pushback queue first
        if (!pushback_.empty()) {
            auto token = std::move(pushback_.front());
            pushback_.pop_front();
            return token;
        }

        std::string token;

        while (pos_ < content_.size()) {
            char ch = content_[pos_++];

            // Skip whitespace
            if (ch == '\n' || ch == '\t' || ch == '\r' || ch == ' ') {
                if (ch == '\n') {
                    lineno_++;
                }
                continue;
            }

            // Quoted string
            if (ch == '"') {
                while (pos_ < content_.size()) {
                    ch = content_[pos_++];
                    if (ch == '"') {
                        return token;
                    }
                    if (ch == '\\') {
                        if (pos_ < content_.size()) {
                            token.push_back(content_[pos_++]);
                        } else {
                            token.push_back(' ');
                        }
                    } else {
                        token.push_back(ch);
                    }
                }
                return token; // unterminated quote — return what we have
            }

            // Regular token — backslash escapes the next char
            {
                char c = ch;
                if (ch == '\\') {
                    if (pos_ < content_.size()) {
                        c = content_[pos_++];
                    } else {
                        c = ' ';
                    }
                }
                token.push_back(c);

                // Read until whitespace
                while (pos_ < content_.size()) {
                    ch = content_[pos_++];
                    if (ch == '\n' || ch == '\t' || ch == '\r' || ch == ' ') {
                        if (ch == '\n') {
                            // Не поглощаем '\n', чтобы lineno() оставался на строке текущего токена.
                            --pos_;
                        }
                        return token;
                    }
                    if (ch == '\\') {
                        if (pos_ < content_.size()) {
                            c = content_[pos_++];
                        } else {
                            c = ' ';
                        }
                    } else {
                        c = ch;
                    }
                    token.push_back(c);
                }
            }
        }

        return token;
    }

    /// Push a token back so it will be returned by the next get_token() call.
    void push_token(const std::string& token) {
        pushback_.push_back(token);
    }

private:
    std::string_view content_;
    size_t pos_;
    uint32_t lineno_;
    std::deque<std::string> pushback_;
};

// ============================================================================
// Parser — ported from uv-netrc/src/netrc.rs
// ============================================================================

Netrc Netrc::parse(std::string_view content) {
    Netrc result;
    Lexer lexer(content);

    for (;;) {
        uint32_t saved_lineno = lexer.lineno();
        std::string tt = lexer.get_token();

        if (tt.empty()) {
            break;
        }

        // Comment line — skip to end of line
        if (!tt.empty() && tt[0] == '#') {
            if (lexer.lineno() == saved_lineno) {
                lexer.read_line();
            }
            continue;
        }

        std::string entryname;

        if (tt == "machine") {
            entryname = lexer.get_token();
        } else if (tt == "default") {
            entryname = "default";
        } else if (tt == "macdef") {
            entryname = lexer.get_token();
            // Дочитать остаток заголовка macdef до конца строки
            lexer.read_line();
            std::vector<std::string> lines;
            for (;;) {
                std::string line = lexer.read_line();
                // Trim whitespace
                size_t start = 0;
                while (start < line.size() && (line[start] == ' ' || line[start] == '\t' || line[start] == '\r')) {
                    start++;
                }
                size_t end = line.size();
                while (end > start && (line[end-1] == ' ' || line[end-1] == '\t' || line[end-1] == '\r')) {
                    end--;
                }
                std::string trimmed = line.substr(start, end - start);
                if (trimmed.empty()) {
                    break;
                }
                lines.push_back(std::move(trimmed));
            }
            result.macros[std::move(entryname)] = std::move(lines);
            continue;
        } else {
            throw ParsingError(lexer.lineno(), "bad toplevel token '" + tt + "'");
        }

        if (entryname.empty()) {
            throw ParsingError(lexer.lineno(), "missing '" + tt + "' name");
        }

        Authenticator auth;

        for (;;) {
            uint32_t prev_lineno = lexer.lineno();
            std::string inner_tt = lexer.get_token();

            if (!inner_tt.empty() && inner_tt[0] == '#') {
                if (lexer.lineno() == prev_lineno) {
                    lexer.read_line();
                }
                continue;
            }

            if (inner_tt.empty() || inner_tt == "machine" || inner_tt == "default" || inner_tt == "macdef") {
                result.hosts[entryname] = std::move(auth);
                if (!inner_tt.empty()) {
                    lexer.push_token(inner_tt);
                }
                break;
            } else if (inner_tt == "login" || inner_tt == "user") {
                auth.login = lexer.get_token();
            } else if (inner_tt == "account") {
                auth.account = lexer.get_token();
            } else if (inner_tt == "password") {
                auth.password = lexer.get_token();
            } else {
                throw ParsingError(lexer.lineno(), "bad follower token '" + inner_tt + "'");
            }
        }
    }

    return result;
}

// ============================================================================
// File I/O helpers
// ============================================================================

std::optional<std::filesystem::path> Netrc::locate_file() {
    // Check NETRC environment variable (expand leading ~ if present)
    const char* netrc_env = std::getenv("NETRC");
    if (netrc_env && netrc_env[0] != '\0') {
        std::filesystem::path p(netrc_env);
        if (netrc_env[0] == '~' && (netrc_env[1] == '/' || netrc_env[1] == '\0')) {
            const char* home_env = std::getenv("HOME");
            if (!home_env) home_env = std::getenv("USERPROFILE");
            if (home_env && home_env[0] != '\0') {
                p = std::filesystem::path(home_env);
                if (netrc_env[1] == '/') p /= std::string(netrc_env + 2);
            }
        }
        if (std::filesystem::exists(p)) {
            return p;
        }
    }

    // Check HOME environment variable (Unix)
    const char* home = std::getenv("HOME");
    if (!home) {
        // Fallback for Windows: USERPROFILE
        home = std::getenv("USERPROFILE");
    }
    if (home && home[0] != '\0') {
        std::filesystem::path p = std::filesystem::path(home) / ".netrc";
        if (std::filesystem::exists(p)) {
            return p;
        }
#ifdef _WIN32
        // Windows also looks for _netrc
        p = std::filesystem::path(home) / "_netrc";
        if (std::filesystem::exists(p)) {
            return p;
        }
#endif
    }

    return std::nullopt;
}

Netrc Netrc::from_env() {
    auto path = locate_file();
    if (!path.has_value()) {
        throw NetrcError(NetrcError::Kind::Io, "no netrc file found");
    }
    return from_file(*path);
}

Netrc Netrc::from_file(const std::filesystem::path& path) {
    // Read entire file
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        throw NetrcError(NetrcError::Kind::Io,
                         "I/O error: cannot open file '" + path.string() + "'");
    }

    std::streamsize size = file.tellg();
    file.seekg(0, std::ios::beg);

    std::string content(static_cast<size_t>(size), '\0');
    if (!file.read(content.data(), size)) {
        throw NetrcError(NetrcError::Kind::Io,
                         "I/O error: cannot read file '" + path.string() + "'");
    }

    try {
        return parse(content);
    } catch (const ParsingError& e) {
        throw NetrcError(
            NetrcError::Kind::Parsing,
            "parsing error in file '" + path.string() + "': " + e.what(),
            e);
    }
}

const Authenticator* Netrc::find(const std::string& host) const {
    auto it = hosts.find(host);
    if (it != hosts.end()) {
        return &it->second;
    }
    return nullptr;
}

const Authenticator* Netrc::find_or_default(const std::string& host) const {
    auto* auth = find(host);
    if (auth) {
        return auth;
    }
    return find("default");
}

std::string Netrc::to_string() const {
    std::ostringstream out;
    for (const auto& [host, attrs] : hosts) {
        out << "machine " << host << "\n";
        out << "\tlogin " << attrs.login << "\n";
        if (!attrs.account.empty()) {
            out << "\taccount  " << attrs.account << "\n";
        }
        out << "\tpassword  " << attrs.password << "\n";
    }
    for (const auto& [macro_name, lines] : macros) {
        out << "macdef " << macro_name << "\n";
        for (const auto& line : lines) {
            out << line << "\n";
        }
    }
    return out.str();
}

} // namespace yv::netrc
