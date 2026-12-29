#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace yv::windows_util {

/// Ошибка установки консольного обработчика управления (аналог CtrlHandlerError из uv-windows).
struct CtrlHandlerError {
    int code{0};

    std::string to_string() const {
        return "failed to set console control handler (os error " + std::to_string(code) + ")";
    }
};

/// Ошибка работы с Windows Job Object (аналог JobError из uv-windows).
struct JobError {
    int code{0};

    std::string to_string() const {
        return "job object error (os error " + std::to_string(code) + ")";
    }
};

/// Определить, запущен ли процесс под Wine (кэшируется после первого вызова).
bool is_wine();

/// Установить консольный Ctrl-обработчик, игнорирующий Ctrl+C/Ctrl+Break в обёртке.
bool install_ctrl_handler(CtrlHandlerError* err = nullptr);

/// Установить обработчик необработанных исключений Windows.
void install_unhandled_exception_handler();

/// RAII-обёртка над Windows Job Object для управления дочерними процессами.
class Job {
public:
    Job();
    ~Job();

    Job(const Job&) = delete;
    Job& operator=(const Job&) = delete;
    Job(Job&& other) noexcept;
    Job& operator=(Job&& other) noexcept;

    /// Назначить процесс в Job Object.
    bool assign_process(void* process_handle, JobError* err = nullptr);

    /// Принудительно завершить все процессы в Job Object.
    bool terminate(uint32_t exit_code = 1);

    /// Проверка активности корректно созданного Job.
    bool valid() const noexcept { return valid_; }

private:
    bool valid_{false};
    void* handle_{nullptr};
};

/// Подготовить GUI-поток для дочернего процесса (Windows).
bool ensure_gui_thread();

/// Запуск дочернего процесса Windows с наследованием/перенаправлением (заглушка/позиционный хелпер).
std::vector<std::string> spawn_child_args(const std::filesystem::path& program,
                                          const std::vector<std::string>& args);

/// Добавить каталог в начало PATH (Windows-разделитель ';').
std::string prepend_path(const std::string& current_path, const std::filesystem::path& dir);

/// Раскрыть переменные окружения Windows вида %VAR% в строке.
std::string expand_env_vars(std::string_view input);

} // namespace yv::windows_util
