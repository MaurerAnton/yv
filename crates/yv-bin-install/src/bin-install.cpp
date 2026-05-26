#include "yv/bin-install.hpp"
#include <cstdlib>
#include <fstream>
namespace yv::bin_install {
std::filesystem::path bin_dir(const std::string& venv_path){return std::filesystem::path(venv_path)/"bin";}
bool install_bin(const std::string& package, const std::string& venv_path){
    auto bd=bin_dir(venv_path); std::filesystem::create_directories(bd);
    std::string cmd="python3 -m pip install --quiet --target "+venv_path+"/lib/python3/site-packages "+package+" 2>&1";
    int r=std::system(cmd.c_str());
    if(r==0){auto scripts=bd/package; if(std::filesystem::exists(scripts)){std::filesystem::permissions(scripts,std::filesystem::perms::owner_exec|std::filesystem::perms::group_exec|std::filesystem::perms::others_exec,std::filesystem::perm_options::add);}}
    return r==0;
}
bool uninstall_bin(const std::string& package, const std::string& venv_path){
    auto bd=bin_dir(venv_path); auto s=bd/package;
    std::error_code ec; if(std::filesystem::exists(s))std::filesystem::remove(s,ec);
    std::string cmd="python3 -m pip uninstall -y --target "+venv_path+"/lib/python3/site-packages "+package+" 2>&1"; std::system(cmd.c_str()); return !ec;
}
std::vector<std::string> list_bins(const std::string& venv_path){
    std::vector<std::string> result; auto bd=bin_dir(venv_path);
    if(!std::filesystem::exists(bd))return result;
    for(auto& e:std::filesystem::directory_iterator(bd)){if(e.is_regular_file()||e.is_symlink())result.push_back(e.path().filename().string());}
    return result;
}}