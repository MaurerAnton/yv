#include "yv/trampoline.hpp"
namespace yv::trampoline {
std::string generate_python_launcher(const std::string& path){return "#!/bin/sh\nexec "+path+" \"$@\"\n";}
}