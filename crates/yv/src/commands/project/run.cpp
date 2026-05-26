#include "../pip/pip_impl.hpp"
#include "yv/virtualenv.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>

namespace yv {
namespace {

std::optional<std::filesystem::path> find_project_root() {
    namespace fs=std::filesystem;
    auto current=fs::current_path();
    while(true){
        if(fs::exists(current/"pyproject.toml"))return current;
        auto parent=current.parent_path();
        if(parent==current)break;
        current=parent;
    }
    return std::nullopt;
}

} // anonymous namespace

int cmd_project_run(const std::vector<std::string>& args) {
    std::vector<std::string> command;
    std::string dir=".";
    for(size_t i=0;i<args.size();++i){
        if(args[i]=="--no-sync"){}else if(args[i]=="--directory"&&i+1<args.size())dir=args[++i];
        else if(!args[i].starts_with("-"))command.push_back(args[i]);
    }

    if(command.empty()){std::cerr<<"Error: no command specified\n";return 1;}

    namespace fs=std::filesystem;
    auto proj=find_project_root().value_or(fs::absolute(dir));
    auto venv=proj/".venv";

    // Create venv if missing
    if(!fs::exists(venv/"bin"/"python3")&&!fs::exists(venv/"bin"/"python")){
        yv::virtualenv::VenvOptions opts;
        opts.path=venv.string();opts.with_pip=true;
        yv::virtualenv::create_venv(opts);
    }

    std::string python=(venv/"bin"/"python3").string();
    if(!fs::exists(python))python=(venv/"bin"/"python").string();
    if(!fs::exists(python)){std::cerr<<"Error: no Python in venv\n";return 1;}

    // Run the command
    auto script=venv/"bin"/command[0];
    std::string cmd;
    if(fs::exists(script)){
        cmd=script.string();
        for(size_t i=1;i<command.size();++i)cmd+=" "+command[i];
    }else{
        cmd=python+" -m "+command[0];
        for(size_t i=1;i<command.size();++i)cmd+=" "+command[i];
    }
    std::cout<<"Running: "<<cmd<<"\n";
    return std::system(cmd.c_str());
}

} // namespace yv
