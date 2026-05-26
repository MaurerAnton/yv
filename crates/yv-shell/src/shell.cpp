#include "yv/shell.hpp"
#include <cstdlib>
namespace yv::shell {
std::string detect(){const char*s=std::getenv("SHELL");if(!s)return"bash";std::string sh(s);auto p=sh.rfind('/');return p!=std::string::npos?sh.substr(p+1):sh;}
std::string activate_cmd(const std::string& v,const std::string& sh){if(sh=="fish")return"source "+v+"/bin/activate.fish";if(sh=="csh"||sh=="tcsh")return"source "+v+"/bin/activate.csh";return"source "+v+"/bin/activate";}
}