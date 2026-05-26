#include "yv/version.h"
#include "yv/python.hpp"
#include "yv/client.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>
#include <fstream>
#include <chrono>

namespace yv {

int cmd_diagnostics(const std::vector<std::string>&) {
    std::cout<<"=== YV Diagnostics ===\n\n";
    std::cout<<"[YV]\n  Version: "<<VERSION<<"\n";
#ifdef NDEBUG
    std::cout<<"  Build: Release\n";
#else
    std::cout<<"  Build: Debug\n";
#endif
    std::cout<<"  C++ Standard: "<<__cplusplus<<"\n";
#ifdef __clang__
    std::cout<<"  Compiler: Clang "<<__clang_major__<<"."<<__clang_minor__<<"\n";
#elif defined(__GNUC__)
    std::cout<<"  Compiler: GCC "<<__GNUC__<<"."<<__GNUC_MINOR__<<"."<<__GNUC_PATCHLEVEL__<<"\n";
#endif

    std::cout<<"\n[OS]\n";
#ifdef __linux__
    std::cout<<"  Platform: Linux\n";
    {std::ifstream f("/etc/os-release");std::string l;while(std::getline(f,l))if(l.starts_with("PRETTY_NAME=")){auto v=l.substr(13);if(!v.empty()&&v.front()=='"')v=v.substr(1,v.size()-2);std::cout<<"  Distro: "<<v<<"\n";}}
#endif
    std::cout<<"  Arch: ";
#if defined(__x86_64__)
    std::cout<<"x86_64\n";
#elif defined(__aarch64__)
    std::cout<<"ARM64\n";
#endif

    // Python detection via real API
    std::cout<<"\n[Python]\n";
    auto sys = yv::python::InterpreterInfo::from_system();
    if (sys) {
        std::cout<<"  Version: "<<sys->version.to_string()<<"\n";
        std::cout<<"  Path: "<<sys->path<<"\n";
        std::cout<<"  Implementation: "<<sys->implementation<<"\n";
        std::cout<<"  Prefix: "<<sys->prefix<<"\n";
    } else {
        std::cout<<"  Not found\n";
    }

    // Venv detection
    const char* venv = std::getenv("VIRTUAL_ENV");
    if (venv) {
        std::cout<<"\n[Virtualenv]\n";
        std::cout<<"  VIRTUAL_ENV="<<venv<<"\n";
        auto venv_info = yv::python::InterpreterInfo::from_virtualenv(venv);
        if (venv_info) std::cout<<"  Python: "<<venv_info->version.to_string()<<"\n";
    }

    // Network via real Connectivity check
    std::cout<<"\n[Network]\n";
    bool online = yv::client::Connectivity::check_pypi(std::chrono::seconds(3));
    std::cout<<"  PyPI: "<<(online?"reachable":"unreachable")<<"\n";

    // Cache
    std::cout<<"\n[Cache]\n";
    auto*xdg=std::getenv("XDG_CACHE_HOME");auto*home=std::getenv("HOME");
    std::string cdir=xdg?std::string(xdg)+"/yv":home?std::string(home)+"/.cache/yv":"/tmp/yv-cache";
    std::cout<<"  Cache dir: "<<cdir<<"\n";
    namespace fs=std::filesystem;
    if(fs::exists(cdir)){uintmax_t sz=0;for(auto&e:fs::recursive_directory_iterator(cdir))if(e.is_regular_file())sz+=e.file_size();std::cout<<"  Cache size: "<<sz/1024/1024<<" MB\n";}

    return 0;
}

} // namespace yv
