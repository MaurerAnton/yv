// yv-publish-commands: реализация команды `yv publish`.

#include "yv/publish_commands.hpp"

#include "yv/auth.hpp"
#include "yv/globfilter.hpp"
#include "yv/publish.hpp"
#include "yv/workspace.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <ostream>
#include <string>
#include <vector>

namespace yv::publish_cmd {

namespace fs = std::filesystem;

namespace {

/// Прочитать переменную окружения с приоритетом UV_* / YV_*.
std::optional<std::string> get_env_opt(const char* primary, const char* secondary = nullptr) {
    if (const char* v = std::getenv(primary); v != nullptr && *v != '\0') {
        return std::string(v);
    }
    if (secondary != nullptr) {
        if (const char* v = std::getenv(secondary); v != nullptr && *v != '\0') {
            return std::string(v);
        }
    }
    return std::nullopt;
}

/// Является ли файл поддерживаемым дистрибутивом (.whl / .tar.gz / .zip).
bool is_distribution_file(const fs::path& p) {
    const std::string name = p.filename().string();
    return name.ends_with(".whl") || name.ends_with(".tar.gz") || name.ends_with(".zip");
}

/// Развернуть переданные пути и glob-паттерны в список дистрибутивов.
std::vector<fs::path> collect_distribution_files(const std::vector<fs::path>& inputs,
                                                 const fs::path& base_dir) {
    std::vector<fs::path> raw_inputs = inputs;
    if (raw_inputs.empty()) {
        raw_inputs.push_back(base_dir / "dist");
    }

    std::vector<fs::path> out;
    std::error_code ec;

    for (const auto& entry : raw_inputs) {
        const fs::path p = entry.is_absolute() ? entry : (base_dir / entry);
        const std::string raw_s = entry.generic_string();

        // Если передан glob-паттерн (например `dist/*` или `dist/*.whl`).
        if (raw_s.find_first_of("*?[") != std::string::npos) {
            fs::path search_root = base_dir;
            std::string pattern = raw_s;
            if (entry.is_absolute()) {
                search_root = entry.parent_path();
                pattern = entry.filename().generic_string();
            }
            try {
                auto glob = yv::globfilter::PortableGlob::parse(
                    pattern, yv::globfilter::PortableGlobParser::Uv);
                if (fs::is_directory(search_root, ec)) {
                    for (const auto& de : fs::recursive_directory_iterator(search_root, ec)) {
                        if (!de.is_regular_file(ec)) continue;
                        fs::path rel = de.path().lexically_relative(search_root);
                        if (glob.is_match(rel.generic_string()) && is_distribution_file(de.path())) {
                            out.push_back(de.path());
                        }
                    }
                }
            } catch (...) {
            }
            continue;
        }

        if (fs::is_directory(p, ec)) {
            for (const auto& de : fs::directory_iterator(p, ec)) {
                if (de.is_regular_file(ec) && is_distribution_file(de.path())) {
                    out.push_back(de.path());
                }
            }
        } else if (fs::is_regular_file(p, ec)) {
            out.push_back(p);
        }
    }

    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

/// Преобразовать режим доверенной публикации из CLI в `yv::publish::TrustedPublishing`.
yv::publish::TrustedPublishing convert_trusted(yv::cli::TrustedPublishing tp) {
    switch (tp) {
        case yv::cli::TrustedPublishing::Always:
            return yv::publish::TrustedPublishing::Always;
        case yv::cli::TrustedPublishing::Never:
            return yv::publish::TrustedPublishing::Never;
        case yv::cli::TrustedPublishing::Automatic:
            return yv::publish::TrustedPublishing::Automatic;
    }
    return yv::publish::TrustedPublishing::Automatic;
}

} // namespace

yv::command_support::ExitStatus publish(
    const yv::cli::PublishArgs& args,
    const yv::cli::GlobalArgs& global,
    const fs::path& cwd,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err) {
    (void)out;
    try {
        const fs::path base_dir = global.directory.has_value()
                                      ? (global.directory->is_absolute()
                                             ? *global.directory
                                             : (cwd / *global.directory))
                                      : cwd;

        auto files = collect_distribution_files(args.files, base_dir);
        if (files.empty()) {
            err << "error: No files found to publish\n";
            return yv::command_support::ExitStatus::Failure;
        }

        yv::publish::PublishOptions opts;
        opts.dry_run = args.dry_run;
        opts.no_attestations = args.no_attestations;
        opts.skip_existing = args.skip_existing;
        opts.trusted_publishing = convert_trusted(args.trusted_publishing);
        opts.insecure_hosts = global.allow_insecure_host;

        // Разрешаем URL публикации: CLI -> UV_PUBLISH_URL -> pyproject.toml -> PyPI.
        if (args.publish_url.has_value() && !args.publish_url->empty()) {
            opts.publish_url = *args.publish_url;
        } else if (auto env_url = get_env_opt("UV_PUBLISH_URL", "YV_PUBLISH_URL")) {
            opts.publish_url = *env_url;
        } else {
            if (auto ws = yv::workspace::Workspace::try_discover(base_dir); ws.has_value()) {
                const auto& py = ws->pyproject_toml();
                if (args.index.has_value() && py.tool_uv.has_value()) {
                    for (const auto& idx : py.tool_uv->index) {
                        if (idx.name == *args.index) {
                            if (idx.publish_url.has_value() && !idx.publish_url->empty()) {
                                opts.publish_url = *idx.publish_url;
                            } else if (!idx.url.empty()) {
                                opts.publish_url = idx.url;
                            }
                            break;
                        }
                    }
                } else if (py.tool_uv.has_value() && py.tool_uv->publish_url.has_value() &&
                           !py.tool_uv->publish_url->empty()) {
                    opts.publish_url = *py.tool_uv->publish_url;
                }
            }
        }

        // URL проверки существующих файлов (--check-url / UV_PUBLISH_CHECK_URL).
        if (args.check_url.has_value() && !args.check_url->empty()) {
            opts.check_url = *args.check_url;
        } else if (auto env_chk = get_env_opt("UV_PUBLISH_CHECK_URL", "YV_PUBLISH_CHECK_URL")) {
            opts.check_url = *env_chk;
        }

        // Учётные данные: CLI -> переменные окружения -> сохранённое хранилище.
        if (args.token.has_value() && !args.token->empty()) {
            opts.token = *args.token;
        } else if (auto env_tok = get_env_opt("UV_PUBLISH_TOKEN", "YV_PUBLISH_TOKEN")) {
            opts.token = *env_tok;
        }

        if (args.username.has_value() && !args.username->empty()) {
            opts.username = *args.username;
        } else if (auto env_u = get_env_opt("UV_PUBLISH_USERNAME", "YV_PUBLISH_USERNAME")) {
            opts.username = *env_u;
        }

        if (args.password.has_value() && !args.password->empty()) {
            opts.password = *args.password;
        } else if (auto env_p = get_env_opt("UV_PUBLISH_PASSWORD", "YV_PUBLISH_PASSWORD")) {
            opts.password = *env_p;
        }

        // Если токен/пароль не заданы явно, пробуем извлечь из URL или .netrc.
        if (!opts.token.has_value() && !opts.password.has_value()) {
            if (auto from_url = yv::auth::Credentials::from_url(opts.publish_url);
                from_url.has_value() && from_url->is_authenticated()) {
                if (auto u = from_url->username()) opts.username = std::string(*u);
                if (auto p = from_url->password_str()) opts.password = std::string(*p);
            }
        }

        if (printer.stderr_enabled()) {
            err << "Publishing " << files.size()
                << (files.size() == 1 ? " file to " : " files to ")
                << opts.publish_url << "\n";
        }

        auto summary = yv::publish::publish_files(files, opts);

        for (const auto& res : summary.results) {
            if (res.status == yv::publish::UploadStatus::Uploaded) {
                if (printer.stderr_enabled()) {
                    err << (summary.dry_run ? "Would upload " : "Uploading ")
                        << res.filename << "\n";
                }
            } else if (res.status == yv::publish::UploadStatus::AlreadyExists) {
                if (printer.stderr_enabled()) {
                    err << "File " << res.filename << " already exists, skipping\n";
                }
            } else {
                err << "error: Failed to publish " << res.filename << ": " << res.message << "\n";
            }
        }

        if (!summary.ok()) {
            return yv::command_support::ExitStatus::Failure;
        }

        if (printer.stderr_enabled()) {
            err << "Published " << summary.uploaded.size()
                << (summary.uploaded.size() == 1 ? " file" : " files");
            if (!summary.skipped.empty()) {
                err << " (" << summary.skipped.size() << " skipped)";
            }
            err << "\n";
        }
        return yv::command_support::ExitStatus::Success;
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

} // namespace yv::publish_cmd
