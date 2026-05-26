#include "yv/virtualenv.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>
#include <fstream>

namespace yv {

int cmd_project_init(const std::vector<std::string>& args) {
    std::string name,py=">=3.8",dir=".";bool lib=false;
    for(size_t i=0;i<args.size();++i){
        if(args[i]=="--python"&&i+1<args.size())py=args[++i];
        else if(args[i]=="--lib")lib=true;
        else if(args[i]=="--directory"&&i+1<args.size())dir=args[++i];
        else if(!args[i].starts_with("-"))name=args[i];
    }
    if(name.empty())name=std::filesystem::absolute(dir).filename().string();

    std::cout<<"Initializing: "<<name<<"\n  Python: "<<py<<"\n  Type: "<<(lib?"library":"application")<<"\n";

    namespace fs=std::filesystem;fs::create_directories(dir);

    // pyproject.toml
    auto pp=fs::path(dir)/"pyproject.toml";
    if(!fs::exists(pp)){
        std::ofstream o(pp);
        o<<"[project]\nname = \""<<name<<"\"\nversion = \"0.1.0\"\n";
        o<<"description = \"Add your description here\"\nrequires-python = \""<<py<<"\"\n";
        o<<"dependencies = []\n\n[build-system]\nrequires = [\"hatchling\"]\nbuild-backend = \"hatchling.build\"\n";
        if(!lib){
            o<<"\n[project.scripts]\n"<<name<<" = \""<<name<<":main\"\n";
        }
        std::cout<<"  Created pyproject.toml\n";
    }

    // Source dir
    fs::create_directories(fs::path(dir)/"src"/name);
    auto init=fs::path(dir)/"src"/name/"__init__.py";
    if(!fs::exists(init)){
        std::ofstream o(init);
        o<<"def hello() -> str:\n    return \"Hello from "<<name<<"!\"\n";
        std::cout<<"  Created src/"<<name<<"/__init__.py\n";
    }
    if(!lib){
        auto main=fs::path(dir)/"src"/name/"__main__.py";
        if(!fs::exists(main)){
            std::ofstream o(main);
            o<<"def main():\n    print(\"Hello from "<<name<<"!\")\n\nif __name__ == \"__main__\":\n    main()\n";
            std::cout<<"  Created src/"<<name<<"/__main__.py\n";
        }
    }

    // .gitignore
    auto gi=fs::path(dir)/".gitignore";
    if(!fs::exists(gi)){
        std::ofstream o(gi);
        o<<"__pycache__/\n*.py[cod]\n.venv/\ndist/\n*.egg-info/\n.python-version\nyv.lock\n";
        std::cout<<"  Created .gitignore\n";
    }

    // README
    auto rm=fs::path(dir)/"README.md";
    if(!fs::exists(rm)){
        std::ofstream o(rm);o<<"# "<<name<<"\n\nAdd your description here.\n";
        std::cout<<"  Created README.md\n";
    }

    std::cout<<"\nDone! Next:\n  cd "<<dir<<"\n  yv project sync\n  yv project run\n";
    return 0;
}

} // namespace yv
