#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace yv::test_util {

/// Нормализовать имя дистрибутива для PEP 427/503 (нижний регистр, серии [-_.]+ -> '_').
std::string normalize_wheel_name(std::string_view name);

// ============================================================
// WheelBuilder — программная сборка .whl (PEP 427 / Core Metadata 2.3)
// ============================================================

/// Конструктор валидных wheel-архивов (.whl) в памяти или на диске.
/// Генерирует METADATA, WHEEL, entry_points.txt, произвольные файлы пакета,
/// секции .data/{scripts,data,headers,purelib,platlib} и RECORD с SHA-256.
class WheelBuilder {
public:
    explicit WheelBuilder(std::string name, std::string version = "0.1.0");

    // --- Метаданные Core Metadata 2.3 ---
    WheelBuilder& set_name(std::string name);
    WheelBuilder& set_version(std::string version);
    WheelBuilder& set_summary(std::string summary);
    WheelBuilder& set_requires_python(std::string spec);
    WheelBuilder& set_metadata_version(std::string ver);
    WheelBuilder& set_description(std::string desc);
    WheelBuilder& set_license(std::string lic);
    WheelBuilder& set_wheel_tag(std::string tag);
    WheelBuilder& set_root_is_purelib(bool purelib);
    WheelBuilder& set_generator(std::string generator);

    WheelBuilder& add_requires_dist(std::string requirement);
    WheelBuilder& add_provides_extra(std::string extra);
    WheelBuilder& add_classifier(std::string classifier);

    // --- Файлы пакета ---
    /// Добавить произвольный файл в корень архива (относительный путь внутри .whl).
    WheelBuilder& add_file(const std::string& rel_path, std::string_view content);
    /// Добавить Python-модуль верхнего уровня <module_name>.py.
    WheelBuilder& add_module(const std::string& module_name, std::string_view code);
    /// Добавить пакет <pkg_name>/__init__.py с указанным содержимым.
    WheelBuilder& add_package(const std::string& pkg_name, std::string_view init_code = "");

    // --- Точки входа (entry_points.txt) ---
    WheelBuilder& add_entry_point(const std::string& group, const std::string& script_name,
                                  const std::string& target);
    WheelBuilder& add_console_script(const std::string& script_name, const std::string& module,
                                     const std::string& func, const std::string& extra = "");
    WheelBuilder& add_gui_script(const std::string& script_name, const std::string& module,
                                 const std::string& func, const std::string& extra = "");

    // --- Файлы схемы .data/ ---
    WheelBuilder& add_data_script(const std::string& rel_name, std::string_view content);
    WheelBuilder& add_data_file(const std::string& rel_path, std::string_view content);
    WheelBuilder& add_headers_file(const std::string& rel_path, std::string_view content);
    WheelBuilder& add_purelib_file(const std::string& rel_path, std::string_view content);
    WheelBuilder& add_platlib_file(const std::string& rel_path, std::string_view content);

    // --- Генерация содержимого ---
    /// Сгенерированное содержимое METADATA (Core Metadata 2.3).
    std::string build_metadata() const;
    /// Сгенерированное содержимое файла WHEEL.
    std::string build_wheel_file() const;
    /// Сгенерированное содержимое entry_points.txt (пустая строка, если точек входа нет).
    std::string build_entry_points() const;
    /// Сгенерированное содержимое RECORD с SHA-256 (base64url без '=') и размерами.
    std::string build_record() const;

    /// Полный список путей внутри архива (включая METADATA, WHEEL, entry_points.txt, RECORD).
    std::vector<std::string> file_list() const;
    /// Прочитать содержимое любого файла внутри архива (включая генерируемые).
    std::optional<std::string> read_entry(const std::string& archive_path) const;

    /// Нормализованное имя дистрибутива (для имён файлов и .dist-info).
    std::string normalized_name() const;
    /// Каталог .dist-info внутри архива: <normalized>-<version>.dist-info.
    std::string dist_info_dir() const;
    /// Каталог .data внутри архива: <normalized>-<version>.data.
    std::string data_dir() const;
    /// Имя файла wheel: <normalized>-<version>-<tag>.whl.
    std::string wheel_filename() const;

    /// Собрать ZIP-архив .whl в память (детерминированные байты).
    std::vector<std::uint8_t> build() const;
    /// Записать .whl в указанный файл.
    std::filesystem::path write_to(const std::filesystem::path& path) const;
    /// Записать .whl в каталог под именем wheel_filename() и вернуть полный путь.
    std::filesystem::path write_to_dir(const std::filesystem::path& dir) const;

    const std::string& name() const noexcept { return name_; }
    const std::string& version() const noexcept { return version_; }

private:
    std::string name_;
    std::string version_;
    std::string summary_{"A test package built by yv-test"};
    std::string requires_python_;
    std::string metadata_version_{"2.3"};
    std::string description_;
    std::string license_;
    std::string wheel_tag_{"py3-none-any"};
    bool root_is_purelib_{true};
    std::string generator_{"yv-test"};

    std::vector<std::string> requires_dist_;
    std::vector<std::string> provides_extra_;
    std::vector<std::string> classifiers_;
    std::map<std::string, std::vector<std::pair<std::string, std::string>>> entry_points_;
    std::map<std::string, std::string> entries_;
};

// ============================================================
// SdistBuilder — программная сборка .tar.gz (POSIX ustar + gzip)
// ============================================================

/// Конструктор валидных source distribution (.tar.gz) с PKG-INFO, pyproject.toml
/// и файлами Python-пакета.
class SdistBuilder {
public:
    explicit SdistBuilder(std::string name, std::string version = "0.1.0");

    SdistBuilder& set_name(std::string name);
    SdistBuilder& set_version(std::string version);
    SdistBuilder& set_summary(std::string summary);
    SdistBuilder& set_requires_python(std::string spec);
    SdistBuilder& add_requires_dist(std::string requirement);
    /// Задать пользовательское содержимое pyproject.toml (иначе генерируется автоматически).
    SdistBuilder& set_pyproject_toml(std::string content);

    /// Добавить файл относительно корневой директории <name>-<version>/.
    SdistBuilder& add_file(const std::string& rel_path, std::string_view content);
    /// Добавить пакет <pkg_name>/__init__.py.
    SdistBuilder& add_package(const std::string& pkg_name, std::string_view init_code = "");
    /// Добавить модуль <module_name>.py.
    SdistBuilder& add_module(const std::string& module_name, std::string_view code);

    std::string normalized_name() const;
    /// Корневая директория архива: <normalized>-<version>.
    std::string pkg_dir() const;
    /// Имя файла: <normalized>-<version>.tar.gz.
    std::string sdist_filename() const;

    /// Сгенерированное содержимое PKG-INFO.
    std::string build_pkg_info() const;
    /// Сгенерированное (или пользовательское) содержимое pyproject.toml.
    std::string build_pyproject() const;
    /// Полный список путей внутри tar-архива.
    std::vector<std::string> file_list() const;

    /// Собрать несжатый POSIX ustar tar-архив.
    std::vector<std::uint8_t> build_tar() const;
    /// Собрать gzip-сжатый .tar.gz в память.
    std::vector<std::uint8_t> build() const;
    /// Записать .tar.gz в указанный файл.
    std::filesystem::path write_to(const std::filesystem::path& path) const;
    /// Записать .tar.gz в каталог под именем sdist_filename() и вернуть полный путь.
    std::filesystem::path write_to_dir(const std::filesystem::path& dir) const;

    const std::string& name() const noexcept { return name_; }
    const std::string& version() const noexcept { return version_; }

private:
    std::map<std::string, std::string> collect_files() const;

    std::string name_;
    std::string version_;
    std::string summary_{"A test package built by yv-test"};
    std::string requires_python_;
    std::vector<std::string> requires_dist_;
    std::string custom_pyproject_;
    std::map<std::string, std::string> files_;
};

// ============================================================
// Утилиты хеширования (OpenSSL / ZLIB), используемые WheelBuilder и MockPyPIServer
// ============================================================

/// SHA-256 дайджест в виде 32 сырых байт.
std::vector<std::uint8_t> sha256_bytes(const std::uint8_t* data, std::size_t size);
std::vector<std::uint8_t> sha256_bytes(const std::vector<std::uint8_t>& data);
std::vector<std::uint8_t> sha256_bytes(std::string_view data);

/// SHA-256 в шестнадцатеричном виде (lowercase hex, 64 символа).
std::string sha256_hex(const std::uint8_t* data, std::size_t size);
std::string sha256_hex(const std::vector<std::uint8_t>& data);
std::string sha256_hex(std::string_view data);

/// URL-safe base64 без padding (используется в RECORD по PEP 427).
std::string base64url_encode(const std::uint8_t* data, std::size_t size);
std::string base64url_encode(const std::vector<std::uint8_t>& data);

} // namespace yv::test_util
