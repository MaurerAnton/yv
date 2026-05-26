#include "yv/trampoline_builder.hpp"
#include <fstream>
namespace yv::trampoline_builder {
bool build_launcher(const std::filesystem::path& o,const std::string& p){
    std::ofstream f(o);if(!f)return false;f<<"#!/bin/sh\nexec "<<p<<" \"$@\"\n";std::filesystem::permissions(o,std::filesystem::perms::owner_exec|std::filesystem::perms::group_exec|std::filesystem::perms::others_exec,std::filesystem::perm_options::add);return true;
}}