#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <queue>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace yv::threads {

/// Минимальный размер стека потока (1 MiB), аналог UV_MIN_STACK_SIZE.
inline constexpr std::size_t MIN_STACK_SIZE = 1 * 1024 * 1024;

/// Размер стека потоков по умолчанию (4 MiB), аналог UV_DEFAULT_STACK_SIZE.
inline constexpr std::size_t DEFAULT_STACK_SIZE = 4 * 1024 * 1024;

/// Глобальный параметр числа потоков (0 = автоопределение через hardware_concurrency / UV_CONCURRENT_*).
extern std::atomic<std::size_t> RAYON_PARALLELISM;

/// Вернуть минимальный допустимый размер стека потоков (совместимость с uv-threads).
/// Читает UV_STACK_SIZE, YV_STACK_SIZE, RUST_MIN_STACK; если меньше MIN_STACK_SIZE — возвращает DEFAULT_STACK_SIZE.
std::size_t min_stack_size();

/// Определить число потоков по умолчанию с учётом UV_CONCURRENT_*/YV_CONCURRENT_* и hardware_concurrency().
std::size_t default_concurrency();

/// Проверить, может ли вызывающий код использовать несколько воркеров (аналог has_rayon_workers).
bool has_rayon_workers();

/// Лениво инициализировать глобальный пул потоков один раз (аналог initialize_rayon_once).
void initialize_rayon_once();

/// Конфигурация пула потоков.
struct ThreadPoolOptions {
    /// Количество рабочих потоков (0 = автоопределение).
    std::size_t num_threads{0};
    /// Размер стека потоков в байтах (0 = min_stack_size()).
    std::size_t stack_size{0};
};

/// Многопоточный пул воркеров с очередью задач, future-отправкой и parallel_for.
class ThreadPool {
public:
    explicit ThreadPool(ThreadPoolOptions opts = {});
    ~ThreadPool();

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    /// Отправить задачу в пул и получить std::future с результатом.
    template <typename F, typename... Args>
    auto submit(F&& f, Args&&... args) -> std::future<std::invoke_result_t<F, Args...>> {
        using ReturnType = std::invoke_result_t<F, Args...>;
        auto task = std::make_shared<std::packaged_task<ReturnType()>>(
            [fn = std::forward<F>(f), ... captured_args = std::forward<Args>(args)]() mutable -> ReturnType {
                return std::invoke(std::move(fn), std::move(captured_args)...);
            }
        );
        std::future<ReturnType> fut = task->get_future();
        enqueue([task]() { (*task)(); });
        return fut;
    }

    /// Распараллелить выполнение функции `fn(index)` для индексов [begin, end).
    template <typename F>
    void parallel_for(std::size_t begin, std::size_t end, F&& fn) {
        if (begin >= end) {
            return;
        }
        const std::size_t total = end - begin;
        const std::size_t workers = std::max<std::size_t>(1, std::min(worker_count_, total));
        if (workers <= 1) {
            for (std::size_t i = begin; i < end; ++i) {
                fn(i);
            }
            return;
        }

        std::atomic<std::size_t> next_index{begin};
        std::atomic<std::size_t> remaining{workers};
        std::mutex done_mtx;
        std::condition_variable done_cv;
        std::atomic<bool> first_error{false};
        std::exception_ptr err_ptr;
        std::mutex err_mtx;

        const auto worker_fn = [&]() {
            try {
                while (!first_error.load(std::memory_order_relaxed)) {
                    std::size_t idx = next_index.fetch_add(1, std::memory_order_relaxed);
                    if (idx >= end) {
                        break;
                    }
                    fn(idx);
                }
            } catch (...) {
                std::lock_guard<std::mutex> lk(err_mtx);
                if (!err_ptr) {
                    err_ptr = std::current_exception();
                }
                first_error.store(true, std::memory_order_release);
            }
            if (remaining.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                std::lock_guard<std::mutex> lk(done_mtx);
                done_cv.notify_all();
            }
        };

        for (std::size_t w = 0; w < workers; ++w) {
            enqueue(worker_fn);
        }

        {
            std::unique_lock<std::mutex> lk(done_mtx);
            done_cv.wait(lk, [&]() { return remaining.load(std::memory_order_acquire) == 0; });
        }

        if (err_ptr) {
            std::rethrow_exception(err_ptr);
        }
    }

    /// Распараллелить выполнение функции для элементов контейнера.
    template <typename Container, typename F>
    void parallel_for_each(Container& items, F&& fn) {
        parallel_for(0, items.size(), [&](std::size_t i) { fn(items[i]); });
    }

    /// Количество рабочих потоков.
    std::size_t worker_count() const noexcept { return worker_count_; }

    /// Размер стека потоков.
    std::size_t stack_size() const noexcept { return stack_size_; }

    /// Текущее число задач в очереди.
    std::size_t pending_tasks() const;

    /// Остановить пул и дождаться завершения потоков.
    void shutdown();

private:
    void enqueue(std::function<void()> task);
    void worker_loop();

    ThreadPoolOptions opts_;
    std::size_t worker_count_{1};
    std::size_t stack_size_{DEFAULT_STACK_SIZE};

    std::vector<std::thread> threads_;
    std::queue<std::function<void()>> tasks_;
    mutable std::mutex mtx_;
    std::condition_variable cv_;
    std::atomic<bool> stop_{false};
    bool started_{false};
};

/// Глобальный пул потоков (ленивая инициализация).
ThreadPool& global_thread_pool();

/// Удобная обёртка parallel_for над глобальным пулом.
template <typename F>
inline void parallel_for(std::size_t begin, std::size_t end, F&& fn) {
    if (begin >= end) return;
    if (has_rayon_workers()) {
        global_thread_pool().parallel_for(begin, end, std::forward<F>(fn));
    } else {
        for (std::size_t i = begin; i < end; ++i) {
            fn(i);
        }
    }
}

} // namespace yv::threads
