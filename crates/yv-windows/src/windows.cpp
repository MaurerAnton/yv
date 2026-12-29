#include "yv/windows.hpp"

#include <cstdlib>
#include <mutex>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace yv::windows_util {

namespace {

#ifdef _WIN32
BOOL WINAPI ignore_ctrl_handler(DWORD /*ctrl_type*/) {
    return TRUE;
}

bool detect_wine_impl() {
    HMODULE ntdll = nullptr;
    if (!::GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_PIN, "ntdll.dll", &ntdll)) {
        return false;
    }
    return ::GetProcAddress(ntdll, "wine_get_version") != nullptr;
}
#endif

} // anonymous namespace

bool is_wine() {
    static const bool detected = []() -> bool {
#ifdef _WIN32
        return detect_wine_impl();
#else
        return false;
#endif
    }();
    return detected;
}

bool install_ctrl_handler(CtrlHandlerError* err) {
#ifdef _WIN32
    if (!::SetConsoleCtrlHandler(ignore_ctrl_handler, TRUE)) {
        if (err) {
            err->code = static_cast<int>(::GetLastError());
        }
        return false;
    }
    return true;
#else
    if (err) {
        err->code = 0;
    }
    return true;
#endif
}

void install_unhandled_exception_handler() {
#ifdef _WIN32
    ::SetUnhandledExceptionFilter(nullptr);
#endif
}

Job::Job() {
#ifdef _WIN32
    handle_ = ::CreateJobObjectW(nullptr, nullptr);
    valid_ = (handle_ != nullptr);
#endif
}

Job::~Job() {
#ifdef _WIN32
    if (handle_) {
        ::CloseHandle(static_cast<HANDLE>(handle_));
        handle_ = nullptr;
    }
#endif
    valid_ = false;
}

Job::Job(Job&& other) noexcept
    : valid_(other.valid_), handle_(other.handle_) {
    other.valid_ = false;
    other.handle_ = nullptr;
}

Job& Job::operator=(Job&& other) noexcept {
    if (this != &other) {
#ifdef _WIN32
        if (handle_) {
            ::CloseHandle(static_cast<HANDLE>(handle_));
        }
#endif
        valid_ = other.valid_;
        handle_ = other.handle_;
        other.valid_ = false;
        other.handle_ = nullptr;
    }
    return *this;
}

bool Job::assign_process(void* process_handle, JobError* err) {
#ifdef _WIN32
    if (!valid_ || !handle_ || !process_handle) {
        if (err) err->code = ERROR_INVALID_HANDLE;
        return false;
    }
    if (!::AssignProcessToJobObject(static_cast<HANDLE>(handle_),
                                    static_cast<HANDLE>(process_handle))) {
        if (err) err->code = static_cast<int>(::GetLastError());
        return false;
    }
    return true;
#else
    (void)process_handle;
    if (err) err->code = 0;
    return false;
#endif
}

bool Job::terminate(uint32_t exit_code) {
#ifdef _WIN32
    if (!valid_ || !handle_) {
        return false;
    }
    return ::TerminateJobObject(static_cast<HANDLE>(handle_), exit_code) != 0;
#else
    (void)exit_code;
    return false;
#endif
}

bool ensure_gui_thread() {
#ifdef _WIN32
    ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
#endif
    return true;
}

std::vector<std::string> spawn_child_args(const std::filesystem::path& program,
                                          const std::vector<std::string>& args) {
    std::vector<std::string> out;
    out.reserve(args.size() + 1);
    out.push_back(program.string());
    out.insert(out.end(), args.begin(), args.end());
    return out;
}

std::string prepend_path(const std::string& current_path, const std::filesystem::path& dir) {
    std::string prefix = dir.string();
    if (current_path.empty()) {
        return prefix;
    }
#ifdef _WIN32
    constexpr char sep = ';';
#else
    constexpr char sep = ':';
#endif
    return prefix + sep + current_path;
}

std::string expand_env_vars(std::string_view input) {
    std::string result;
    result.reserve(input.size());
    std::size_t i = 0;
    while (i < input.size()) {
        if (input[i] == '%') {
            std::size_t end = input.find('%', i + 1);
            if (end != std::string_view::npos && end > i + 1) {
                std::string var_name(input.substr(i + 1, end - i - 1));
                const char* val = std::getenv(var_name.c_str());
                if (val) {
                    result += val;
                } else {
                    result.append(input.substr(i, end - i + 1));
                }
                i = end + 1;
                continue;
            }
        }
        result.push_back(input[i]);
        ++i;
    }
    return result;
}

} // namespace yv::windows_util
