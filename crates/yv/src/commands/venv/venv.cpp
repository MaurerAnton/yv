#include "yv/virtualenv.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <filesystem>
#include <algorithm>

namespace yv {

int cmd_venv(const std::vector<std::string>& args) {
    yv::virtualenv::VenvOptions opts;
    opts.path = ".venv";

    for (size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--python" && i + 1 < args.size()) {
            opts.python = args[++i];
        } else if (args[i] == "--seed") {
            opts.with_setuptools = true;
        } else if (args[i] == "--without-pip") {
            opts.with_pip = false;
        } else if (args[i] == "--with-setuptools") {
            opts.with_setuptools = true;
        } else if (args[i] == "--prompt" && i + 1 < args.size()) {
            opts.prompt = args[++i];
        } else if (args[i] == "--system-site-packages") {
            opts.system_site_packages = true;
        } else if (args[i] == "--clear") {
            opts.clear = true;
        } else if (args[i] == "--relocatable") {
            // PEP 405 venvs are relocatable by default in our implementation
            // since we use relative paths in pyvenv.cfg when possible
            std::cout << "Note: YV virtual environments are relocatable by default.\n";
        } else if (args[i] == "--upgrade-deps") {
            opts.upgrade_deps = true;
        } else if (!args[i].starts_with("-")) {
            opts.path = args[i];
        }
    }

    std::cout << "Creating virtual environment: " << opts.path << std::endl;
    if (!opts.python.empty()) std::cout << "  Python: " << opts.python << std::endl;
    if (opts.system_site_packages) std::cout << "  System site-packages: enabled" << std::endl;
    if (opts.with_pip) std::cout << "  pip: enabled" << std::endl;
    if (opts.with_setuptools) std::cout << "  setuptools: enabled" << std::endl;

    int ret = yv::virtualenv::create_venv(opts);

    if (ret == 0) {
        namespace fs = std::filesystem;

        std::cout << "\nVirtual environment created successfully!\n";
        std::cout << "  Location: " << fs::absolute(opts.path) << "\n";
        std::cout << "  Activate: source " << opts.path.string() << "/bin/activate\n";

        // Show Python version
        auto ver = yv::virtualenv::venv_version(opts.path);
        if (ver) {
            std::cout << "  Version:  " << *ver << "\n";
        }

        // Show installed packages if pip was installed
        if (opts.with_pip) {
            auto py = yv::virtualenv::python_path(opts.path);
            if (py) {
                std::cout << "\nInstalled packages:\n";
                std::string list_cmd = "\"" + *py + "\" -m pip list --format columns 2>&1";
                auto p = popen(list_cmd.c_str(), "r");
                if (p) {
                    char buf[256];
                    while (fgets(buf, sizeof(buf), p)) {
                        std::cout << "  " << buf;
                    }
                    pclose(p);
                }
            }
        }
    }

    return ret;
}

} // namespace yv
