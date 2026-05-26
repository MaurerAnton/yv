#pragma once
#include <string>
namespace yv::shell {
std::string detect(); std::string activate_cmd(const std::string& venv_path, const std::string& shell);
}