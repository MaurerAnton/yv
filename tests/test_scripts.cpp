#include "yv/scripts.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

using namespace yv::scripts;

// ============================================================================
// Обратная совместимость со старыми тестами
// ============================================================================

void test_parse_pep723() {
    std::string content = "# /// script\n# requires-python = \">=3.10\"\n# dependencies = [\"requests\", \"rich>=13.0\"]\n# ///\nimport requests\nprint(\"hello\")\n";
    auto meta = Pep723Script::parse(content);
    assert(meta.has_value()); assert(meta->is_pep723);
    assert(meta->python_version == ">=3.10");
    assert(meta->dependencies.size() == 2);
    assert(meta->dependencies[0] == "requests");
    std::cout << "  PASS: PEP 723 parse" << std::endl;
}

void test_is_pep723() {
    assert(Pep723Script::is_pep723("# /// script\n# ///\ncode"));
    assert(!Pep723Script::is_pep723("just regular python"));
    std::cout << "  PASS: PEP 723 detection" << std::endl;
}

void test_parse_non_pep723() {
    auto meta = Pep723Script::parse("print('hello')");
    assert(!meta.has_value());
    std::cout << "  PASS: non-PEP 723 returns nullopt" << std::endl;
}

// ============================================================================
// Строгие правила PEP 723 и ScriptTag
// ============================================================================

void test_script_tag_shebang_and_prelude() {
    std::string content =
        "#!/usr/bin/env python3\n"
        "# /// script\n"
        "# requires-python = '>=3.11'\n"
        "# dependencies = [\n"
        "#   'requests<3',\n"
        "#   'rich',\n"
        "# ]\n"
        "# ///\n"
        "\n"
        "import requests\n";
    auto tag = ScriptTag::parse(content);
    assert(tag.ok() && tag.value().has_value());
    assert(tag.value()->prelude == "#!/usr/bin/env python3\n");
    assert(tag.value()->metadata.find("requires-python = '>=3.11'\n") != std::string::npos);
    assert(tag.value()->postlude == "\nimport requests\n");

    auto meta = Pep723Script::parse(content);
    assert(meta.has_value());
    assert(meta->dependencies.size() == 2);
    assert(meta->dependencies[0] == "requests<3");
    assert(meta->dependencies[1] == "rich");
    std::cout << "  PASS: ScriptTag shebang/prelude/postlude" << std::endl;
}

void test_ignores_non_script_blocks() {
    std::string content =
        "#!/usr/bin/env python3\n"
        "# /// other\n"
        "# foo = 1\n"
        "# ///\n"
        "\n"
        "print('hi')\n";
    auto tag = ScriptTag::parse(content);
    assert(tag.ok() && !tag.value().has_value());
    assert(!Pep723Script::is_pep723(content));
    std::cout << "  PASS: ignores non-script blocks" << std::endl;
}

void test_multiple_blocks_error() {
    // Два полных блока `# /// script` -> MultipleBlocks.
    std::string dup =
        "# /// script\n# dependencies = []\n# ///\n"
        "print('a')\n"
        "# /// script\n# dependencies = ['rich']\n# ///\n";
    auto res = ScriptTag::parse(dup);
    assert(!res.ok());
    assert(res.error().kind == Pep723ErrorKind::MultipleBlocks);

    // Вложенный `# /// script` внутри другого блока (`# /// other`) не является дубликатом.
    std::string nested =
        "# /// script\n# dependencies = []\n# ///\n"
        "# /// other\n# /// script\n# ///\n";
    auto ok_res = ScriptTag::parse(nested);
    assert(ok_res.ok() && ok_res.value().has_value());
    std::cout << "  PASS: multiple blocks detection vs nested" << std::endl;
}

void test_unclosed_and_indentation_errors() {
    // Нет закрывающего `# ///`.
    std::string unclosed = "# /// script\n# dependencies = []\nprint('x')\n";
    auto res1 = ScriptTag::parse(unclosed);
    assert(!res1.ok());
    assert(res1.error().kind == Pep723ErrorKind::UnclosedBlock);

    // Закрывающий маркер с хвостовым мусором.
    std::string trailing = "# /// script\n# dependencies = []\n# /// extra\n";
    auto res2 = ScriptTag::parse(trailing);
    assert(!res2.ok());
    assert(res2.error().kind == Pep723ErrorKind::UnclosedBlockTrailingContent);

    // Нарушение отступа: `#dependencies` без пробела после `#`.
    std::string bad_indent = "# /// script\n#dependencies = []\n# ///\n";
    auto res3 = ScriptTag::parse(bad_indent);
    assert(!res3.ok());
    assert(res3.error().kind == Pep723ErrorKind::UnclosedBlock);

    // Невалидный TOML внутри корректно закрытого блока.
    std::string bad_toml = "# /// script\n# dependencies = [unclosed\n# ///\n";
    auto res4 = Pep723Script::parse_strict(bad_toml);
    assert(!res4.ok());
    assert(res4.error().kind == Pep723ErrorKind::InvalidToml);

    // Маркер не в начале строки -> игнорируется (не PEP 723).
    std::string inline_marker = "x = 1 # /// script\n# dependencies = []\n# ///\n";
    auto res5 = ScriptTag::parse(inline_marker);
    assert(res5.ok() && !res5.value().has_value());
    std::cout << "  PASS: unclosed/indentation/strict errors" << std::endl;
}

void test_tool_uv_fields_and_crlf() {
    std::string content =
        "# /// script\r\n"
        "# requires-python = \">=3.12\"\r\n"
        "# dependencies = [\"httpx\"]\r\n"
        "# \r\n"
        "# [tool.uv]\r\n"
        "# exclude-newer = \"2024-01-01\"\r\n"
        "# index = [\r\n"
        "#   { url = \"https://pypi.org/simple\" },\r\n"
        "# ]\r\n"
        "# sources = { local-pkg = { path = \"./local\" } }\r\n"
        "# ///\r\n"
        "print('ok')\r\n";
    auto meta = Pep723Script::parse(content);
    assert(meta.has_value());
    assert(meta->requires_python.has_value() && *meta->requires_python == ">=3.12");
    assert(meta->exclude_newer.has_value() && *meta->exclude_newer == "2024-01-01");
    assert(meta->index_urls.size() == 1);
    assert(meta->index_urls[0] == "https://pypi.org/simple");
    assert(!meta->tool_uv_raw.empty());
    assert(meta->sources_raw.find("local-pkg") != std::string::npos);
    std::cout << "  PASS: tool.uv fields and CRLF" << std::endl;
}

// ============================================================================
// Редактирование и запись скрипта
// ============================================================================

void test_edit_and_preserve_body() {
    auto tmp = std::filesystem::temp_directory_path() / "yv_test_pep723_edit.py";
    std::string original =
        "#!/usr/bin/env -S uv run --script\n"
        "# top comment\n"
        "# /// script\n"
        "# requires-python = \">=3.10\"\n"
        "# dependencies = [\n"
        "#   'requests<3',\n"
        "#   'rich>=13.0',\n"
        "# ]\n"
        "# ///\n"
        "\n"
        "def main():\n"
        "    print('body preserved byte-for-byte')\n";
    {
        std::ofstream out(tmp, std::ios::binary);
        out << original;
    }

    auto res = Pep723Script::from_path(tmp);
    assert(res.ok() && res.value().has_value());
    auto script = *res.value();
    assert(script.prelude == "#!/usr/bin/env -S uv run --script\n# top comment\n");
    assert(script.postlude == "\ndef main():\n    print('body preserved byte-for-byte')\n");

    // to_string() без изменений сохраняет shebang и тело байт-в-байт.
    assert(script.to_string() == original);

    // Добавляем зависимость.
    auto add_res = script.add_dependency("click>=8.0");
    assert(add_res.ok());
    assert(script.metadata.dependencies.size() == 3);

    // Повторное добавление той же строки идемпотентно.
    auto dup_res = script.add_dependency("click>=8.0");
    assert(dup_res.ok());
    assert(script.metadata.dependencies.size() == 3);

    // Удаление зависимости с ненаправленным именем (PEP 503 нормализация).
    auto rm_res = script.remove_dependency("Requests");
    assert(rm_res.ok() && rm_res.value() == true);
    assert(script.metadata.dependencies.size() == 2);

    // Удаление несуществующей зависимости возвращает false.
    auto rm_missing = script.remove_dependency("nonexistent");
    assert(rm_missing.ok() && rm_missing.value() == false);

    // Обновление requires-python.
    auto rp_res = script.set_requires_python(">=3.11");
    assert(rp_res.ok());
    assert(script.metadata.python_version == ">=3.11");

    // Перечитываем с диска и проверяем валидность и сохранность prelude/postlude.
    auto reloaded = Pep723Script::from_path(tmp);
    assert(reloaded.ok() && reloaded.value().has_value());
    assert(reloaded.value()->prelude == script.prelude);
    assert(reloaded.value()->postlude == script.postlude);
    assert(reloaded.value()->metadata.python_version == ">=3.11");
    assert(reloaded.value()->metadata.dependencies.size() == 2);

    // update_metadata (корректный путь: добавление секции [tool.uv]).
    auto upd = script.update_metadata([](std::string& raw) {
        raw += "\n[tool.uv]\nexclude-newer = \"2024-01-01\"\n";
    });
    assert(upd.ok());
    auto after_upd = Pep723Script::from_path(tmp);
    assert(after_upd.ok() && after_upd.value().has_value());
    assert(after_upd.value()->metadata.exclude_newer.has_value());
    assert(*after_upd.value()->metadata.exclude_newer == "2024-01-01");

    // update_metadata_struct: добавление зависимости и сохранение tool.uv.
    auto upd_struct = script.update_metadata_struct([](Pep723Metadata& meta) {
        meta.dependencies.push_back("pydantic>=2.0");
    });
    assert(upd_struct.ok());
    auto final_read = Pep723Script::from_path(tmp);
    assert(final_read.ok() && final_read.value().has_value());
    assert(final_read.value()->metadata.dependencies.size() == 3);
    assert(final_read.value()->metadata.exclude_newer.has_value());
    assert(*final_read.value()->metadata.exclude_newer == "2024-01-01");

    std::filesystem::remove(tmp);
    std::cout << "  PASS: edit/preserve/roundtrip" << std::endl;
}

void test_create_bare_and_with_existing() {
    auto tmp = std::filesystem::temp_directory_path() / "yv_test_pep723_create.py";
    std::filesystem::remove(tmp);

    // bare = true -> только метаданные.
    auto c1 = Pep723Script::create(tmp, ">=3.11", std::nullopt, true);
    assert(c1.ok());
    auto r1 = Pep723Script::from_path(tmp);
    assert(r1.ok() && r1.value().has_value());
    assert(r1.value()->metadata.python_version == ">=3.11");
    assert(r1.value()->postlude.empty());

    // existing_contents с шебангом -> сохраняет шебанг и тело.
    std::string existing = "#!/usr/bin/env python3\nprint('legacy')\n";
    auto c2 = Pep723Script::create(tmp, ">=3.10", existing, false);
    assert(c2.ok());
    auto r2 = Pep723Script::from_path(tmp);
    assert(r2.ok() && r2.value().has_value());
    assert(r2.value()->prelude.find("#!/usr/bin/env python3") != std::string::npos);
    assert(r2.value()->postlude == "print('legacy')\n");

    // Дефолтный шаблон (bare = false, без existing).
    auto c3 = Pep723Script::create(tmp, ">=3.12", std::nullopt, false);
    assert(c3.ok());
    auto r3 = Pep723Script::from_path(tmp);
    assert(r3.ok() && r3.value().has_value());
    assert(r3.value()->postlude.find("def main() -> None:") != std::string::npos);

    std::filesystem::remove(tmp);
    std::cout << "  PASS: create bare/existing/template" << std::endl;
}

int main() {
    std::cout << "=== Scripts Test Suite ===" << std::endl;
    test_parse_pep723();
    test_is_pep723();
    test_parse_non_pep723();
    test_script_tag_shebang_and_prelude();
    test_ignores_non_script_blocks();
    test_multiple_blocks_error();
    test_unclosed_and_indentation_errors();
    test_tool_uv_fields_and_crlf();
    test_edit_and_preserve_body();
    test_create_bare_and_with_existing();
    std::cout << "=== ALL TESTS PASSED ===" << std::endl;
    return 0;
}
