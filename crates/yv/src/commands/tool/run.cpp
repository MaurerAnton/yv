#include "../pip/pip_impl.hpp"
#include "yv/client.hpp"
#include "yv/virtualenv.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>
#include <algorithm>

namespace yv {
namespace {

std::string tool_cache_dir() {
    const char* h = std::getenv("HOME");
    return h ? std::string(h) + "/.cache/yv/tools" : "/tmp/yv-tools";
}

} // anonymous namespace

int cmd_tool_run(const std::vector<std::string>& args) {
    std::string from_package, version;
    std::vector<std::string> with_pkgs, command;

    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--from" && i+1 < args.size()) from_package = args[++i];
        else if (args[i] == "--with" && i+1 < args.size()) with_pkgs.push_back(args[++i]);
        else if (args[i] == "--version" && i+1 < args.size()) version = args[++i];
        else if (!args[i].starts_with("-")) command.push_back(args[i]);
    }

    if (command.empty()) {
        std::cerr << "Error: no command specified\n";
        return 1;
    }

    std::string pkg = from_package.empty() ? command[0] : from_package;

    // Resolve version if not specified
    if (version.empty()) {
        yv::client::PypiClient pypi;
        auto versions = pypi.fetch_package_versions(pkg);
        version = versions.empty() ? "latest" : versions[0];
    }

    std::cout << "Tool: " << pkg << " (version: " << version << ")\n";

    auto venv = tool_cache_dir() + "/" + pkg + "-" + version;
    namespace fs = std::filesystem;

    // Create venv if missing using real C++ virtualenv
    if (!fs::exists(venv + "/bin/python3") && !fs::exists(venv + "/bin/python")) {
        std::cout << "Creating tool environment...\n";
        yv::virtualenv::VenvOptions opts;
        opts.path = venv;
        opts.with_pip = true;
        if (yv::virtualenv::create_venv(opts) != 0) {
            std::cerr << "Error: could not create tool environment\n";
            return 1;
        }
    }

    // Find Python in venv
    std::string python = venv + "/bin/python3";
    if (!fs::exists(python)) python = venv + "/bin/python";

    // Run the command
    auto script = fs::path(venv) / "bin" / command[0];
    std::string cmd;
    if (fs::exists(script)) {
        cmd = script.string();
        for (size_t i = 1; i < command.size(); ++i) cmd += " " + command[i];
    } else {
        cmd = python + " -m " + command[0];
        for (size_t i = 1; i < command.size(); ++i) cmd += " " + command[i];
    }

    std::cout << "Running: " << cmd << "\n";
    return std::system(cmd.c_str());
}

} // namespace yv
