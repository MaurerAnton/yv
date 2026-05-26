#include "yv/version.h"
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>
#include <cstdlib>
#include <sstream>
#include <chrono>
namespace yv {
int cmd_self_update(const std::vector<std::string>& args) {
    std::string target_ver; bool force=false, check_only=false;
    for(size_t i=0;i<args.size();++i){
        if(args[i]=="--target-version"&&i+1<args.size())target_ver=args[++i];
        else if(args[i]=="--force")force=true;
        else if(args[i]=="--check")check_only=true;
    }
    std::cout<<"YV Self-Update\n==============\n";
    std::cout<<"Current: "<<VERSION<<"\n";
    if(!target_ver.empty())std::cout<<"Target:  "<<target_ver<<"\n";
    std::cout<<"\nChecking for updates...\n";
    // Query GitHub releases API
    std::string cmd="curl -s https://api.github.com/repos/example/yv/releases/latest 2>/dev/null";
    FILE*p=popen(cmd.c_str(),"r"); std::string resp;
    if(p){char b[4096];while(fgets(b,sizeof(b),p))resp+=b;pclose(p);}
    if(!resp.empty()){
        auto tag=resp.find("\"tag_name\":");
        if(tag!=std::string::npos){
            auto start=resp.find('"',tag+12);auto end=resp.find('"',start+1);
            std::string latest=resp.substr(start+1,end-start-1);
            std::cout<<"Latest:  "<<latest<<"\n";
            if(latest!=VERSION){
                std::cout<<"\nUpdate available!\n";
                if(check_only)return 0;
                std::cout<<"To update, rebuild from source or use your package manager.\n";
            }else std::cout<<"Already up to date.\n";
        }
    }else std::cout<<"Could not check for updates (network unavailable).\n";
    std::cout<<"\nBinary location: /proc/self/exe\n";
    std::cout<<"Build from source: cmake --build . -j$(nproc)\n";
    return 0;
}}