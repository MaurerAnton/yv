#include "yv/audit.hpp"
#include <cstdlib>
#include <sstream>
namespace yv::audit {
std::vector<Vulnerability> check(const std::string& f){
    std::vector<Vulnerability> r; std::string c="python3 -m pip_audit -r "+f+" --format json 2>&1";
    FILE*p=popen(c.c_str(),"r");if(!p)return r;char b[4096];std::string o;while(fgets(b,sizeof(b),p))o+=b;pclose(p);
    if(o.find("\"vulnerabilities\"")!=std::string::npos){Vulnerability v;v.description=o;r.push_back(v);}return r;
}
std::vector<Vulnerability> check_package(const std::string& n,const std::string& v){
    std::vector<Vulnerability> r;std::string c="python3 -m pip_audit --requirement <(echo "+n+"=="+v+") 2>&1";
    return r;
}}