#include "yv/static.hpp"

#include <cctype>
#include <charconv>
#include <cstring>
#include <vector>

namespace yv::statics {

std::optional<std::string> get_env_with_yv_fallback(std::string_view uv_name,
                                                    std::string_view yv_name) {
    std::string uv_key(uv_name);
    if (const char* v = std::getenv(uv_key.c_str())) {
        return std::string(v);
    }
    if (!yv_name.empty()) {
        std::string yv_key(yv_name);
        if (const char* v = std::getenv(yv_key.c_str())) {
            return std::string(v);
        }
    }
    return std::nullopt;
}

std::optional<bool> parse_boolish_environment_variable(std::string_view name) {
    std::string key(name);
    const char* raw = std::getenv(key.c_str());
    if (!raw) {
        return std::nullopt;
    }

    std::string lower;
    lower.reserve(std::strlen(raw));
    for (const char* p = raw; *p; ++p) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));
    }

    if (lower == "y" || lower == "yes" || lower == "t" || lower == "true" || lower == "on" || lower == "1") {
        return true;
    }
    if (lower == "n" || lower == "no" || lower == "f" || lower == "false" || lower == "off" || lower == "0") {
        return false;
    }

    throw InvalidEnvironmentVariable(key, std::string(raw), "expected a boolish value");
}

std::optional<std::size_t> parse_usize_environment_variable(std::string_view name) {
    std::string key(name);
    const char* raw = std::getenv(key.c_str());
    if (!raw) {
        return std::nullopt;
    }
    std::string_view sv(raw);
    if (sv.empty()) {
        throw InvalidEnvironmentVariable(key, std::string(raw), "expected a non-negative integer");
    }
    std::size_t parsed = 0;
    const char* begin = raw;
    const char* end = raw + sv.size();
    auto res = std::from_chars(begin, end, parsed);
    if (res.ec != std::errc{} || res.ptr != end) {
        throw InvalidEnvironmentVariable(key, std::string(raw), "expected a non-negative integer");
    }
    return parsed;
}

std::optional<std::chrono::milliseconds> parse_duration_environment_variable(std::string_view name) {
    std::string key(name);
    const char* raw = std::getenv(key.c_str());
    if (!raw) {
        return std::nullopt;
    }
    std::string_view sv(raw);
    if (sv.empty()) {
        throw InvalidEnvironmentVariable(key, std::string(raw), "expected a duration");
    }

    // Определяем суффикс единиц (ms, s, m, h) или просто целое число секунд.
    uint64_t mult_ms = 1000;
    std::string_view num_part = sv;
    if (sv.size() >= 2 && sv.substr(sv.size() - 2) == "ms") {
        mult_ms = 1;
        num_part = sv.substr(0, sv.size() - 2);
    } else if (sv.back() == 's') {
        mult_ms = 1000;
        num_part = sv.substr(0, sv.size() - 1);
    } else if (sv.back() == 'm') {
        mult_ms = 60 * 1000;
        num_part = sv.substr(0, sv.size() - 1);
    } else if (sv.back() == 'h') {
        mult_ms = 3600 * 1000;
        num_part = sv.substr(0, sv.size() - 1);
    }

    uint64_t parsed = 0;
    auto res = std::from_chars(num_part.data(), num_part.data() + num_part.size(), parsed);
    if (res.ec != std::errc{} || res.ptr != num_part.data() + num_part.size()) {
        throw InvalidEnvironmentVariable(key, std::string(raw), "expected a duration");
    }
    return std::chrono::milliseconds(parsed * mult_ms);
}

std::optional<std::string> parse_string_environment_variable(std::string_view name) {
    std::string key(name);
    const char* raw = std::getenv(key.c_str());
    if (!raw || raw[0] == '\0') {
        return std::nullopt;
    }
    return std::string(raw);
}

bool is_known_standard_library_package(uint8_t minor_version, std::string_view package) {
    static const std::unordered_set<std::string_view> k_all = {
        "abc", "antigravity", "argparse", "array",
        "ast", "asyncio", "atexit", "base64",
        "bdb", "binascii", "bisect", "builtins",
        "bz2", "calendar", "cmath", "cmd",
        "code", "codecs", "codeop", "collections",
        "colorsys", "compileall", "concurrent", "configparser",
        "contextlib", "contextvars", "copy", "copyreg",
        "cprofile", "csv", "ctypes", "curses",
        "dataclasses", "datetime", "dbm", "decimal",
        "difflib", "dis", "doctest", "email",
        "encodings", "ensurepip", "enum", "errno",
        "faulthandler", "fcntl", "filecmp", "fileinput",
        "fnmatch", "fractions", "ftplib", "functools",
        "gc", "genericpath", "getopt", "getpass",
        "gettext", "glob", "grp", "gzip",
        "hashlib", "heapq", "hmac", "html",
        "http", "idlelib", "imaplib", "importlib",
        "inspect", "io", "ipaddress", "itertools",
        "json", "keyword", "linecache", "locale",
        "logging", "lzma", "mailbox", "marshal",
        "math", "mimetypes", "mmap", "modulefinder",
        "msvcrt", "multiprocessing", "netrc", "nt",
        "ntpath", "nturl2path", "numbers", "opcode",
        "operator", "optparse", "os", "pathlib",
        "pdb", "pickle", "pickletools", "pkgutil",
        "platform", "plistlib", "poplib", "posix",
        "posixpath", "pprint", "profile", "pstats",
        "pty", "pwd", "py-compile", "pyclbr",
        "pydoc", "pydoc-data", "pyexpat", "queue",
        "quopri", "random", "re", "readline",
        "reprlib", "resource", "rlcompleter", "runpy",
        "sched", "secrets", "select", "selectors",
        "shelve", "shlex", "shutil", "signal",
        "site", "smtplib", "socket", "socketserver",
        "sqlite3", "ssl", "stat", "statistics",
        "string", "stringprep", "struct", "subprocess",
        "symtable", "sys", "sysconfig", "syslog",
        "tabnanny", "tarfile", "tempfile", "termios",
        "textwrap", "this", "threading", "time",
        "timeit", "tkinter", "token", "tokenize",
        "trace", "traceback", "tracemalloc", "tty",
        "turtle", "turtledemo", "types", "typing",
        "unicodedata", "unittest", "urllib", "uuid",
        "venv", "warnings", "wave", "weakref",
        "webbrowser", "winreg", "winsound", "wsgiref",
        "xml", "xmlrpc", "xx", "xxlimited",
        "xxsubtype", "zipapp", "zipfile", "zipimport",
        "zlib",
    };
    if ((true) && k_all.contains(package)) return true;
    static const std::unordered_set<std::string_view> k_py7 = {
        "aifc", "asynchat", "asyncore", "audioop",
        "binhex", "cgi", "cgitb", "chunk",
        "crypt", "distutils", "dummy-threading", "formatter",
        "imghdr", "imp", "lib2to3", "macpath",
        "mailcap", "msilib", "nis", "nntplib",
        "ossaudiodev", "parser", "pipes", "smtpd",
        "sndhdr", "spwd", "sre-compile", "sre-constants",
        "sre-parse", "sunau", "symbol", "telnetlib",
        "uu", "xdrlib",
    };
    if ((minor_version == 7) && k_py7.contains(package)) return true;
    static const std::unordered_set<std::string_view> k_py8 = {
        "aifc", "asynchat", "asyncore", "audioop",
        "binhex", "cgi", "cgitb", "chunk",
        "crypt", "distutils", "dummy-threading", "formatter",
        "imghdr", "imp", "lib2to3", "mailcap",
        "msilib", "nis", "nntplib", "ossaudiodev",
        "parser", "pipes", "smtpd", "sndhdr",
        "spwd", "sre-compile", "sre-constants", "sre-parse",
        "sunau", "symbol", "telnetlib", "uu",
        "xdrlib",
    };
    if ((minor_version == 8) && k_py8.contains(package)) return true;
    static const std::unordered_set<std::string_view> k_py9 = {
        "aifc", "asynchat", "asyncore", "audioop",
        "binhex", "cgi", "cgitb", "chunk",
        "crypt", "distutils", "formatter", "graphlib",
        "imghdr", "imp", "lib2to3", "mailcap",
        "msilib", "nis", "nntplib", "ossaudiodev",
        "parser", "pipes", "smtpd", "sndhdr",
        "spwd", "sre-compile", "sre-constants", "sre-parse",
        "sunau", "symbol", "telnetlib", "uu",
        "xdrlib", "zoneinfo",
    };
    if ((minor_version == 9) && k_py9.contains(package)) return true;
    static const std::unordered_set<std::string_view> k_py10 = {
        "aifc", "asynchat", "asyncore", "audioop",
        "binhex", "cgi", "cgitb", "chunk",
        "crypt", "distutils", "graphlib", "imghdr",
        "imp", "lib2to3", "mailcap", "msilib",
        "nis", "nntplib", "ossaudiodev", "pipes",
        "smtpd", "sndhdr", "spwd", "sre-compile",
        "sre-constants", "sre-parse", "sunau", "telnetlib",
        "uu", "xdrlib", "xxlimited-35", "zoneinfo",
    };
    if ((minor_version == 10) && k_py10.contains(package)) return true;
    static const std::unordered_set<std::string_view> k_py11 = {
        "aifc", "asynchat", "asyncore", "audioop",
        "cgi", "cgitb", "chunk", "crypt",
        "distutils", "graphlib", "imghdr", "imp",
        "lib2to3", "mailcap", "msilib", "nis",
        "nntplib", "ossaudiodev", "pipes", "smtpd",
        "sndhdr", "spwd", "sre-compile", "sre-constants",
        "sre-parse", "sunau", "telnetlib", "tomllib",
        "uu", "xdrlib", "xxlimited-35", "zoneinfo",
    };
    if ((minor_version == 11) && k_py11.contains(package)) return true;
    static const std::unordered_set<std::string_view> k_py12 = {
        "aifc", "audioop", "cgi", "cgitb",
        "chunk", "crypt", "graphlib", "imghdr",
        "lib2to3", "mailcap", "msilib", "nis",
        "nntplib", "ossaudiodev", "pipes", "sndhdr",
        "spwd", "sre-compile", "sre-constants", "sre-parse",
        "sunau", "telnetlib", "tomllib", "uu",
        "xdrlib", "xxlimited-35", "zoneinfo",
    };
    if ((minor_version == 12) && k_py12.contains(package)) return true;
    static const std::unordered_set<std::string_view> k_py13 = {
        "graphlib", "sre-compile", "sre-constants", "sre-parse",
        "tomllib", "xxlimited-35", "zoneinfo",
    };
    if ((minor_version == 13) && k_py13.contains(package)) return true;
    static const std::unordered_set<std::string_view> k_py14 = {
        "annotationlib", "compression", "graphlib", "sre-compile",
        "sre-constants", "sre-parse", "tomllib", "xxlimited-35",
        "zoneinfo",
    };
    if ((minor_version == 14) && k_py14.contains(package)) return true;
    static const std::unordered_set<std::string_view> k_py15 = {
        "annotationlib", "compression", "graphlib", "profiling",
        "tomllib", "xxlimited-35", "zoneinfo",
    };
    if ((minor_version == 15) && k_py15.contains(package)) return true;
    (void)minor_version;
    return false;
}

} // namespace yv::statics
