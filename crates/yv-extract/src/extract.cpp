#include "yv/extract.hpp"
#include <cstdlib>
#include <sstream>
namespace yv::extract {
ArchiveFormat detect(const std::string& path) {
    if (path.ends_with(".zip")) return ArchiveFormat::Zip;
    if (path.ends_with(".tar.gz")||path.ends_with(".tgz")) return ArchiveFormat::TarGz;
    if (path.ends_with(".tar.bz2")) return ArchiveFormat::TarBz2;
    if (path.ends_with(".tar.xz")) return ArchiveFormat::TarXz;
    if (path.ends_with(".tar.zst")) return ArchiveFormat::TarZst;
    return ArchiveFormat::Tar;
}
bool extract(const std::string& archive, const std::string& dest, ArchiveFormat fmt) {
    std::filesystem::create_directories(dest);
    std::string cmd;
    switch(fmt){
        case ArchiveFormat::Zip: cmd="unzip -q -o "+archive+" -d "+dest; break;
        case ArchiveFormat::TarGz: cmd="tar -xzf "+archive+" -C "+dest; break;
        case ArchiveFormat::TarBz2: cmd="tar -xjf "+archive+" -C "+dest; break;
        case ArchiveFormat::TarXz: cmd="tar -xJf "+archive+" -C "+dest; break;
        case ArchiveFormat::TarZst: cmd="tar --zstd -xf "+archive+" -C "+dest; break;
        default: cmd="tar -xf "+archive+" -C "+dest; break;
    }
    cmd+=" 2>/dev/null";
    return std::system(cmd.c_str())==0;
}
bool extract_archive(const std::string& archive, const std::string& dest) {
    return extract(archive, dest, detect(archive));
}
std::vector<std::string> list_contents(const std::string& archive) {
    std::vector<std::string> result;
    std::string cmd = detect(archive)==ArchiveFormat::Zip ?
        "unzip -l "+archive+" 2>/dev/null" : "tar -tf "+archive+" 2>/dev/null";
    FILE* p=popen(cmd.c_str(),"r"); if(!p) return result;
    char b[1024]; while(fgets(b,sizeof(b),p)){std::string s(b); while(!s.empty()&&(s.back()=='\n'||s.back()=='\r'))s.pop_back(); if(!s.empty())result.push_back(s);}
    pclose(p); return result;
}}