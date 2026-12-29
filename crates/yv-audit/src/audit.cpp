// yv-audit: функции обратной совместимости (check / check_package) без popen/std::system.
// Используют полноценный OSV-клиент OsvService поверх libcurl и CacheBucket::Osv.
#include "yv/audit.hpp"

#include <cctype>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

namespace yv::audit {

namespace {

// Разобрать простую строку requirements.txt вида `package==1.2.3` или `package==1.2.3; ...`
std::optional<Dependency> parse_requirement_line(std::string_view line) {
    // Удаляем комментарий
    if (size_t hash = line.find('#'); hash != std::string_view::npos) {
        line = line.substr(0, hash);
    }
    // Отбрасываем окружения/маркеры после `;`
    if (size_t semi = line.find(';'); semi != std::string_view::npos) {
        line = line.substr(0, semi);
    }

    // Обрезаем пробелы
    size_t start = 0;
    while (start < line.size() &&
           std::isspace(static_cast<unsigned char>(line[start]))) {
        ++start;
    }
    size_t end = line.size();
    while (end > start &&
           std::isspace(static_cast<unsigned char>(line[end - 1]))) {
        --end;
    }
    line = line.substr(start, end - start);
    if (line.empty() || line[0] == '-') return std::nullopt;

    // Ищем `==` (точное закрепление версии)
    size_t eq = line.find("==");
    if (eq == std::string_view::npos) return std::nullopt;

    std::string_view name_sv = line.substr(0, eq);
    std::string_view ver_sv = line.substr(eq + 2);

    // Очищаем имя от пробелов вокруг
    while (!name_sv.empty() && std::isspace(static_cast<unsigned char>(name_sv.back()))) {
        name_sv.remove_suffix(1);
    }
    while (!ver_sv.empty() && std::isspace(static_cast<unsigned char>(ver_sv.front()))) {
        ver_sv.remove_prefix(1);
    }
    // Берём только числовую/версионную часть до пробела или запятой
    size_t cut = ver_sv.find_first_of(" ,\t");
    if (cut != std::string_view::npos) {
        ver_sv = ver_sv.substr(0, cut);
    }

    auto pkg = PackageName::try_parse(name_sv);
    if (!pkg || ver_sv.empty()) return std::nullopt;
    try {
        return Dependency(std::move(*pkg), Version::parse(ver_sv));
    } catch (...) {
        return std::nullopt;
    }
}

} // namespace

std::vector<Vulnerability> check(const std::string& requirements_file) {
    std::vector<Vulnerability> result;
    std::ifstream in(requirements_file);
    if (!in) return result;

    std::vector<Dependency> deps;
    std::string line;
    while (std::getline(in, line)) {
        if (auto dep = parse_requirement_line(line); dep.has_value()) {
            deps.push_back(std::move(*dep));
        }
    }
    if (deps.empty()) return result;

    try {
        auto cache = yv::cache::Cache::temp();
        OsvService service(std::move(cache));
        auto findings = service.query_batch(deps);
        for (auto& f : findings) {
            if (f.is_vulnerability()) {
                auto v = std::move(f.as_vulnerability());
                v.sync_compat_fields();
                result.push_back(std::move(v));
            }
        }
    } catch (...) {
        // Сетевые ошибки в устаревшем API возвращают пустой результат без аварий
    }
    return result;
}

std::vector<Vulnerability> check_package(const std::string& name,
                                         const std::string& version) {
    std::vector<Vulnerability> result;
    auto pkg = PackageName::try_parse(name);
    if (!pkg) return result;
    Version ver;
    try {
        ver = Version::parse(version);
    } catch (...) {
        return result;
    }

    try {
        auto cache = yv::cache::Cache::temp();
        OsvService service(std::move(cache));
        auto findings =
            service.query_batch({Dependency(std::move(*pkg), std::move(ver))});
        for (auto& f : findings) {
            if (f.is_vulnerability()) {
                auto v = std::move(f.as_vulnerability());
                v.sync_compat_fields();
                result.push_back(std::move(v));
            }
        }
    } catch (...) {
    }
    return result;
}

} // namespace yv::audit
