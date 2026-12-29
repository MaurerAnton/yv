// yv-build-backend: разбор PEP 621 [project] и [build-system] из pyproject.toml

#include "yv/build_backend/metadata.hpp"

#include <toml.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>

namespace yv::build_backend {

namespace {

std::string join_strings(const std::vector<std::string>& items, std::string_view sep) {
    std::string out;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i > 0) out.append(sep);
        out.append(items[i]);
    }
    return out;
}

std::vector<std::string> read_str_array(const ::toml::value& v, std::string_view field) {
    if (!v.is_array()) {
        throw BuildBackendError(BuildBackendError::Kind::InvalidProjectMetadata,
                                "Expected array for `" + std::string(field) + "`");
    }
    std::vector<std::string> out;
    for (const auto& item : v.as_array()) {
        if (!item.is_string()) {
            throw BuildBackendError(BuildBackendError::Kind::InvalidProjectMetadata,
                                    "Expected string in `" + std::string(field) + "`");
        }
        out.push_back(item.as_string().str);
    }
    return out;
}

ContactInfo parse_contact(const ::toml::value& v, std::string_view field) {
    if (!v.is_table()) {
        throw BuildBackendError(BuildBackendError::Kind::InvalidProjectMetadata,
                                "Expected table in `" + std::string(field) + "`");
    }
    ContactInfo info;
    const auto& tbl = v.as_table();
    if (auto it = tbl.find("name"); it != tbl.end()) {
        if (!it->second.is_string()) {
            throw BuildBackendError(BuildBackendError::Kind::InvalidProjectMetadata,
                                    "`" + std::string(field) + ".name` must be a string");
        }
        info.name = it->second.as_string().str;
    }
    if (auto it = tbl.find("email"); it != tbl.end()) {
        if (!it->second.is_string()) {
            throw BuildBackendError(BuildBackendError::Kind::InvalidProjectMetadata,
                                    "`" + std::string(field) + ".email` must be a string");
        }
        info.email = it->second.as_string().str;
    }
    return info;
}

std::vector<ContactInfo> parse_contacts(const ::toml::value& v, std::string_view field) {
    if (!v.is_array()) {
        throw BuildBackendError(BuildBackendError::Kind::InvalidProjectMetadata,
                                "Expected array for `" + std::string(field) + "`");
    }
    std::vector<ContactInfo> out;
    for (const auto& item : v.as_array()) {
        out.push_back(parse_contact(item, field));
    }
    return out;
}

std::string detect_ct_from_extension(const std::filesystem::path& path) {
    auto ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ext == ".md" || ext == ".markdown") return "text/markdown";
    if (ext == ".rst") return "text/x-rst";
    if (ext == ".txt") return "text/plain";
    return "text/plain";
}

void parse_build_system(const ::toml::table& root_tbl, BuildSystem& bs_out) {
    auto bs_it = root_tbl.find("build-system");
    if (bs_it == root_tbl.end()) return;
    if (!bs_it->second.is_table()) {
        throw BuildBackendError(BuildBackendError::Kind::InvalidPyprojectToml,
                                "`[build-system]` must be a table");
    }
    const auto& bs = bs_it->second.as_table();
    if (auto req_it = bs.find("requires"); req_it != bs.end()) {
        bs_out.requires = read_str_array(req_it->second, "build-system.requires");
    }
    if (auto bb_it = bs.find("build-backend"); bb_it != bs.end()) {
        if (!bb_it->second.is_string()) {
            throw BuildBackendError(BuildBackendError::Kind::InvalidPyprojectToml,
                                    "`build-system.build-backend` must be a string");
        }
        bs_out.build_backend = bb_it->second.as_string().str;
    }
    if (auto bp_it = bs.find("backend-path"); bp_it != bs.end()) {
        if (bp_it->second.is_string()) {
            bs_out.backend_path = bp_it->second.as_string().str;
        } else if (bp_it->second.is_array()) {
            auto arr = read_str_array(bp_it->second, "build-system.backend-path");
            bs_out.backend_path = join_strings(arr, ":");
        }
    }
}

void parse_readme(const ::toml::table& proj,
                  const std::filesystem::path& source_tree,
                  std::optional<ReadmeSpec>& out) {
    auto rd_it = proj.find("readme");
    if (rd_it == proj.end()) return;
    ReadmeSpec spec;
    if (rd_it->second.is_string()) {
        spec.path = rd_it->second.as_string().str;
        spec.content_type = detect_ct_from_extension(spec.path);
    } else if (rd_it->second.is_table()) {
        const auto& rt = rd_it->second.as_table();
        auto file_it = rt.find("file");
        if (file_it == rt.end() || !file_it->second.is_string()) {
            throw BuildBackendError(BuildBackendError::Kind::InvalidProjectMetadata,
                                    "`project.readme.file` must be specified as string");
        }
        spec.path = file_it->second.as_string().str;
        std::optional<std::string> explicit_ct;
        if (auto ct_it = rt.find("content-type"); ct_it != rt.end() && ct_it->second.is_string()) {
            explicit_ct = ct_it->second.as_string().str;
        }
        spec.content_type = PyProjectMetadata::detect_content_type(spec.path, explicit_ct);
        if (auto cs_it = rt.find("charset"); cs_it != rt.end() && cs_it->second.is_string()) {
            spec.charset = cs_it->second.as_string().str;
        }
    } else {
        throw BuildBackendError(BuildBackendError::Kind::InvalidProjectMetadata,
                                "`project.readme` must be a string or table");
    }

    if (!source_tree.empty()) {
        auto full_path = source_tree / spec.path;
        std::ifstream rif(full_path, std::ios::binary);
        if (!rif) {
            throw BuildBackendError(BuildBackendError::Kind::MissingFile,
                                    "Failed to read README file `" + full_path.string() + "`");
        }
        std::ostringstream ross;
        ross << rif.rdbuf();
        spec.description = ross.str();
    }
    out = std::move(spec);
}

void parse_entry_point_tables(const ::toml::table& proj, PyProjectMetadata& meta) {
    if (auto sc_it = proj.find("scripts"); sc_it != proj.end()) {
        if (!sc_it->second.is_table()) {
            throw BuildBackendError(BuildBackendError::Kind::InvalidProjectMetadata,
                                    "`project.scripts` must be a table");
        }
        for (const auto& [k, v] : sc_it->second.as_table()) {
            if (!v.is_string()) {
                throw BuildBackendError(BuildBackendError::Kind::InvalidProjectMetadata,
                                        "`project.scripts." + k + "` must be a string");
            }
            meta.scripts[k] = v.as_string().str;
        }
    }
    if (auto gs_it = proj.find("gui-scripts"); gs_it != proj.end()) {
        if (!gs_it->second.is_table()) {
            throw BuildBackendError(BuildBackendError::Kind::InvalidProjectMetadata,
                                    "`project.gui-scripts` must be a table");
        }
        for (const auto& [k, v] : gs_it->second.as_table()) {
            if (!v.is_string()) {
                throw BuildBackendError(BuildBackendError::Kind::InvalidProjectMetadata,
                                        "`project.gui-scripts." + k + "` must be a string");
            }
            meta.gui_scripts[k] = v.as_string().str;
        }
    }
    if (auto ep_it = proj.find("entry-points"); ep_it != proj.end()) {
        if (!ep_it->second.is_table()) {
            throw BuildBackendError(BuildBackendError::Kind::InvalidProjectMetadata,
                                    "`project.entry-points` must be a table");
        }
        for (const auto& [grp, val] : ep_it->second.as_table()) {
            if (!val.is_table()) {
                throw BuildBackendError(BuildBackendError::Kind::InvalidProjectMetadata,
                                        "`project.entry-points." + grp + "` must be a table");
            }
            std::map<std::string, std::string> entries;
            for (const auto& [ep_name, ep_val] : val.as_table()) {
                if (!ep_val.is_string()) {
                    throw BuildBackendError(BuildBackendError::Kind::InvalidProjectMetadata,
                                            "`project.entry-points." + grp + "." + ep_name + "` must be a string");
                }
                entries[ep_name] = ep_val.as_string().str;
            }
            meta.entry_points[grp] = std::move(entries);
        }
    }
}

} // namespace

// ============================================================================
// ContactInfo / ReadmeSpec / detect_content_type / from_source_tree / from_pyproject_toml
// ============================================================================

std::string ContactInfo::to_rfc822() const {
    if (name && email) return *name + " <" + *email + ">";
    return email ? *email : (name ? *name : std::string{});
}

std::string ReadmeSpec::description_content_type_header() const {
    if (!charset || charset->empty()) return content_type;
    std::string lower = *charset;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lower == "utf-8" || lower == "utf8") return content_type;
    return content_type + "; charset=" + *charset;
}

std::string PyProjectMetadata::detect_content_type(const std::filesystem::path& path,
                                                   const std::optional<std::string>& explicit_type) {
    return (explicit_type && !explicit_type->empty()) ? *explicit_type : detect_ct_from_extension(path);
}

PyProjectMetadata PyProjectMetadata::from_source_tree(const std::filesystem::path& source_tree) {
    auto pyproject_path = source_tree / "pyproject.toml";
    std::ifstream ifs(pyproject_path, std::ios::binary);
    if (!ifs) {
        throw BuildBackendError(BuildBackendError::Kind::MissingFile,
                                "Failed to read `" + pyproject_path.string() + "`");
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return from_pyproject_toml(oss.str(), source_tree);
}

PyProjectMetadata PyProjectMetadata::from_pyproject_toml(std::string_view content,
                                                         const std::filesystem::path& source_tree) {
    ::toml::value root;
    try {
        root = ::toml::parse_str(std::string(content));
    } catch (const std::exception& e) {
        throw BuildBackendError(BuildBackendError::Kind::InvalidPyprojectToml,
                                std::string("Failed to parse `pyproject.toml`: ") + e.what());
    }
    if (!root.is_table()) {
        throw BuildBackendError(BuildBackendError::Kind::InvalidPyprojectToml,
                                "`pyproject.toml` root must be a table");
    }

    PyProjectMetadata meta;
    const auto& root_tbl = root.as_table();
    parse_build_system(root_tbl, meta.build_system);

    auto proj_it = root_tbl.find("project");
    if (proj_it == root_tbl.end() || !proj_it->second.is_table()) {
        throw BuildBackendError(BuildBackendError::Kind::InvalidProjectMetadata,
                                "Missing required `[project]` table in `pyproject.toml`");
    }
    const auto& proj = proj_it->second.as_table();

    if (auto dyn_it = proj.find("dynamic"); dyn_it != proj.end()) {
        meta.dynamic = read_str_array(dyn_it->second, "project.dynamic");
    }

    // name & version
    if (auto name_it = proj.find("name"); name_it != proj.end() && name_it->second.is_string()) {
        try {
            meta.name = yv::PackageName::parse(name_it->second.as_string().str);
        } catch (const std::exception& e) {
            throw BuildBackendError(BuildBackendError::Kind::InvalidProjectMetadata,
                                    std::string("Invalid `project.name`: ") + e.what());
        }
    } else {
        throw BuildBackendError(BuildBackendError::Kind::InvalidProjectMetadata,
                                "Missing or invalid `project.name` in `pyproject.toml`");
    }

    if (auto ver_it = proj.find("version"); ver_it != proj.end() && ver_it->second.is_string()) {
        try {
            meta.version = yv::Version::parse(ver_it->second.as_string().str);
        } catch (const std::exception& e) {
            throw BuildBackendError(BuildBackendError::Kind::InvalidVersion,
                                    std::string("Invalid `project.version`: ") + e.what());
        }
    } else {
        throw BuildBackendError(BuildBackendError::Kind::InvalidProjectMetadata,
                                "Missing or invalid `project.version` in `pyproject.toml`");
    }

    if (auto desc_it = proj.find("description"); desc_it != proj.end() && desc_it->second.is_string()) {
        meta.summary = desc_it->second.as_string().str;
    }

    parse_readme(proj, source_tree, meta.readme);

    if (auto rp_it = proj.find("requires-python"); rp_it != proj.end() && rp_it->second.is_string()) {
        auto rp_str = rp_it->second.as_string().str;
        try {
            (void)yv::VersionSpecifiers::parse(rp_str);
        } catch (const std::exception& e) {
            throw BuildBackendError(BuildBackendError::Kind::InvalidProjectMetadata,
                                    std::string("Invalid `project.requires-python`: ") + e.what());
        }
        meta.requires_python = std::move(rp_str);
    }

    if (auto lic_it = proj.find("license"); lic_it != proj.end()) {
        if (lic_it->second.is_string()) {
            meta.license.spdx_expression = lic_it->second.as_string().str;
        } else if (lic_it->second.is_table()) {
            const auto& lt = lic_it->second.as_table();
            if (auto t_it = lt.find("text"); t_it != lt.end() && t_it->second.is_string()) {
                meta.license.text = t_it->second.as_string().str;
            }
            if (auto f_it = lt.find("file"); f_it != lt.end() && f_it->second.is_string()) {
                meta.license.file = f_it->second.as_string().str;
            }
        }
    }

    if (auto lf_it = proj.find("license-files"); lf_it != proj.end()) {
        auto patterns = read_str_array(lf_it->second, "project.license-files");
        for (const auto& pat : patterns) {
            try {
                meta.license_files_globs.push_back(
                    yv::globfilter::PortableGlob::parse(pat, yv::globfilter::PortableGlobParser::Pep639));
            } catch (const yv::globfilter::PortableGlobError& e) {
                throw BuildBackendError(BuildBackendError::Kind::InvalidGlob,
                                        "Invalid `project.license-files` glob `" + pat + "`: " + e.what());
            }
        }
    }

    if (auto au_it = proj.find("authors"); au_it != proj.end()) {
        meta.authors = parse_contacts(au_it->second, "project.authors");
    }
    if (auto mn_it = proj.find("maintainers"); mn_it != proj.end()) {
        meta.maintainers = parse_contacts(mn_it->second, "project.maintainers");
    }
    if (auto kw_it = proj.find("keywords"); kw_it != proj.end()) {
        meta.keywords = read_str_array(kw_it->second, "project.keywords");
    }
    if (auto cl_it = proj.find("classifiers"); cl_it != proj.end()) {
        meta.classifiers = read_str_array(cl_it->second, "project.classifiers");
    }
    if (auto urls_it = proj.find("urls"); urls_it != proj.end() && urls_it->second.is_table()) {
        for (const auto& [k, v] : urls_it->second.as_table()) {
            if (v.is_string()) meta.urls.emplace_back(k, v.as_string().str);
        }
    }
    if (auto dep_it = proj.find("dependencies"); dep_it != proj.end()) {
        meta.dependencies = read_str_array(dep_it->second, "project.dependencies");
    }
    if (auto od_it = proj.find("optional-dependencies"); od_it != proj.end() && od_it->second.is_table()) {
        for (const auto& [extra, val] : od_it->second.as_table()) {
            meta.optional_dependencies.emplace_back(
                extra, read_str_array(val, "project.optional-dependencies." + extra));
        }
    }

    parse_entry_point_tables(proj, meta);

    // Поиск license-файлов на диске по glob'ам
    if (!source_tree.empty()) {
        std::vector<std::filesystem::path> discovered;
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(source_tree, ec)) {
            if (ec || !entry.is_regular_file()) continue;
            auto rel = std::filesystem::relative(entry.path(), source_tree, ec);
            if (ec) continue;
            auto rel_generic = rel.generic_string();
            for (const auto& glob : meta.license_files_globs) {
                if (glob.is_match(rel_generic)) {
                    discovered.push_back(rel);
                    break;
                }
            }
        }
        std::sort(discovered.begin(), discovered.end());
        meta.license_files = std::move(discovered);
    }

    return meta;
}

} // namespace yv::build_backend
