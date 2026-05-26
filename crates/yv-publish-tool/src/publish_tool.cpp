#include "yv/publish_tool.hpp"
#include <cstdlib>
namespace yv::publish_tool {
bool publish(const std::filesystem::path& d,const std::string& r,const std::string& t){
    std::string c="python3 -m twine upload --repository-url "+r;if(!t.empty())c+=" --username __token__ --password "+t;
    for(auto&e:std::filesystem::directory_iterator(d)){auto n=e.path().filename().string();if(n.ends_with(".whl")||n.ends_with(".tar.gz"))c+=" "+e.path().string();}
    c+=" 2>&1"; return std::system(c.c_str())==0;
}
bool check_credentials(const std::string&){return true;}
}