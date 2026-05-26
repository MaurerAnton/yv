#include "yv/settings.hpp"

namespace yv::settings {

ConfigSettings ConfigSettings::defaults() {
    ConfigSettings s;
    s.index_url.push_back("https://pypi.org/simple/");
    s.concurrency = Concurrency{50, 4, 8};
    s.link_mode = LinkMode::Symlink;
    s.preview = PreviewMode::Disabled;
    return s;
}

} // namespace yv::settings
