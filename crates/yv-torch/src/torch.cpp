#include "yv/torch.hpp"
#include <cstdlib>
namespace yv::torch {
std::optional<std::string> detect_cuda_version(){
    FILE*p=popen("nvcc --version 2>/dev/null|grep release|sed 's/.*release //'|sed 's/,.*//'","r");if(!p)return std::nullopt;
    char b[32]={};fgets(b,sizeof(b),p);pclose(p);std::string s(b);while(!s.empty()&&(s.back()=='\n'||s.back()=='\r'))s.pop_back();return s.empty()?std::nullopt:std::optional(s);
}
std::optional<std::string> torch_index_url(){auto c=detect_cuda_version();if(c)return"https://download.pytorch.org/whl/cu"+*c;return std::nullopt;}
}