#include "yv/state.hpp"
#include "yv/dirs.hpp"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <random>
#include <system_error>

namespace yv::state {

namespace {

std::filesystem::path make_unique_temp_dir() {
    std::error_code ec;
    auto base = std::filesystem::temp_directory_path(ec);
    if (ec || base.empty()) {
        base = "/tmp";
    }
    std::random_device rd;
    std::mt19937_64 gen(rd());
    std::uniform_int_distribution<uint64_t> dist;
    for (int attempt = 0; attempt < 32; ++attempt) {
        auto candidate = base / ("yv-state-" + std::to_string(static_cast<uint64_t>(
            std::chrono::steady_clock::now().time_since_epoch().count())) + "-" + std::to_string(dist(gen)));
        if (std::filesystem::create_directories(candidate, ec) && !ec) {
            return candidate;
        }
    }
    return base / "yv-state-fallback";
}

} // anonymous namespace

StateStore StateStore::from_path(std::filesystem::path root) {
    StateStore store;
    store.root_ = std::move(root);
    store.is_temp_ = false;
    return store;
}

StateStore StateStore::temp() {
    StateStore store;
    store.root_ = make_unique_temp_dir();
    store.is_temp_ = true;
    return store;
}

StateStore StateStore::from_settings(std::optional<std::filesystem::path> state_dir) {
    if (state_dir.has_value()) {
        return from_path(*state_dir);
    }

    // Приоритет: legacy dir (если уже существует) -> XDG/state dir -> ./uv
    if (auto legacy = dirs::legacy_user_state_dir()) {
        std::error_code ec;
        if (std::filesystem::exists(*legacy, ec) && !ec) {
            return from_path(*legacy);
        }
    }
    if (auto legacy = dirs::legacy_user_state_dir()) {
        std::error_code ec;
        if (std::filesystem::exists(*legacy, ec) && !ec) {
            return from_path(*legacy);
        }
    }
    if (auto dir = dirs::user_state_dir()) {
        return from_path(*dir);
    }
    return from_path(".uv");
}

std::filesystem::path StateStore::bucket(StateBucket state_bucket) const {
    if (root_.empty()) {
        return std::filesystem::path(bucket_name(state_bucket));
    }
    return root_ / bucket_name(state_bucket);
}

bool StateStore::init() const {
    if (root_.empty()) {
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(root_, ec);
    return !ec;
}

std::filesystem::path state_dir() {
    if (auto env = std::getenv("YV_STATE_DIR")) {
        if (env[0] != '\0') return std::filesystem::path(env);
    }
    if (auto env = std::getenv("UV_STATE_DIR")) {
        if (env[0] != '\0') return std::filesystem::path(env);
    }
    if (auto dir = dirs::user_state_dir()) {
        return *dir;
    }
    return std::filesystem::path("/tmp/yv-state");
}

std::filesystem::path cache_dir() {
    return dirs::cache();
}

std::filesystem::path data_dir() {
    if (auto dir = dirs::user_data_dir()) {
        return *dir;
    }
    return std::filesystem::path("/tmp/yv-data");
}

} // namespace yv::state
