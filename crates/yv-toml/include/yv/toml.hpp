#pragma once
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <toml.hpp>

namespace yv::toml {

/// Разобрать TOML-документ из строки (обертка над toml11::parse_str).
inline ::toml::value parse(std::string_view source) {
    return ::toml::parse_str(std::string(source));
}

/// Разобрать TOML-документ с именем файла для диагностики.
inline ::toml::value parse(std::string_view source, std::string_view filename) {
    std::istringstream iss{std::string(source)};
    return ::toml::parse(iss, std::string(filename));
}

/// Разобрать TOML-файл с диска.
inline ::toml::value parse_file(const std::string& path) {
    std::ifstream ifs(path);
    if (!ifs) {
        throw std::runtime_error("Failed to open TOML file: " + path);
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return parse(oss.str(), path);
}

/// Сериализовать toml::value обратно в строку.
inline std::string serialize(const ::toml::value& v) {
    return ::toml::format(v);
}

} // namespace yv::toml
