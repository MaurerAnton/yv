#include "yv/globfilter.hpp"
#include <regex>
#include <algorithm>
namespace yv::globfilter {
bool is_glob(std::string_view s){return s.find('*')!=std::string_view::npos||s.find('?')!=std::string_view::npos||s.find('[')!=std::string_view::npos;}
bool matches(std::string_view pattern, std::string_view text){
    if(!is_glob(pattern)) return pattern==text;
    std::string re; re+='^';
    for(size_t i=0;i<pattern.size();++i){
        char c=pattern[i];
        if(c=='*')re+=".*";
        else if(c=='?')re+='.';
        else if(c=='.'||c=='+'||c=='('||c==')'||c=='{'||c=='}'||c=='^'||c=='$'||c=='|'||c=='\\'){re+='\\';re+=c;}
        else re+=c;
    }
    re+='$';
    return std::regex_match(std::string(text),std::regex(re));
}
std::vector<std::string> filter(const std::vector<std::string>& patterns, const std::vector<std::string>& texts){
    std::vector<std::string> r;
    for(auto& t:texts){
        bool ok=false;
        for(auto& p:patterns)if(matches(p,t)){ok=true;break;}
        if(ok)r.push_back(t);
    }
    return r;
}}