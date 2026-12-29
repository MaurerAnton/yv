// Каноническая сериализация `uv.lock` v1 в TOML и атомарная работа с файлом.

#include "yv/lock/toml_codec.hpp"
#include "yv/fs.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace yv::lock {

namespace {

std::string quote_toml(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 2);
    out.push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '"':  out += "\\\""; break;
            case '\b': out += "\\b"; break;
            case '\t': out += "\\t"; break;
            case '\n': out += "\\n"; break;
            case '\f': out += "\\f"; break;
            case '\r': out += "\\r"; break;
            default:
                if (c < 0x20 || c == 0x7f) {
                    static constexpr char hex[] = "0123456789abcdef";
                    out += "\\u00";
                    out.push_back(hex[(c >> 4) & 0x0f]);
                    out.push_back(hex[c & 0x0f]);
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

std::string format_string_array(const std::vector<std::string>& items, std::string_view indent) {
    if (items.empty()) return "[]";
    std::ostringstream oss;
    oss << "[\n";
    for (const auto& s : items) {
        oss << indent << "    " << quote_toml(s) << ",\n";
    }
    oss << indent << "]";
    return oss.str();
}

std::string format_dep_inline(const Dependency& d, bool allow_specifier) {
    std::ostringstream oss;
    oss << "{ name = " << quote_toml(d.name);
    if (d.version.has_value() && !d.version->empty()) {
        oss << ", version = " << quote_toml(*d.version);
    }
    if (d.specifier.has_value() && !d.specifier->empty()) {
        oss << ", specifier = " << quote_toml(*d.specifier);
    }
    if (allow_specifier && d.source.has_value()) {
        switch (d.source->kind) {
            case Source::Kind::Editable:
                oss << ", editable = " << quote_toml(d.source->value);
                break;
            case Source::Kind::Directory:
                oss << ", directory = " << quote_toml(d.source->value);
                break;
            case Source::Kind::Git:
                oss << ", git = " << quote_toml(d.source->value);
                break;
            case Source::Kind::Url:
                oss << ", url = " << quote_toml(d.source->value);
                break;
            case Source::Kind::Path:
                oss << ", path = " << quote_toml(d.source->value);
                break;
            default:
                oss << ", source = { " << d.source->to_inline_body() << " }";
                break;
        }
    } else if (d.source.has_value()) {
        oss << ", source = { " << d.source->to_inline_body() << " }";
    }
    if (!d.extra.empty()) {
        oss << ", extra = [";
        for (std::size_t i = 0; i < d.extra.size(); ++i) {
            if (i > 0) oss << ", ";
            oss << quote_toml(d.extra[i]);
        }
        oss << "]";
    }
    if (d.marker.has_value() && !d.marker->empty()) {
        oss << ", marker = " << quote_toml(*d.marker);
    }
    oss << " }";
    return oss.str();
}

bool dep_less(const Dependency& a, const Dependency& b) {
    std::string na = yv::PackageName::normalize(a.name);
    std::string nb = yv::PackageName::normalize(b.name);
    if (na != nb) return na < nb;
    if (a.version != b.version) return a.version < b.version;
    if (a.extra != b.extra) return a.extra < b.extra;
    return a.marker < b.marker;
}

void write_dep_array(std::ostringstream& oss, const std::vector<Dependency>& deps,
                     std::string_view indent, bool allow_specifier) {
    if (deps.empty()) {
        oss << "[]\n";
        return;
    }
    oss << "[\n";
    for (const auto& d : deps) {
        oss << indent << "    " << format_dep_inline(d, allow_specifier) << ",\n";
    }
    oss << indent << "]\n";
}

std::string format_wheel_inline(const Wheel& w) {
    std::ostringstream oss;
    oss << "{ url = " << quote_toml(w.url);
    if (!w.hash.empty()) {
        oss << ", hash = " << quote_toml(w.hash);
    }
    if (w.size.has_value()) {
        oss << ", size = " << *w.size;
    }
    if (w.upload_time.has_value() && !w.upload_time->empty()) {
        oss << ", upload-time = " << quote_toml(*w.upload_time);
    }
    oss << " }";
    return oss.str();
}

std::string format_sdist_inline(const Sdist& s) {
    std::ostringstream oss;
    oss << "{ url = " << quote_toml(s.url);
    if (!s.hash.empty()) {
        oss << ", hash = " << quote_toml(s.hash);
    }
    if (s.size.has_value()) {
        oss << ", size = " << *s.size;
    }
    if (s.upload_time.has_value() && !s.upload_time->empty()) {
        oss << ", upload-time = " << quote_toml(*s.upload_time);
    }
    if (s.path.has_value() && !s.path->empty()) {
        oss << ", path = " << quote_toml(*s.path);
    }
    oss << " }";
    return oss.str();
}

} // namespace

std::string serialize_lock_toml(const Lock& lock) {
    std::ostringstream oss;
    oss << "version = " << lock.version << "\n";
    oss << "revision = " << lock.revision << "\n";
    if (lock.requires_python.has_value() && !lock.requires_python->empty()) {
        oss << "requires-python = " << quote_toml(*lock.requires_python) << "\n";
    }
    if (!lock.resolution_markers.empty()) {
        oss << "resolution-markers = " << format_string_array(lock.resolution_markers, "") << "\n";
    }
    if (!lock.supported_environments.empty()) {
        oss << "supported-environments = "
            << format_string_array(lock.supported_environments, "") << "\n";
    }
    if (!lock.required_environments.empty()) {
        oss << "required-environments = "
            << format_string_array(lock.required_environments, "") << "\n";
    }

    // Секция [options]
    const auto& opt = lock.options;
    if (opt.exclude_newer.has_value() || !opt.fork_strategy.empty() ||
        !opt.prerelease.empty() || !opt.resolution_mode.empty()) {
        oss << "\n[options]\n";
        if (opt.exclude_newer.has_value() && !opt.exclude_newer->empty()) {
            oss << "exclude-newer = " << quote_toml(*opt.exclude_newer) << "\n";
        }
        if (!opt.fork_strategy.empty()) {
            oss << "fork-strategy = " << quote_toml(opt.fork_strategy) << "\n";
        }
        if (!opt.prerelease.empty()) {
            oss << "prerelease = " << quote_toml(opt.prerelease) << "\n";
        }
        if (!opt.resolution_mode.empty()) {
            oss << "resolution-mode = " << quote_toml(opt.resolution_mode) << "\n";
        }
    }

    // Секция [manifest]
    const auto& man = lock.manifest;
    if (!man.members.empty() || man.exclude_newer.has_value() ||
        !man.requirements.empty() || !man.dependency_groups.empty()) {
        oss << "\n[manifest]\n";
        if (!man.members.empty()) {
            oss << "members = " << format_string_array(man.members, "") << "\n";
        }
        if (man.exclude_newer.has_value() && !man.exclude_newer->empty()) {
            oss << "exclude-newer = " << quote_toml(*man.exclude_newer) << "\n";
        }
        if (!man.requirements.empty()) {
            oss << "requirements = " << format_string_array(man.requirements, "") << "\n";
        }
        if (!man.dependency_groups.empty()) {
            oss << "\n[manifest.dependency-groups]\n";
            for (const auto& [grp, reqs] : man.dependency_groups) {
                oss << quote_toml(grp) << " = " << format_string_array(reqs, "") << "\n";
            }
        }
    }

    // Каноническая сортировка пакетов по (name, version, source)
    std::vector<Package> sorted_pkgs = lock.packages;
    std::sort(sorted_pkgs.begin(), sorted_pkgs.end());

    for (const auto& pkg : sorted_pkgs) {
        oss << "\n[[package]]\n";
        oss << "name = " << quote_toml(pkg.name) << "\n";
        oss << "version = " << quote_toml(pkg.version) << "\n";
        oss << "source = " << pkg.source.to_toml() << "\n";

        if (!pkg.resolution_markers.empty()) {
            oss << "resolution-markers = " << format_string_array(pkg.resolution_markers, "") << "\n";
        }

        if (!pkg.dependencies.empty()) {
            std::vector<Dependency> deps = pkg.dependencies;
            std::sort(deps.begin(), deps.end(), dep_less);
            oss << "dependencies = ";
            write_dep_array(oss, deps, "", false);
        }

        if (!pkg.optional_dependencies.empty()) {
            oss << "\n[package.optional-dependencies]\n";
            for (const auto& [extra, deps_in] : pkg.optional_dependencies) {
                std::vector<Dependency> deps = deps_in;
                std::sort(deps.begin(), deps.end(), dep_less);
                oss << quote_toml(extra) << " = ";
                write_dep_array(oss, deps, "", false);
            }
        }

        if (!pkg.dev_dependencies.empty()) {
            oss << "\n[package.dev-dependencies]\n";
            for (const auto& [grp, deps_in] : pkg.dev_dependencies) {
                std::vector<Dependency> deps = deps_in;
                std::sort(deps.begin(), deps.end(), dep_less);
                oss << quote_toml(grp) << " = ";
                write_dep_array(oss, deps, "", false);
            }
        }

        if (pkg.sdist.has_value()) {
            oss << "\n[package.sdist]\n";
            oss << format_sdist_inline(*pkg.sdist) << "\n";
        }

        if (!pkg.wheels.empty()) {
            std::vector<Wheel> wheels = pkg.wheels;
            std::sort(wheels.begin(), wheels.end());
            oss << "\n[[package.wheels]]\n";
            for (std::size_t i = 0; i < wheels.size(); ++i) {
                oss << format_wheel_inline(wheels[i]) << "\n";
                if (i + 1 < wheels.size()) oss << "\n[[package.wheels]]\n";
            }
        }

        if (pkg.metadata.has_value()) {
            const auto& meta = *pkg.metadata;
            oss << "\n[package.metadata]\n";
            if (!meta.requires_dist.empty()) {
                std::vector<Dependency> rdeps = meta.requires_dist;
                std::sort(rdeps.begin(), rdeps.end(), dep_less);
                oss << "requires-dist = ";
                write_dep_array(oss, rdeps, "", true);
            }
            if (!meta.requires_dev.empty()) {
                oss << "\n[package.metadata.requires-dev]\n";
                for (const auto& [grp, deps_in] : meta.requires_dev) {
                    std::vector<Dependency> deps = deps_in;
                    std::sort(deps.begin(), deps.end(), dep_less);
                    oss << quote_toml(grp) << " = ";
                    write_dep_array(oss, deps, "", true);
                }
            }
            if (!meta.provides_extras.empty()) {
                std::vector<std::string> extras = meta.provides_extras;
                std::sort(extras.begin(), extras.end());
                oss << "provides-extras = " << format_string_array(extras, "") << "\n";
            }
        }
    }

    return oss.str();
}

std::string Lock_to_toml(const Lock& lock) {
    return serialize_lock_toml(lock);
}

Lock read_lock_file(const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        throw LockParseError("Failed to open lock file `" + path.string() + "`");
    }
    std::ostringstream buffer;
    buffer << ifs.rdbuf();
    return parse_lock_toml(buffer.str());
}

Lock Lock_from_file(const std::filesystem::path& path) {
    return read_lock_file(path);
}

void write_lock_file_atomic(const std::filesystem::path& path, const Lock& lock) {
    const std::string content = serialize_lock_toml(lock);
    yv::fs_util::write_atomic(path, content);
}

} // namespace yv::lock
