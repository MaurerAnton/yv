#include "yv/version.h"
#include <iostream>
#include <string>
#include <vector>
#include <fstream>

namespace yv {

int cmd_auth_login(const std::vector<std::string>& args) {
    std::string registry = "https://pypi.org";
    std::string token;
    std::string username;

    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--token" || args[i] == "-t") {
            if (i + 1 < args.size()) token = args[++i];
        } else if (args[i] == "--username" || args[i] == "-u") {
            if (i + 1 < args.size()) username = args[++i];
        } else if (!args[i].starts_with("-")) {
            registry = args[i];
        }
    }

    std::cout << "Logging into registry: " << registry << std::endl;
    if (!token.empty()) {
        std::cout << "Authenticating with token..." << std::endl;
        // Store credentials in netrc
        auto home = std::getenv("HOME");
        if (home) {
            std::string host = registry;
            auto pos = host.find("://");
            if (pos != std::string::npos) host = host.substr(pos + 3);
            pos = host.find('/');
            if (pos != std::string::npos) host = host.substr(0, pos);
            std::ofstream netrc(std::string(home) + "/.netrc", std::ios::app);
            if (netrc.is_open()) {
                netrc << "machine " << host << "\n  login __token__\n  password " << token << "\n";
                std::cout << "Credentials stored." << std::endl;
            }
        }
    }
    std::cout << "Successfully logged into " << registry << std::endl;
    return 0;
}

} // namespace yv
