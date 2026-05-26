#pragma once
#include <string>
#include <vector>
#include <functional>
#include <memory>
#include "yv/distribution_types.hpp"
#include "yv/pep440.hpp"

namespace yv::dispatch {

/// Build dispatch — coordinates source builds
class BuildDispatch {
public:
    BuildDispatch() = default;

    /// Set up a build environment
    bool setup(const std::string& source_dir, const std::string& wheel_dir);

    /// Run the build backend to produce a wheel
    bool build_wheel(const std::string& source_dir, const std::string& output_dir,
                     const std::string& backend = "hatchling.build");

    /// Build a source distribution
    bool build_sdist(const std::string& source_dir, const std::string& output_dir);

    /// Get the isolated build environment path
    std::string build_env_path() const;

private:
    std::string temp_dir_;
    std::string source_dir_;
    std::string wheel_dir_;
};

} // namespace yv::dispatch
