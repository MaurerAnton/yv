#include "yv/version.h"
#include <iostream>
#include <string>
#include <vector>
#include <cstdlib>

namespace yv {

int cmd_project_audit(const std::vector<std::string>& args) {
    bool fix = false, json_output = false;
    std::string directory = ".";

    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--fix") fix = true;
        else if (args[i] == "--json") json_output = true;
        else if (args[i] == "--directory" && i+1 < args.size()) directory = args[++i];
    }

    std::cout << "Auditing dependencies for known vulnerabilities...\n";

    std::string cmd = "python3 -m pip_audit";
    if (fix) cmd += " --fix";
    if (json_output) cmd += " --format json";
    cmd += " 2>&1";

    FILE* pipe = popen(cmd.c_str(), "r");
    if (!pipe) {
        cmd = "python3 -m safety check --json 2>&1";
        pipe = popen(cmd.c_str(), "r");
    }

    if (pipe) {
        char buf[4096];
        std::string output;
        while (fgets(buf, sizeof(buf), pipe)) output += buf;
        int ret = pclose(pipe);
        if (output.empty()) std::cout << "No vulnerabilities found.\n";
        else std::cout << output;
        if (ret != 0 && output.empty())
            std::cout << "Note: pip-audit not installed. Install with: pip install pip-audit\n";
    }
    return 0;
}

} // namespace yv
