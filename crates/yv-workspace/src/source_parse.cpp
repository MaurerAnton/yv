// yv-workspace: разбор записей [tool.uv.sources] и источника Source
#include "yv/workspace/sources.hpp"

#include <nlohmann/json.hpp>

namespace yv::workspace {

std::vector<Source> Source::parse_toml_entry(std::string_view package_name,
                                             const ::toml::value& val) {
    const std::string pkg_name(package_name);
    auto parse_one = [&](const ::toml::value& entry) -> Source {
        if (!entry.is_table()) {
            throw SourceError(SourceError::Kind::InvalidSource,
                              "Expected table in `tool.uv.sources." + pkg_name + "`",
                              pkg_name);
        }
        const auto& t = entry.as_table();
        Source src;
        if (auto it = t.find("marker"); it != t.end() && it->second.is_string()) {
            src.marker = MarkerTree::parse(it->second.as_string().str);
        }
        if (auto it = t.find("extra"); it != t.end() && it->second.is_string()) {
            src.extra = ExtraName::parse(it->second.as_string().str);
        }
        if (auto it = t.find("group"); it != t.end() && it->second.is_string()) {
            src.group = GroupName::parse(it->second.as_string().str);
        }

        if (auto it = t.find("index"); it != t.end()) {
            if (!it->second.is_string()) {
                throw SourceError(SourceError::Kind::InvalidSource,
                                  "Expected string for `index` in `tool.uv.sources." +
                                      pkg_name + "`",
                                  pkg_name);
            }
            src.kind = Source::Kind::Registry;
            src.index = it->second.as_string().str;
            return src;
        }

        if (auto it = t.find("git"); it != t.end()) {
            if (!it->second.is_string()) {
                throw SourceError(SourceError::Kind::InvalidSource,
                                  "Expected string for `git` in `tool.uv.sources." +
                                      pkg_name + "`",
                                  pkg_name);
            }
            src.kind = Source::Kind::Git;
            src.git = it->second.as_string().str;
            if (auto s = t.find("subdirectory"); s != t.end() && s->second.is_string()) {
                src.subdirectory = s->second.as_string().str;
            }
            if (auto p = t.find("path"); p != t.end() && p->second.is_string()) {
                src.archive_path = p->second.as_string().str;
            }
            int ref_count = 0;
            if (auto r = t.find("rev"); r != t.end() && r->second.is_string()) {
                src.rev = r->second.as_string().str;
                ++ref_count;
            }
            if (auto tg = t.find("tag"); tg != t.end() && tg->second.is_string()) {
                src.tag = tg->second.as_string().str;
                ++ref_count;
            }
            if (auto br = t.find("branch"); br != t.end() && br->second.is_string()) {
                src.branch = br->second.as_string().str;
                ++ref_count;
            }
            if (ref_count > 1) {
                throw SourceError(SourceError::Kind::ConflictingKeys,
                                  "Only one of `rev`, `tag`, or `branch` may be specified for `" +
                                      pkg_name + "`",
                                  pkg_name);
            }
            if (auto l = t.find("lfs"); l != t.end() && l->second.is_boolean()) {
                src.lfs = l->second.as_boolean();
            }
            return src;
        }

        if (auto it = t.find("url"); it != t.end()) {
            if (!it->second.is_string()) {
                throw SourceError(SourceError::Kind::InvalidSource,
                                  "Expected string for `url` in `tool.uv.sources." +
                                      pkg_name + "`",
                                  pkg_name);
            }
            src.kind = Source::Kind::Url;
            src.url = it->second.as_string().str;
            if (auto s = t.find("subdirectory"); s != t.end() && s->second.is_string()) {
                src.subdirectory = s->second.as_string().str;
            }
            return src;
        }

        if (auto it = t.find("path"); it != t.end()) {
            if (!it->second.is_string()) {
                throw SourceError(SourceError::Kind::InvalidSource,
                                  "Expected string for `path` in `tool.uv.sources." +
                                      pkg_name + "`",
                                  pkg_name);
            }
            src.kind = Source::Kind::Path;
            src.path = it->second.as_string().str;
            if (auto e = t.find("editable"); e != t.end() && e->second.is_boolean()) {
                src.editable = e->second.as_boolean();
            }
            if (auto p = t.find("package"); p != t.end() && p->second.is_boolean()) {
                src.package = p->second.as_boolean();
            }
            return src;
        }

        if (auto it = t.find("workspace"); it != t.end()) {
            src.kind = Source::Kind::Workspace;
            if (it->second.is_boolean()) {
                src.workspace = WorkspaceReference::from_bool(it->second.as_boolean());
            } else if (it->second.is_string()) {
                src.workspace = WorkspaceReference::from_path(it->second.as_string().str);
            } else {
                throw SourceError(SourceError::Kind::InvalidWorkspaceReference,
                                  "Expected boolean or path string for `workspace` in `tool.uv.sources." +
                                      pkg_name + "`",
                                  pkg_name);
            }
            if (auto e = t.find("editable"); e != t.end() && e->second.is_boolean()) {
                src.editable = e->second.as_boolean();
            }
            return src;
        }

        throw SourceError(SourceError::Kind::UnsupportedSourceType,
                          "Source for `" + pkg_name +
                              "` must specify one of `index`, `git`, `url`, `path`, or `workspace`",
                          pkg_name);
    };

    if (val.is_array()) {
        std::vector<Source> out;
        for (const auto& elem : val.as_array()) {
            out.push_back(parse_one(elem));
        }
        return out;
    }
    return {parse_one(val)};
}

Source Source::parse_table(std::string_view package_name,
                           const std::string& raw_toml_or_table_json) {
    try {
        auto j = nlohmann::json::parse(raw_toml_or_table_json);
        if (j.contains("index")) {
            Source s;
            s.kind = Source::Kind::Registry;
            s.index = j.at("index").get<std::string>();
            return s;
        }
        if (j.contains("git")) {
            Source s;
            s.kind = Source::Kind::Git;
            s.git = j.at("git").get<std::string>();
            if (j.contains("subdirectory")) s.subdirectory = j.at("subdirectory").get<std::string>();
            if (j.contains("rev")) s.rev = j.at("rev").get<std::string>();
            if (j.contains("tag")) s.tag = j.at("tag").get<std::string>();
            if (j.contains("branch")) s.branch = j.at("branch").get<std::string>();
            if (j.contains("lfs")) s.lfs = j.at("lfs").get<bool>();
            return s;
        }
        if (j.contains("url")) {
            Source s;
            s.kind = Source::Kind::Url;
            s.url = j.at("url").get<std::string>();
            return s;
        }
        if (j.contains("path")) {
            Source s;
            s.kind = Source::Kind::Path;
            s.path = j.at("path").get<std::string>();
            if (j.contains("editable")) s.editable = j.at("editable").get<bool>();
            if (j.contains("package")) s.package = j.at("package").get<bool>();
            return s;
        }
        if (j.contains("workspace")) {
            Source s;
            s.kind = Source::Kind::Workspace;
            if (j.at("workspace").is_boolean()) {
                s.workspace = WorkspaceReference::from_bool(j.at("workspace").get<bool>());
            } else {
                s.workspace = WorkspaceReference::from_path(j.at("workspace").get<std::string>());
            }
            return s;
        }
    } catch (const std::exception& e) {
        throw SourceError(SourceError::Kind::InvalidSource,
                          std::string("Failed to parse source: ") + e.what(),
                          std::string(package_name));
    }
    throw SourceError(SourceError::Kind::UnsupportedSourceType,
                      "Unknown source specification for `" + std::string(package_name) + "`",
                      std::string(package_name));
}

} // namespace yv::workspace
