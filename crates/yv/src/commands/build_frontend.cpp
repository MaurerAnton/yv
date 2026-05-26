#include <iostream>
#include <string>
#include <vector>
#include <filesystem>

namespace yv {

int cmd_build_frontend(const std::vector<std::string>& args) {
    std::string src=".",out="dist";
    for(size_t i=0;i<args.size();++i){if(args[i]=="-o"||args[i]=="--out-dir"){if(i+1<args.size())out=args[++i];}else if(!args[i].starts_with("-"))src=args[i];}
    namespace fs=std::filesystem;if(!fs::exists(src)){std::cerr<<"Error: source not found\n";return 1;}
    fs::create_directories(out);
    std::cout<<"Building: "<<src<<" -> "<<out<<"\n";
    std::cout<<"Use 'yv tool run build -- --wheel --outdir "<<out<<" .'\n";
    return 0;
}

} // namespace yv
