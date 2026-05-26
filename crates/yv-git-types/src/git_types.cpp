#include "yv/git_types.hpp"
namespace yv::git {
GitUrl parse_git_url(std::string_view url) { GitUrl g; std::string s(url);
    auto at=s.rfind('@'); if(at!=std::string::npos){g.reference=s.substr(at+1);s=s.substr(0,at);}
    if(s.starts_with("git+"))s=s.substr(4); g.repository=s; return g;
}
std::string to_string(const GitUrl& u){std::string r="git+"+u.repository;if(u.reference)r+="@"+*u.reference;return r;}
}