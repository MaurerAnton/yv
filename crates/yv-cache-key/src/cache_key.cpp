#include "yv/cache_key.hpp"
#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace yv::cache_key {

// === CanonicalUrl ===

CanonicalUrl::CanonicalUrl(std::string url) : _url(std::move(url)) {
    // We store a normalized version: strip credentials, trailing slash,
    // handle github.com case, strip .git suffix, decode percent-encoding.
    std::string& s = _url;

    // Strip credentials
    auto at_pos = s.find('@');
    auto colon_pos = s.find("://");
    if (colon_pos != std::string::npos) {
        auto cred_start = colon_pos + 3;
        if (at_pos != std::string::npos && at_pos > cred_start) {
            auto colon_in_cred = s.find(':', cred_start);
            if (colon_in_cred != std::string::npos && colon_in_cred < at_pos) {
                // Has user:pass@... format
                s.erase(cred_start, at_pos - cred_start + 1);
                at_pos = std::string::npos; // re-evaluated later if needed
            }
        }
    }

    // Recalculate after potential erase
    at_pos = s.find('@');
    colon_pos = s.find("://");
    if (colon_pos == std::string::npos) return;
    auto host_start = colon_pos + 3;
    if (at_pos != std::string::npos && at_pos < host_start) {
        s.erase(host_start, at_pos - host_start + 1);
    }

    // Strip trailing slash in path
    auto path_start = s.find('/', colon_pos + 3);
    if (path_start != std::string::npos) {
        auto frag_pos = s.find('#', path_start);
        // Remove trailing slash before fragment
        auto end_check = frag_pos != std::string::npos ? frag_pos : s.size();
        if (end_check > path_start + 1 && s[end_check - 1] == '/')
            s.erase(end_check - 1, 1);
    }

    // GitHub-specific: lowercase
    if (s.find("github.com") != std::string::npos) {
        // Lowercase the scheme
        auto sc = s.find("://");
        if (sc != std::string::npos) {
            for (size_t i = 0; i < sc && i < s.size(); ++i)
                s[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(s[i])));
        }
        // Lowercase the path
        if (path_start != std::string::npos) {
            auto frag = s.find('#', path_start);
            auto end = (frag != std::string::npos) ? frag : s.size();
            for (size_t i = path_start; i < end; ++i)
                s[i] = static_cast<char>(std::tolower(static_cast<unsigned char>(s[i])));
        }
    }

    // Strip .git suffix from path
    auto qm = s.find('?');
    auto hash = s.find('#');
    auto end = std::min(qm, hash);
    if (end == std::string::npos) end = s.size();
    size_t path_end = end;
    auto last_slash = s.rfind('/', path_end);
    if (last_slash != std::string::npos && last_slash + 1 < path_end) {
        std::string_view filename(s.data() + last_slash + 1, path_end - last_slash - 1);
        // Check for ref suffix
        auto ref_at = filename.rfind('@');
        std::string_view base = (ref_at != std::string_view::npos) ? filename.substr(0, ref_at) : filename;
        if (base.size() > 4 && base.substr(base.size() - 4) == ".git" &&
            std::equal(base.end() - 4, base.end(), ".git",
                       [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); })) {
            // Remove .git but keep the ref
            size_t dotgit_pos = last_slash + 1 + base.size() - 4;
            s.erase(dotgit_pos, 4);
        }
    }
}

CanonicalUrl::CanonicalUrl(std::string_view url) : CanonicalUrl(std::string(url)) {}

// === RepositoryUrl ===

RepositoryUrl::RepositoryUrl(std::string url, std::optional<bool> lfs)
    : _url(std::move(url)), _lfs(lfs) {
    // Strip git+ prefix for repo identification
    if (_url.starts_with("git+"))
        _url = _url.substr(4);

    // Strip ref suffixes and fragments
    auto hash = _url.find('#');
    auto query = _url.find('?');
    auto end = std::min(hash, query);
    if (end == std::string::npos) end = _url.size();

    // Remove @ref suffix from path
    auto path_start = _url.find("://");
    if (path_start != std::string::npos) {
        path_start += 3;
        auto slash = _url.find('/', path_start);
        if (slash != std::string::npos) {
            auto ref_at = _url.rfind('@', end);
            if (ref_at != std::string::npos && ref_at > slash) {
                _url.erase(ref_at, end - ref_at);
                end = ref_at;
            }
        }
    }

    // Drop fragments and query
    auto cut = std::min(hash, query);
    if (cut != std::string::npos)
        _url.erase(cut);

    // Strip trailing slash
    if (!_url.empty() && _url.back() == '/')
        _url.pop_back();
}

} // namespace yv::cache_key
