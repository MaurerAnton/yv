// Встроенные команды `yv auth login|logout|token|dir` поверх `yv::auth::TextCredentialStore`.

#include "builtin_commands.hpp"

#include "yv/auth.hpp"

#include <filesystem>
#include <ostream>
#include <string>

namespace yv::app {

namespace fs = std::filesystem;

namespace {

/// Нормализовать имя сервиса (`pypi` -> `https://upload.pypi.org/legacy/`, и т.п.).
std::string normalize_service_url(const std::optional<std::string>& raw) {
    if (!raw.has_value() || raw->empty() || *raw == "pypi") {
        return "https://upload.pypi.org/legacy/";
    }
    if (*raw == "testpypi") {
        return "https://test.pypi.org/legacy/";
    }
    if (raw->find("://") == std::string::npos) {
        return "https://" + *raw;
    }
    return *raw;
}

/// Загрузить существующее файловое хранилище учётных данных (или вернуть пустое).
yv::auth::TextCredentialStore load_store(const fs::path& file_path) {
    std::error_code ec;
    if (fs::is_regular_file(file_path, ec)) {
        return yv::auth::TextCredentialStore::from_file(file_path);
    }
    return yv::auth::TextCredentialStore{};
}

} // namespace

yv::command_support::ExitStatus run_auth_command(
    const yv::cli::AuthCommand& cmd,
    const yv::cli::GlobalArgs& /*global*/,
    const fs::path& /*cwd*/,
    const yv::command_support::Printer& printer,
    std::ostream& out,
    std::ostream& err) {
    try {
        const fs::path creds_dir = yv::auth::TextCredentialStore::directory_path();
        const fs::path creds_file = yv::auth::TextCredentialStore::default_file();

        return std::visit(
            [&](const auto& sub) -> yv::command_support::ExitStatus {
                using T = std::decay_t<decltype(sub)>;
                if constexpr (std::is_same_v<T, yv::cli::AuthDirArgs>) {
                    out << creds_dir.string() << "\n";
                    return yv::command_support::ExitStatus::Success;
                } else if constexpr (std::is_same_v<T, yv::cli::AuthLoginArgs>) {
                    const std::string svc_url = normalize_service_url(sub.service);
                    auto service = yv::auth::Service::from_url(svc_url);

                    yv::auth::Credentials creds =
                        (sub.token.has_value() && !sub.token->empty())
                            ? yv::auth::Credentials::bearer(*sub.token)
                            : yv::auth::Credentials::basic(sub.username, sub.password);

                    if (!creds.is_authenticated()) {
                        err << "error: Provide `--token` or `--username` and `--password`\n";
                        return yv::command_support::ExitStatus::Failure;
                    }

                    auto store = load_store(creds_file);
                    store.insert(service, std::move(creds));
                    fs::create_directories(creds_file.parent_path());
                    store.write(creds_file);

                    if (printer.stderr_enabled()) {
                        err << "Stored credentials for `" << service.to_string() << "`\n";
                    }
                    return yv::command_support::ExitStatus::Success;
                } else if constexpr (std::is_same_v<T, yv::cli::AuthLogoutArgs>) {
                    if (sub.all) {
                        std::error_code ec;
                        if (fs::exists(creds_file, ec)) {
                            fs::remove(creds_file, ec);
                        }
                        if (printer.stderr_enabled()) {
                            err << "Removed all stored credentials\n";
                        }
                        return yv::command_support::ExitStatus::Success;
                    }

                    const std::string svc_url = normalize_service_url(sub.service);
                    auto store = load_store(creds_file);
                    std::optional<std::string_view> user_opt =
                        sub.username.has_value()
                            ? std::optional<std::string_view>(*sub.username)
                            : std::nullopt;
                    const bool removed = store.remove_for_url(svc_url, user_opt);
                    if (!removed) {
                        err << "error: No stored credentials found for `" << svc_url << "`\n";
                        return yv::command_support::ExitStatus::Failure;
                    }
                    store.write(creds_file);
                    if (printer.stderr_enabled()) {
                        err << "Removed credentials for `" << svc_url << "`\n";
                    }
                    return yv::command_support::ExitStatus::Success;
                } else {
                    // AuthTokenArgs
                    const std::string svc_url = normalize_service_url(sub.service);
                    auto store = load_store(creds_file);
                    auto creds = store.get_credentials(svc_url);
                    if (!creds.has_value()) {
                        err << "error: No stored credentials found for `" << svc_url << "`\n";
                        return yv::command_support::ExitStatus::Failure;
                    }
                    if (sub.username_only) {
                        if (auto u = creds->username()) {
                            out << *u << "\n";
                            return yv::command_support::ExitStatus::Success;
                        }
                        err << "error: Stored credential does not contain a username\n";
                        return yv::command_support::ExitStatus::Failure;
                    }
                    if (creds->kind() == yv::auth::Credentials::Kind::Bearer) {
                        out << creds->token().as_string() << "\n";
                        return yv::command_support::ExitStatus::Success;
                    }
                    if (auto p = creds->password_str()) {
                        out << *p << "\n";
                        return yv::command_support::ExitStatus::Success;
                    }
                    err << "error: Stored credential does not contain a token or password\n";
                    return yv::command_support::ExitStatus::Failure;
                }
            },
            cmd);
    } catch (const std::exception& e) {
        err << "error: " << e.what() << "\n";
        return yv::command_support::ExitStatus::Failure;
    }
}

} // namespace yv::app
