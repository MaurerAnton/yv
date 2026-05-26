#pragma once
// yv-install-wheel: Wheel installation (unpack, link, scripts)
// C++20 translation of uv-install-wheel from uv

#include <string>
#include <string_view>
#include <vector>
#include <filesystem>
#include <optional>
#include "yv/distribution_types.hpp"

namespace yv::install {

/// Wheel filename parsed into components
struct WheelName {
    std::string distribution;  // package name
    std::string version;       // PEP 440 version
    std::string build_tag;     // optional build number
    std::string python_tag;    // e.g., "py3", "cp310"
    std::string abi_tag;       // e.g., "none", "abi3"
    std::string platform_tag;  // e.g., "any", "manylinux_x86_64"

    static std::optional<WheelName> parse(std::string_view filename);
    std::string to_string() const;
};

/// A script entry point defined by a wheel
struct WheelScript {
    std::string name;           // command name
    std::string module;         // Python module
    std::string function;       // function in module
    std::string gui_script;     // optional GUI variant

    void install(const std::string& bin_dir) const;
    void uninstall(const std::string& bin_dir) const;
};

/// Wheel installer — handles unpacking, linking, and script generation
class WheelInstaller {
public:
    WheelInstaller() = default;

    /// Install a wheel file to a target directory
    bool install(const std::string& wheel_path, const std::string& target_dir,
                 bool generate_scripts = true, bool compile_pyc = true);

    /// Uninstall a previously installed wheel
    bool uninstall(const std::string& dist_name, const std::string& target_dir);

    /// Get the record of installed files for a distribution
    std::vector<std::string> get_installed_files(const std::string& dist_name,
                                                  const std::string& target_dir) const;

private:
    bool unpack_wheel(const std::string& wheel_path, const std::string& target_dir);
    bool install_data(const std::string& src_dir, const std::string& target_dir);
    bool generate_wheel_scripts(const std::string& target_dir,
                                 const std::string& bin_dir);
    bool compile_python_files(const std::string& target_dir);

    std::string last_dist_name_;
    std::string last_dist_version_;
};

/// Linker — creates links from wheel installs to site-packages
class Linker {
public:
    enum class Mode { Clone, Copy, Hardlink, Symlink };

    Linker() = default;

    /// Set the link mode
    void set_mode(Mode mode) { mode_ = mode; }
    Mode mode() const { return mode_; }

    /// Link a file or directory from source to target
    bool link(const std::filesystem::path& src, const std::filesystem::path& dst);

    /// Check if hardlinks are supported on this filesystem
    static bool hardlinks_supported(const std::filesystem::path& test_dir);

private:
    Mode mode_{Mode::Symlink};
    bool clone(const std::filesystem::path& src, const std::filesystem::path& dst);
    bool copy_dir(const std::filesystem::path& src, const std::filesystem::path& dst);
    bool hardlink_file(const std::filesystem::path& src, const std::filesystem::path& dst);
    bool symlink_file(const std::filesystem::path& src, const std::filesystem::path& dst);
};

} // namespace yv::install
