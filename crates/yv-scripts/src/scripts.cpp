#include "yv/scripts.hpp"
#include <fstream>
#include <sstream>
#include <algorithm>

namespace yv::scripts {

std::optional<Pep723Metadata> Pep723Script::parse(const std::string& content) {
    Pep723Metadata meta;
    meta.script_content = content;

    std::istringstream iss(content);
    std::string line;
    bool in_meta = false;

    while (std::getline(iss, line)) {
        if (line.find("# /// script") != std::string::npos) {
            in_meta = true;
            meta.is_pep723 = true;
            continue;
        }
        if (in_meta && line.find("# ///") != std::string::npos) break;
        if (!in_meta) continue;

        // Parse requires-python
        auto rp = line.find("requires-python");
        if (rp != std::string::npos) {
            auto eq = line.find('=', rp);
            if (eq != std::string::npos) {
                auto val = line.substr(eq + 1);
                while (!val.empty() && (val.front() == '"' || val.front() == '\'' || val.front() == ' '))
                    val.erase(0, 1);
                while (!val.empty() && (val.back() == '"' || val.back() == '\'' || val.back() == ' '))
                    val.pop_back();
                meta.python_version = val;
            }
        }

        // Parse dependencies
        auto dep = line.find("dependencies");
        if (dep != std::string::npos) {
            auto bracket = line.find('[', dep);
            auto close = line.find(']', bracket);
            if (bracket != std::string::npos && close != std::string::npos) {
                auto deps = line.substr(bracket + 1, close - bracket - 1);
                std::istringstream dss(deps);
                std::string d;
                while (std::getline(dss, d, ',')) {
                    while (!d.empty() && (d.front() == '"' || d.front() == '\'' || d.front() == ' '))
                        d.erase(0, 1);
                    while (!d.empty() && (d.back() == '"' || d.back() == '\'' || d.back() == ' '))
                        d.pop_back();
                    if (!d.empty()) meta.dependencies.push_back(d);
                }
            }
        }
    }
    return meta.is_pep723 ? std::optional(meta) : std::nullopt;
}

std::optional<Pep723Metadata> Pep723Script::parse_file(const std::filesystem::path& path) {
    std::ifstream in(path);
    if (!in.is_open()) return std::nullopt;
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return parse(content);
}

bool Pep723Script::is_pep723(const std::string& content) {
    return content.find("# /// script") != std::string::npos &&
           content.find("# ///") != std::string::npos;
}

} // namespace yv::scripts
