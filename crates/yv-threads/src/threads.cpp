#include "yv/threads.hpp"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

namespace yv::threads {

std::atomic<std::size_t> RAYON_PARALLELISM{0};

namespace {

bool parse_size_env(const char* name, std::size_t& out) {
    const char* val = std::getenv(name);
    if (!val || *val == '\0') {
        return false;
    }
    std::size_t parsed = 0;
    const char* end = val + std::strlen(val);
    auto res = std::from_chars(val, end, parsed);
    if (res.ec == std::errc{} && res.ptr == end && parsed > 0) {
        out = parsed;
        return true;
    }
    return false;
}

std::atomic<bool> g_pool_initialized{false};
std::atomic<std::size_t> g_pool_workers{1};

} // anonymous namespace

std::size_t min_stack_size() {
    std::size_t stack_size = DEFAULT_STACK_SIZE;
    if (!parse_size_env("UV_STACK_SIZE", stack_size) &&
        !parse_size_env("YV_STACK_SIZE", stack_size) &&
        !parse_size_env("RUST_MIN_STACK", stack_size)) {
        stack_size = DEFAULT_STACK_SIZE;
    }

    if (stack_size < MIN_STACK_SIZE) {
        return DEFAULT_STACK_SIZE;
    }
    return stack_size;
}

std::size_t default_concurrency() {
    // Проверка переменных окружения UV_CONCURRENT_* / YV_CONCURRENT_* (в порядке приоритета).
    static constexpr const char* env_names[] = {
        "UV_CONCURRENT_DOWNLOADS",
        "YV_CONCURRENT_DOWNLOADS",
        "UV_CONCURRENT_INSTALLS",
        "YV_CONCURRENT_INSTALLS",
        "UV_CONCURRENT_BUILDS",
        "YV_CONCURRENT_BUILDS",
        "UV_CONCURRENT_JOBS",
        "YV_CONCURRENT_JOBS",
    };
    for (const char* name : env_names) {
        std::size_t val = 0;
        if (parse_size_env(name, val)) {
            return val;
        }
    }

    std::size_t hw = static_cast<std::size_t>(std::thread::hardware_concurrency());
    return hw > 0 ? hw : 1;
}

bool has_rayon_workers() {
    if (!g_pool_initialized.load(std::memory_order_acquire)) {
        return false;
    }
    return g_pool_workers.load(std::memory_order_relaxed) > 1;
}

void initialize_rayon_once() {
    bool expected = false;
    if (!g_pool_initialized.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        return;
    }
    auto& pool = global_thread_pool();
    g_pool_workers.store(pool.worker_count(), std::memory_order_relaxed);
}

ThreadPool::ThreadPool(ThreadPoolOptions opts)
    : opts_(opts) {
    std::size_t desired = opts_.num_threads;
    if (desired == 0) {
        desired = RAYON_PARALLELISM.load(std::memory_order_relaxed);
    }
    if (desired == 0) {
        desired = default_concurrency();
    }
    worker_count_ = std::max<std::size_t>(1, desired);
    stack_size_ = opts_.stack_size >= MIN_STACK_SIZE ? opts_.stack_size : min_stack_size();

    started_ = true;
    threads_.reserve(worker_count_);
    for (std::size_t i = 0; i < worker_count_; ++i) {
        threads_.emplace_back([this]() { worker_loop(); });
    }
}

ThreadPool::~ThreadPool() {
    shutdown();
}

void ThreadPool::enqueue(std::function<void()> task) {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (stop_.load(std::memory_order_acquire)) {
            throw std::runtime_error("ThreadPool is stopped");
        }
        tasks_.push(std::move(task));
    }
    cv_.notify_one();
}

void ThreadPool::worker_loop() {
    while (true) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lk(mtx_);
            cv_.wait(lk, [this]() {
                return stop_.load(std::memory_order_acquire) || !tasks_.empty();
            });
            if (stop_.load(std::memory_order_acquire) && tasks_.empty()) {
                return;
            }
            task = std::move(tasks_.front());
            tasks_.pop();
        }
        if (task) {
            task();
        }
    }
}

std::size_t ThreadPool::pending_tasks() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return tasks_.size();
}

void ThreadPool::shutdown() {
    if (!started_) {
        return;
    }
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (stop_.load(std::memory_order_acquire)) {
            return;
        }
        stop_.store(true, std::memory_order_release);
    }
    cv_.notify_all();
    for (auto& t : threads_) {
        if (t.joinable()) {
            t.join();
        }
    }
    threads_.clear();
    started_ = false;
}

ThreadPool& global_thread_pool() {
    static ThreadPool pool;
    return pool;
}

} // namespace yv::threads
