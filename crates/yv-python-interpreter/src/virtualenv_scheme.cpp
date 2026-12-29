// yv-python-interpreter: обнаружение и схема виртуального окружения
// Паритет с upstream crates/uv-python-interpreter/src/virtualenv.rs

#include "yv/python_interpreter.hpp"

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>

namespace yv::python {

namespace {

// Разобрать простой key = value из pyvenv.cfg
std::optional<std::string> parse_pyvenv_value(const std::filesystem::path& cfg, std::string_view key) {
    std::ifstream in(cfg);
    if (!in) return std::nullopt;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        auto pos = line.find('=');
        if (pos == std::string::npos) continue;
        std::string k = line.substr(0, pos);
        // Обрезать пробелы
        while (!k.empty() && (k.back() == ' ' || k.back() == '\t')) k.pop_back();
        if (k != key) continue;
        std::string v = line.substr(pos + 1);
        std::size_t s = 0;
        while (s < v.size() && (v[s] == ' ' || v[s] == '\t')) ++s;
        return v.substr(s);
    }
    return std::nullopt;
}

} // namespace

// Проверить, валидный ли это каталог виртуального окружения (pyvenv.cfg + исполняемый файл)
bool is_valid_virtualenv_root(const std::filesystem::path& root) {
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec) || ec) return false;
    if (!std::filesystem::is_regular_file(root / "pyvenv.cfg", ec) || ec) return false;
#if defined(_WIN32)
    auto exe = root / "Scripts" / "python.exe";
#else
    auto exe = root / "bin" / "python";
    if (!std::filesystem::exists(exe, ec) || ec) {
        exe = root / "bin" / "python3";
    }
#endif
    return std::filesystem::exists(exe, ec) && !ec;
}

// Версия Python из pyvenv.cfg (поля version_info или version)
std::optional<PythonVersion> virtualenv_version_from_cfg(const std::filesystem::path& root) {
    auto cfg = root / "pyvenv.cfg";
    if (auto vi = parse_pyvenv_value(cfg, "version_info")) {
        auto parsed = PythonVersion::parse(*vi);
        if (std::holds_alternative<PythonVersion>(parsed)) {
            return std::get<PythonVersion>(parsed);
        }
    }
    if (auto v = parse_pyvenv_value(cfg, "version")) {
        // Обычно строка вида "3.12.8"
        auto sp = v->find(' ');
        std::string first = (sp == std::string::npos) ? *v : v->substr(0, sp);
        auto parsed = PythonVersion::parse(first);
        if (std::holds_alternative<PythonVersion>(parsed)) {
            return std::get<PythonVersion>(parsed);
        }
    }
    return std::nullopt;
}

} // namespace yv::python
