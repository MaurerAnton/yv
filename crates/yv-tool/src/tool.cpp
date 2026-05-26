#include "yv/tool.hpp"
#include "yv/virtualenv.hpp"
#include <filesystem>
namespace yv::tool {
std::filesystem::path tools_dir(){const char*h=std::getenv("HOME");return h?std::filesystem::path(h)/".local/share/yv/tools":std::filesystem::path("/tmp/yv-tools");}
std::vector<ToolEntry> list_installed(){
    std::vector<ToolEntry> r; auto d=tools_dir(); if(!std::filesystem::exists(d))return r;
    for(auto&e:std::filesystem::directory_iterator(d)){if(e.is_directory()){ToolEntry t;t.name=e.path().filename().string();t.install_path=e.path().string();r.push_back(t);}}return r;
}
bool install(const std::string& p){
    auto d=tools_dir()/p; std::filesystem::create_directories(d);
    yv::virtualenv::VenvOptions opts;
    opts.path=d.string();opts.with_pip=true;
    return yv::virtualenv::create_venv(opts)==0;
}
bool uninstall(const std::string& p){auto d=tools_dir()/p;if(!std::filesystem::exists(d))return false;std::error_code ec;std::filesystem::remove_all(d,ec);return !ec;}
}
