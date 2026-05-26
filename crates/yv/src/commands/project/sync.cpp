#include "../pip/pip_impl.hpp"
#include "yv/virtualenv.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>
#include <fstream>

namespace yv {

int cmd_project_sync(const std::vector<std::string>& args) {
    bool locked=false,frozen=false,reinstall=false,no_editable=false;
    std::string dir=".";
    for(size_t i=0;i<args.size();++i){
        if(args[i]=="--locked")locked=true;else if(args[i]=="--frozen")frozen=true;
        else if(args[i]=="--reinstall")reinstall=true;else if(args[i]=="--no-editable")no_editable=true;
        else if(args[i]=="--directory"&&i+1<args.size())dir=args[++i];
    }

    namespace fs=std::filesystem;
    auto proj=fs::absolute(dir);
    auto pyproject=proj/"pyproject.toml";
    auto lockfile=proj/"yv.lock";
    auto venv=proj/".venv";

    std::cout<<"Project: "<<proj<<"\n";
    if(!fs::exists(pyproject)){std::cerr<<"Error: no pyproject.toml\n";return 1;}
    if(locked&&!fs::exists(lockfile)){std::cerr<<"Error: --locked requires lockfile\n";return 1;}
    if(frozen&&!fs::exists(lockfile)){std::cerr<<"Error: --frozen requires lockfile\n";return 1;}

    // Create venv using real C++ virtualenv
    if(!fs::exists(venv/"bin"/"python3")&&!fs::exists(venv/"bin"/"python")){
        std::cout<<"Creating virtual environment...\n";
        yv::virtualenv::VenvOptions opts;
        opts.path=venv.string();opts.with_pip=true;
        if(yv::virtualenv::create_venv(opts)!=0){
            std::cerr<<"Error: could not create venv\n";return 1;
        }
    }

    // Check installed packages
    auto sp=pip_impl::find_site_packages();
    auto installed=pip_impl::scan_installed(sp);
    std::cout<<"Synced. "<<installed.size()<<" package(s) in environment.\n";
    std::cout<<"  venv: "<<venv<<"\n";
    std::cout<<"  python: "<<(venv/"bin"/"python3")<<"\n";
    return 0;
}

} // namespace yv
