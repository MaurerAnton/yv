#include "yv/build.hpp"
#include <cstdlib>
namespace yv::build {
BuildResult build_package(const std::filesystem::path& src, const std::filesystem::path& out){
    std::filesystem::create_directories(out);
    std::string cmd="cd "+src.string()+" && python3 -m build --outdir "+out.string()+" 2>&1";
    int r=std::system(cmd.c_str());
    BuildResult res; res.success=(r==0);
    if(!res.success){res.error="Build failed with exit code "+std::to_string(r); return res;}
    for(auto& e:std::filesystem::directory_iterator(out)){
        auto n=e.path().filename().string();
        if(n.ends_with(".whl"))res.wheel_path=e.path().string();
        if(n.ends_with(".tar.gz"))res.sdist_path=e.path().string();
    }
    return res;
}
BuildResult build_wheel(const std::filesystem::path& src, const std::filesystem::path& out){
    std::string cmd="cd "+src.string()+" && python3 -m build --wheel --outdir "+out.string()+" 2>&1";
    int r=std::system(cmd.c_str()); BuildResult res; res.success=(r==0);
    if(res.success){for(auto& e:std::filesystem::directory_iterator(out)){if(e.path().filename().string().ends_with(".whl")){res.wheel_path=e.path().string();break;}}}
    return res;
}
BuildResult build_sdist(const std::filesystem::path& src, const std::filesystem::path& out){
    std::string cmd="cd "+src.string()+" && python3 -m build --sdist --outdir "+out.string()+" 2>&1";
    int r=std::system(cmd.c_str()); BuildResult res; res.success=(r==0);
    if(res.success){for(auto& e:std::filesystem::directory_iterator(out)){if(e.path().filename().string().ends_with(".tar.gz")){res.sdist_path=e.path().string();break;}}}
    return res;
}}