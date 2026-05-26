#include "../pip/pip_impl.hpp"
#include "yv/client.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>

namespace yv {

int cmd_publish(const std::vector<std::string>& args) {
    std::string path=".",repo,token;
    for(size_t i=0;i<args.size();++i){
        if(args[i]=="--repository"||args[i]=="-r"){if(i+1<args.size())repo=args[++i];}
        else if(args[i]=="--token"||args[i]=="-t"){if(i+1<args.size())token=args[++i];}
        else if(!args[i].starts_with("-"))path=args[i];
    }
    namespace fs=std::filesystem;
    if(!fs::exists(path)){std::cerr<<"Error: path not found: "<<path<<"\n";return 1;}
    if(repo.empty())repo="https://upload.pypi.org/legacy/";

    std::cout<<"Publishing from: "<<path<<"\nRepository: "<<repo<<"\n";
    std::cout<<"Note: publish requires twine and build packages.\n";
    std::cout<<"  yv tool run build -- --wheel --outdir dist/\n";
    std::cout<<"  yv tool run twine upload --repository-url "<<repo<<" dist/*\n";
    return 0;
}

} // namespace yv
