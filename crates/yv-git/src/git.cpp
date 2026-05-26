#include "yv/git.hpp"
#include <cstdlib>
namespace yv::git {
bool clone(const GitUrl& u,const std::filesystem::path& d){std::string c="git clone --depth 1 "+u.repository+" "+d.string()+" 2>&1";return std::system(c.c_str())==0;}
bool fetch(const std::filesystem::path& r){return std::system(("cd "+r.string()+" && git fetch --depth 1 2>&1").c_str())==0;}
std::optional<std::string> current_revision(const std::filesystem::path& r){
    FILE*p=popen(("cd "+r.string()+" && git rev-parse HEAD 2>/dev/null").c_str(),"r");if(!p)return std::nullopt;
    char b[64]={};fgets(b,sizeof(b),p);pclose(p);std::string s(b);while(!s.empty()&&(s.back()=='\n'||s.back()=='\r'))s.pop_back();return s.empty()?std::nullopt:std::optional(s);
}}