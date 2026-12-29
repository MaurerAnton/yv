#include "yv/git.hpp"

namespace yv::git {

GitRateLimit& github_rate_limit_status() {
    // Глобальный трекер состояния rate limit GitHub REST API.
    static GitRateLimit status;
    return status;
}

} // namespace yv::git
