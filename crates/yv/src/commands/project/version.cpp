#include "yv/version.h"
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>
#include <fstream>
namespace yv {
int cmd_project_version(const std::vector<std::string>& args) {
    std::string dir=".",bump; bool json=false;
    for(size_t i=0;i<args.size();++i){
        if(args[i]=="--json")json=true;
        else if(args[i]=="--directory"&&i+1<args.size())dir=args[++i];
        else if(args[i]=="major"||args[i]=="minor"||args[i]=="patch")bump=args[i];
        else if(!args[i].starts_with("-"))bump=args[i];
    }
    auto pp=std::filesystem::path(dir)/"pyproject.toml";
    if(!std::filesystem::exists(pp)){std::cerr<<"No pyproject.toml found\n";return 1;}
    std::ifstream in(pp);std::string c((std::istreambuf_iterator<char>(in)),std::istreambuf_iterator<char>());
    auto vp=c.find("version =");std::string ver;
    if(vp!=std::string::npos){auto s=c.find('"',vp);auto e=c.find('"',s+1);ver=c.substr(s+1,e-s-1);}
    if(bump.empty()){
        if(json)std::cout<<"{\"version\":\""<<ver<<"\"}\n";else std::cout<<ver<<"\n";
        return 0;
    }
    // Parse and bump
    int major=0,minor=0,patch=0;
    sscanf(ver.c_str(),"%d.%d.%d",&major,&minor,&patch);
    if(bump=="major"){++major;minor=patch=0;}else if(bump=="minor"){++minor;patch=0;}else if(bump=="patch")++patch;
    char nv[64];snprintf(nv,sizeof(nv),"%d.%d.%d",major,minor,patch);
    std::cout<<ver<<" -> "<<nv<<"\n";
    // Update pyproject.toml
    auto ns=c.find('"',vp);auto ne=c.find('"',ns+1);
    std::string updated=c.substr(0,ns+1)+nv+c.substr(ne);
    std::ofstream out(pp);out<<updated;std::cout<<"Updated pyproject.toml\n";return 0;
}}