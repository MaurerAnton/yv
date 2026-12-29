#pragma once

// yv-virtualenv: шаблоны скриптов активации и патча _virtualenv.py (C++20 порт uv-virtualenv 0.14.0)
// Все шаблоны содержат плейсхолдеры вида {{ NAME }}, подставляемые в render_template().

#include <string_view>

namespace yv::virtualenv::templates {

extern const char* const ACTIVATE_TEMPLATE;
extern const char* const ACTIVATE_CSH_TEMPLATE;
extern const char* const ACTIVATE_FISH_TEMPLATE;
extern const char* const ACTIVATE_NU_TEMPLATE;
extern const char* const ACTIVATE_XSH_TEMPLATE;
extern const char* const ACTIVATE_PS1_TEMPLATE;
extern const char* const ACTIVATE_BAT_TEMPLATE;
extern const char* const DEACTIVATE_BAT_TEMPLATE;
extern const char* const PYDOC_BAT_TEMPLATE;
extern const char* const ACTIVATE_THIS_PY_TEMPLATE;
extern const char* const VIRTUALENV_PATCH;

} // namespace yv::virtualenv::templates
