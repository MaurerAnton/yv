// Встроенные команды `yv cache dir|size|prune|clean` поверх `yv-cache`.

#include "builtin_commands.hpp"

#include "yv/cache.hpp"

#include <filesystem>
#include <ostream>
#include <string>

namespace yv::app {

namespace fs = std::filesystem;

yv::command_support::ExitStatus run_cache_command(
    const yv::cli::CacheCommand& cmd,
    const yv::cli::GlobalArgs& global,
    const fs::path& /*cwd*/,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err) {
    try {
        auto cache = yv::cache::Cache::from_settings(global.no_cache, global.cache_dir);

        return std::visit(
            [&](const auto& sub) -> yv::command_support::ExitStatus {
                using T = std::decay_t<decltype(sub)>;
                if constexpr (std::is_same_v<T, yv::cli::CacheDirArgs>) {
                    out << cache.root().string() << "\n";
                    return yv::command_support::ExitStatus::Success;
                } else if constexpr (std::is_same_v<T, yv::cli::CacheSizeArgs>) {
                    auto stats = cache.size();
                    if (sub.output_format == yv::cli::CacheSizeOutputFormat::Machine) {
                        out << stats.total_bytes << "\n";
                    } else {
                        out << yv::command_support::format_bytes(stats.total_bytes) << "\n";
                    }
                    return yv::command_support::ExitStatus::Success;
                } else if constexpr (std::is_same_v<T, yv::cli::CachePruneArgs>) {
                    yv::cache::NullCleanReporter reporter;
                    auto removed = cache.prune(sub.ci, reporter);
                    if (printer.stderr_enabled()) {
                        err << "Pruning cache at: " << cache.root().string() << "\n";
                        if (removed.num_files == 0 && removed.num_dirs == 0) {
                            err << "No unused entries found\n";
                        } else {
                            err << "Removed " << removed.num_files << " files ("
                                << yv::command_support::format_bytes(removed.total_bytes) << ")\n";
                        }
                    }
                    return yv::command_support::ExitStatus::Success;
                } else {
                    // CacheCleanArgs
                    yv::cache::NullCleanReporter reporter;
                    yv::cache::Removal total;
                    if (sub.package.empty()) {
                        if (printer.stderr_enabled()) {
                            err << "Clearing cache at: " << cache.root().string() << "\n";
                        }
                        total = cache.clear(reporter);
                    } else {
                        for (const auto& pkg : sub.package) {
                            total += cache.remove(pkg, reporter);
                        }
                    }
                    if (printer.stderr_enabled()) {
                        err << "Removed " << total.num_files << " files ("
                            << yv::command_support::format_bytes(total.total_bytes) << ")\n";
                    }
                    return yv::command_support::ExitStatus::Success;
                }
            },
            cmd);
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

} // namespace yv::app
