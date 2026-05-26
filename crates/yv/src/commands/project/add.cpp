#include "../pip/pip_impl.hpp"
#include "yv/client.hpp"
#include "yv/install_wheel.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>

namespace yv {

int cmd_project_add(const std::vector<std::string>& args) {
    std::vector<std::string> pkgs; bool dev=false;
    for(size_t i=0;i<args.size();++i){
        if(args[i]=="--dev"||args[i]=="-d")dev=true;
        else if(!args[i].starts_with("-"))pkgs.push_back(args[i]);
    }
    if(pkgs.empty()){std::cerr<<"Error: no packages\n";return 1;}

    std::cout<<"Adding:\n";
    for(auto&p:pkgs)std::cout<<"  - "<<p<<(dev?" (dev)":"")<<"\n";

    // Resolve via PyPI HTTP
    yv::client::PypiClient pypi;
    std::cout<<"\nResolving...\n";
    for(auto&p:pkgs){
        auto versions=pypi.fetch_package_versions(p);
        std::string ver=versions.empty()?"unknown":versions[0];
        std::cout<<"  "<<p<<" -> "<<ver<<"\n";
    }

    // Install via real pip install pipeline
    std::cout<<"\nInstalling...\n";
    for(auto&p:pkgs){
        auto versions=pypi.fetch_package_versions(p);
        if(versions.empty()){std::cerr<<"  "<<p<<" not found\n";continue;}
        auto best=pypi.find_best_wheel(p,versions[0]);
        if(!best)continue;
        std::string cache="/tmp/yv-cache";
        std::filesystem::create_directories(cache);
        auto wheel=pypi.download_dist(*best,cache);
        if(wheel){
            yv::install::WheelInstaller inst;
            auto sp=pip_impl::find_site_packages();
            inst.install(*wheel,sp,true,true);
            std::cout<<"  "<<p<<" installed\n";
        }
    }

    std::cout<<"\nAdded "<<pkgs.size()<<" package(s).\n";
    return 0;
}

} // namespace yv
