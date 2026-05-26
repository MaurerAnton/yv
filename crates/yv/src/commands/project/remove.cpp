#include "../pip/pip_impl.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>

namespace yv {

int cmd_project_remove(const std::vector<std::string>& args) {
    std::vector<std::string> pkgs; bool dry=false;
    for(auto&a:args){if(a=="--dev"||a=="-d"){}else if(a=="--dry-run")dry=true;else if(!a.starts_with("-"))pkgs.push_back(a);}
    if(pkgs.empty()){std::cerr<<"Error: no packages\n";return 1;}

    std::cout<<"Removing:\n";
    for(auto&p:pkgs)std::cout<<"  - "<<p<<"\n";
    if(dry){std::cout<<"Dry run - no changes made.\n";return 0;}

    auto sp=pip_impl::find_site_packages();
    auto pkginfo=pip_impl::scan_installed(sp);
    for(auto&name:pkgs){
        for(auto&p:pkginfo){
            if(p.name==name){
                std::error_code ec;
                std::filesystem::remove_all(p.dist_info_dir,ec);
                auto rec=std::filesystem::path(p.dist_info_dir)/"RECORD";
                if(std::filesystem::exists(rec)){
                    std::ifstream rf(rec);std::string line;
                    while(std::getline(rf,line)){
                        auto c=line.find(',');if(c!=std::string::npos){
                            auto f=line.substr(0,c);
                            if(f.find("..")==std::string::npos)
                                std::filesystem::remove(std::filesystem::path(sp)/f,ec);
                        }
                    }
                }
                std::cout<<"  Removed "<<name<<"\n";
            }
        }
    }
    return 0;
}

} // namespace yv
