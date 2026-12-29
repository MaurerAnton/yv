#include "yv/cli/completions.hpp"

#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace yv::cli {

namespace {

// Все верхнеуровневые команды uv/yv.
constexpr std::string_view kTopCommands =
    "run init add remove sync lock export tree version format audit build "
    "publish venv pip tool python cache auth workspace self "
    "generate-shell-completion build-backend help";

// Вложенные подкоманды по группам.
constexpr std::string_view kPipSubs =
    "compile sync install uninstall freeze list show tree check debug latest";
constexpr std::string_view kToolSubs =
    "run install upgrade list uninstall dir update-shell";
constexpr std::string_view kPythonSubs =
    "list install find pin dir uninstall upgrade update-shell";
constexpr std::string_view kCacheSubs = "clean prune dir size";
constexpr std::string_view kAuthSubs = "login logout token dir";
constexpr std::string_view kWorkspaceSubs = "dir list metadata";
constexpr std::string_view kSelfSubs = "version update";
constexpr std::string_view kBuildBackendSubs =
    "build-sdist build-wheel build-editable get-requires-for-build-sdist "
    "get-requires-for-build-wheel get-requires-for-build-editable "
    "prepare-metadata-for-build-wheel prepare-metadata-for-build-editable";

std::string generate_bash() {
    std::ostringstream os;
    os << R"(# bash completion for yv/uv
_yv_completions() {
    local cur prev words cword
    cur="${COMP_WORDS[COMP_CWORD]}"
    prev="${COMP_WORDS[COMP_CWORD-1]}"

    local global_opts="-q --quiet -v --verbose --no-color --color --no-config --config-file --cache-dir --no-cache --offline --managed-python --no-managed-python --python-preference --python-downloads -C --directory --project --preview --preview-features --native-tls --allow-insecure-host --no-progress --show-settings -h --help -V --version"
    local top_cmds=")"
             << kTopCommands << R"("

    if [[ ${COMP_CWORD} -eq 1 ]]; then
        COMPREPLY=( $(compgen -W "${top_cmds} ${global_opts}" -- "${cur}") )
        return 0
    fi

    case "${COMP_WORDS[1]}" in
        pip)
            if [[ ${COMP_CWORD} -eq 2 ]]; then
                COMPREPLY=( $(compgen -W ")"
             << kPipSubs << R"(" -- "${cur}") )
            fi
            ;;
        tool)
            if [[ ${COMP_CWORD} -eq 2 ]]; then
                COMPREPLY=( $(compgen -W ")"
             << kToolSubs << R"(" -- "${cur}") )
            fi
            ;;
        python)
            if [[ ${COMP_CWORD} -eq 2 ]]; then
                COMPREPLY=( $(compgen -W ")"
             << kPythonSubs << R"(" -- "${cur}") )
            fi
            ;;
        cache)
            if [[ ${COMP_CWORD} -eq 2 ]]; then
                COMPREPLY=( $(compgen -W ")"
             << kCacheSubs << R"(" -- "${cur}") )
            fi
            ;;
        auth)
            if [[ ${COMP_CWORD} -eq 2 ]]; then
                COMPREPLY=( $(compgen -W ")"
             << kAuthSubs << R"(" -- "${cur}") )
            fi
            ;;
        workspace)
            if [[ ${COMP_CWORD} -eq 2 ]]; then
                COMPREPLY=( $(compgen -W ")"
             << kWorkspaceSubs << R"(" -- "${cur}") )
            fi
            ;;
        self)
            if [[ ${COMP_CWORD} -eq 2 ]]; then
                COMPREPLY=( $(compgen -W ")"
             << kSelfSubs << R"(" -- "${cur}") )
            fi
            ;;
        build-backend)
            if [[ ${COMP_CWORD} -eq 2 ]]; then
                COMPREPLY=( $(compgen -W ")"
             << kBuildBackendSubs << R"(" -- "${cur}") )
            fi
            ;;
        generate-shell-completion)
            if [[ ${COMP_CWORD} -eq 2 ]]; then
                COMPREPLY=( $(compgen -W "bash zsh fish elvish powershell nushell" -- "${cur}") )
            fi
            ;;
        *)
            COMPREPLY=( $(compgen -W "${global_opts}" -- "${cur}") )
            ;;
    esac
}
complete -F _yv_completions yv
complete -F _yv_completions uv
complete -F _yv_completions yvx
complete -F _yv_completions uvx
)";
    return os.str();
}

std::string generate_zsh() {
    std::ostringstream os;
    os << "#compdef yv uv yvx uvx\n\n"
       << "_yv() {\n"
       << "    local -a global_opts\n"
       << "    global_opts=(\n"
       << "        '-q[Use quiet output]' '-v[Use verbose output]'\n"
       << "        '--color[Control the use of color in output]:mode:(auto always never)'\n"
       << "        '--no-config[Avoid discovering configuration files]'\n"
       << "        '--config-file[Path to configuration file]:file:_files'\n"
       << "        '--cache-dir[Path to cache directory]:dir:_directories'\n"
       << "        '--no-cache[Avoid reading or writing to the cache]'\n"
       << "        '--offline[Run without accessing the network]'\n"
       << "        '--preview[Enable all unstable preview features]'\n"
       << "        '-C[Change to directory]:dir:_directories'\n"
       << "        '--project[Run within project directory]:dir:_directories'\n"
       << "        '-h[Print help]' '-V[Print version]'\n"
       << "    )\n"
       << "    local -a commands\n"
       << "    commands=(\n"
       << "        'run:Run a command or script'\n"
       << "        'init:Create a new project'\n"
       << "        'add:Add dependencies to the project'\n"
       << "        'remove:Remove dependencies from the project'\n"
       << "        'sync:Update the project environment'\n"
       << "        'lock:Update the project lockfile'\n"
       << "        'export:Export the lockfile to alternative formats'\n"
       << "        'tree:Display the dependency tree'\n"
       << "        'version:Display project versions or bump them'\n"
       << "        'format:Format Python code'\n"
       << "        'audit:Audit dependencies for known vulnerabilities'\n"
       << "        'build:Build Python packages'\n"
       << "        'publish:Upload distributions to an index'\n"
       << "        'venv:Create a virtual environment'\n"
       << "        'pip:Manage pip commands'\n"
       << "        'tool:Run and install tools'\n"
       << "        'python:Manage Python versions'\n"
       << "        'cache:Manage the cache'\n"
       << "        'auth:Manage authentication'\n"
       << "        'workspace:Manage workspace'\n"
       << "        'self:Manage yv itself'\n"
       << "        'generate-shell-completion:Generate shell completions'\n"
       << "        'build-backend:PEP 517 build backend interface'\n"
       << "        'help:Show help'\n"
       << "    )\n"
       << "    _arguments -C $global_opts '1:command:->cmds' '*::arg:->args'\n"
       << "    case $state in\n"
       << "        cmds) _describe 'command' commands ;;\n"
       << "        args)\n"
       << "            case $words[1] in\n"
       << "                pip) _values 'pip subcommand' " << kPipSubs << " ;;\n"
       << "                tool) _values 'tool subcommand' " << kToolSubs << " ;;\n"
       << "                python) _values 'python subcommand' " << kPythonSubs << " ;;\n"
       << "                cache) _values 'cache subcommand' " << kCacheSubs << " ;;\n"
       << "                auth) _values 'auth subcommand' " << kAuthSubs << " ;;\n"
       << "                workspace) _values 'workspace subcommand' " << kWorkspaceSubs << " ;;\n"
       << "                self) _values 'self subcommand' " << kSelfSubs << " ;;\n"
       << "                build-backend) _values 'build-backend subcommand' " << kBuildBackendSubs << " ;;\n"
       << "                generate-shell-completion) _values 'shell' bash zsh fish elvish powershell nushell ;;\n"
       << "            esac\n"
       << "            ;;\n"
       << "    esac\n"
       << "}\n"
       << "compdef _yv yv uv yvx uvx\n";
    return os.str();
}

std::string generate_fish() {
    std::ostringstream os;
    os << "# fish completion for yv/uv\n"
       << "complete -c yv -f\n"
       << "complete -c uv -f\n"
       << "complete -c yvx -f\n"
       << "complete -c uvx -f\n";
    const auto add_root = [&](std::string_view line) {
        for (const char* bin : {"yv", "uv", "yvx", "uvx"}) {
            os << "complete -c " << bin << " " << line << "\n";
        }
    };
    add_root("-s q -l quiet -d 'Use quiet output'");
    add_root("-s v -l verbose -d 'Use verbose output'");
    add_root("-l offline -d 'Run without accessing the network'");
    add_root("-l preview -d 'Enable unstable preview features'");

    for (std::string_view sub : split_comma_list("run,init,add,remove,sync,lock,export,tree,version,format,audit,build,publish,venv,pip,tool,python,cache,auth,workspace,self,generate-shell-completion,build-backend,help")) {
        os << "complete -c yv -n '__fish_use_subcommand' -a '" << sub << "'\n";
        os << "complete -c uv -n '__fish_use_subcommand' -a '" << sub << "'\n";
    }
    os << "complete -c yv -n '__fish_seen_subcommand_from pip' -a '" << kPipSubs << "'\n";
    os << "complete -c yv -n '__fish_seen_subcommand_from tool' -a '" << kToolSubs << "'\n";
    os << "complete -c yv -n '__fish_seen_subcommand_from python' -a '" << kPythonSubs << "'\n";
    os << "complete -c yv -n '__fish_seen_subcommand_from cache' -a '" << kCacheSubs << "'\n";
    os << "complete -c yv -n '__fish_seen_subcommand_from auth' -a '" << kAuthSubs << "'\n";
    os << "complete -c yv -n '__fish_seen_subcommand_from workspace' -a '" << kWorkspaceSubs << "'\n";
    os << "complete -c yv -n '__fish_seen_subcommand_from self' -a '" << kSelfSubs << "'\n";
    os << "complete -c yv -n '__fish_seen_subcommand_from build-backend' -a '" << kBuildBackendSubs << "'\n";
    os << "complete -c yv -n '__fish_seen_subcommand_from generate-shell-completion' -a 'bash zsh fish elvish powershell nushell'\n";
    return os.str();
}

std::string generate_elvish() {
    std::ostringstream os;
    os << "use builtin;\n"
       << "set edit:completion:arg-completer[yv] = {|@words|\n"
       << "    if (== (count $words) 2) {\n"
       << "        put " << kTopCommands << "\n"
       << "    } else if (== $words[1] pip) {\n"
       << "        put " << kPipSubs << "\n"
       << "    } else if (== $words[1] tool) {\n"
       << "        put " << kToolSubs << "\n"
       << "    } else if (== $words[1] python) {\n"
       << "        put " << kPythonSubs << "\n"
       << "    } else if (== $words[1] cache) {\n"
       << "        put " << kCacheSubs << "\n"
       << "    } else if (== $words[1] auth) {\n"
       << "        put " << kAuthSubs << "\n"
       << "    } else if (== $words[1] workspace) {\n"
       << "        put " << kWorkspaceSubs << "\n"
       << "    } else if (== $words[1] self) {\n"
       << "        put " << kSelfSubs << "\n"
       << "    }\n"
       << "}\n";
    return os.str();
}

std::string generate_powershell() {
    std::ostringstream os;
    os << "Register-ArgumentCompleter -Native -CommandName 'yv','uv','yvx','uvx' -ScriptBlock {\n"
       << "    param($wordToComplete, $commandAst, $cursorPosition)\n"
       << "    $top = '" << kTopCommands << "'.Split(' ')\n"
       << "    $pip = '" << kPipSubs << "'.Split(' ')\n"
       << "    $tool = '" << kToolSubs << "'.Split(' ')\n"
       << "    $python = '" << kPythonSubs << "'.Split(' ')\n"
       << "    $cache = '" << kCacheSubs << "'.Split(' ')\n"
       << "    $candidates = if ($commandAst.CommandElements.Count -le 2) { $top } else { $top }\n"
       << "    $first = if ($commandAst.CommandElements.Count -ge 2) { $commandAst.CommandElements[1].Value } else { '' }\n"
       << "    switch ($first) {\n"
       << "        'pip' { $candidates = $pip }\n"
       << "        'tool' { $candidates = $tool }\n"
       << "        'python' { $candidates = $python }\n"
       << "        'cache' { $candidates = $cache }\n"
       << "    }\n"
       << "    $candidates | Where-Object { $_ -like \"$wordToComplete*\" } | ForEach-Object {\n"
       << "        [System.Management.Automation.CompletionResult]::new($_, $_, 'ParameterValue', $_)\n"
       << "    }\n"
       << "}\n";
    return os.str();
}

std::string generate_nushell() {
    std::ostringstream os;
    os << "export extern \"yv\" [\n"
       << "    --quiet(-q)\n"
       << "    --verbose(-v)\n"
       << "    --color: string\n"
       << "    --offline\n"
       << "    --preview\n"
       << "    --help(-h)\n"
       << "    --version(-V)\n"
       << "]\n"
       << "def \"nu-complete yv subcommands\" [] {\n"
       << "    [" << kTopCommands << "] | each {|c| { value: $c } }\n"
       << "}\n"
       << "def \"nu-complete yv nested\" [group: string] {\n"
       << "    match $group {\n"
       << "        \"pip\" => { [" << kPipSubs << "] | each {|c| { value: $c } } }\n"
       << "        \"tool\" => { [" << kToolSubs << "] | each {|c| { value: $c } } }\n"
       << "        \"python\" => { [" << kPythonSubs << "] | each {|c| { value: $c } } }\n"
       << "        \"cache\" => { [" << kCacheSubs << "] | each {|c| { value: $c } } }\n"
       << "        \"auth\" => { [" << kAuthSubs << "] | each {|c| { value: $c } } }\n"
       << "        \"workspace\" => { [" << kWorkspaceSubs << "] | each {|c| { value: $c } } }\n"
       << "        \"self\" => { [" << kSelfSubs << "] | each {|c| { value: $c } } }\n"
       << "        _ => { [] }\n"
       << "    }\n"
       << "}\n";
    return os.str();
}

}  // namespace

std::string generate_shell_completion(ShellKind shell) {
    switch (shell) {
        case ShellKind::Bash: return generate_bash();
        case ShellKind::Zsh: return generate_zsh();
        case ShellKind::Fish: return generate_fish();
        case ShellKind::Elvish: return generate_elvish();
        case ShellKind::PowerShell: return generate_powershell();
        case ShellKind::NuShell: return generate_nushell();
    }
    return generate_bash();
}

}  // namespace yv::cli
