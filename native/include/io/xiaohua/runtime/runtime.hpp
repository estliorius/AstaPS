#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace io::xiaohua::runtime {

using Clock = std::chrono::steady_clock;
using Action = std::function<void()>;

enum class Phase { fresh, starting, ready, stopping, stopped, failed };
[[nodiscard]] std::string_view phase_name(Phase phase) noexcept;

// Producers stop before consumers. Hooks in one group run in reverse acquisition order.
enum class Order { monitors, ingress, scheduled_work, extensions, services, workers, writers, storage };

struct Cleanup {
    Order order;
    Action action;
};

struct Step {
    std::string name;
    Action start;
    std::vector<Cleanup> rollback{};
};

struct Timing {
    std::string step;
    std::int64_t millis;
};

struct LifecycleSnapshot {
    Phase phase = Phase::fresh;
    std::string step;
    std::vector<Timing> timings;
    std::size_t cleanup_failures = 0;
};

// One start attempt. Callback targets must outlive stop(), which the destructor
// also invokes. Observations never wait for a startup step or cleanup to finish.
class Lifecycle {
public:
    Lifecycle();
    ~Lifecycle();
    Lifecycle(const Lifecycle&) = delete;
    Lifecycle& operator=(const Lifecycle&) = delete;

    // Hooks are armed BEFORE their step starts, so they must tolerate partial
    // initialization. Rethrows the original startup error after rollback. A stop
    // request during startup causes rollback and a false return.
    bool start(std::vector<Step> steps);
    void request_stop();

    // Wait for another owner, then drain. A timeout limits only the wait for
    // ownership. False on timeout or recursive stop. The owner reports the
    // first cleanup exception after trying all remaining hooks.
    bool stop();
    bool stop(std::chrono::milliseconds timeout);

    [[nodiscard]] bool stop_requested() const;
    [[nodiscard]] bool ready() const;
    [[nodiscard]] bool live() const;
    [[nodiscard]] LifecycleSnapshot snapshot() const;

private:
    struct State;
    std::unique_ptr<State> state_;
};

using TaskId = std::uint64_t;

struct SchedulerSnapshot {
    std::size_t pending = 0;
    bool running = false;
    bool closed = false;
    std::uint64_t completed = 0;
    std::uint64_t failed = 0;
    std::uint64_t cancelled = 0;
};

// Driven by the server loop. Tasks run serially on the caller of run_due().
// Registration from any thread, including a callback, enters a future batch.
class Scheduler {
public:
    Scheduler();
    ~Scheduler();
    Scheduler(const Scheduler&) = delete;
    Scheduler& operator=(const Scheduler&) = delete;

    // IDs are local to this scheduler. A recurring task first runs after one
    // period, skips missed periods and keeps its original cadence.
    TaskId after(std::chrono::milliseconds delay, Action action);
    TaskId every(std::chrono::milliseconds period, Action action);

    // Recursive/overlapping runs are ignored. A throwing callback counts as a
    // failed completion without interrupting the batch or cancelling a recurrence.
    std::size_t run_due(Clock::time_point now = Clock::now());

    // Neither method waits for a claimed callback. close() also rejects new work.
    bool cancel(TaskId id);
    void close();
    [[nodiscard]] SchedulerSnapshot snapshot() const;

private:
    struct State;
    std::shared_ptr<State> state_;
};

struct PoolSnapshot {
    std::size_t workers = 0;
    std::size_t capacity = 0;
    std::size_t active = 0;
    std::size_t queued = 0;
    std::size_t high_water = 0;
    bool accepting = true;
    std::uint64_t accepted = 0;
    std::uint64_t completed = 0; // Includes failed jobs.
    std::uint64_t failed = 0;
    std::uint64_t rejected = 0;
    std::int64_t average_us = 0;
    std::int64_t max_us = 0;
    std::int64_t max_wait_us = 0;
};

// Capacity covers all waiting jobs, including ordered successors, excluding
// active jobs. Independent keys can run concurrently on any available worker.
class WorkPool {
public:
    WorkPool(std::size_t workers, std::size_t capacity);
    ~WorkPool();
    WorkPool(const WorkPool&) = delete;
    WorkPool& operator=(const WorkPool&) = delete;

    // Never blocks waiting for capacity. Returns false on overload or shutdown.
    // Jobs for one key execute in admission order without overlap, even on error.
    [[nodiscard]] bool submit(Action action);
    [[nodiscard]] bool submit_ordered(std::uint64_t key, Action action);
    [[nodiscard]] PoolSnapshot snapshot() const;

    // Stop admission and drain accepted work. External callers also join all
    // threads. From a worker this only initiates shutdown, avoiding a self-join.
    void shutdown();

private:
    struct State;
    std::shared_ptr<State> state_;
};

struct TickSnapshot {
    std::uint64_t completed = 0;
    std::uint64_t overruns = 0;
    std::int64_t uptime_ms = 0;
    std::int64_t age_ms = -1;
    std::int64_t last_us = -1;
    std::int64_t max_us = -1;
    std::int64_t average_us = -1;
    bool stalled = false;

    [[nodiscard]] bool ready() const noexcept { return completed != 0 && !stalled; }
};

// One monitor per loop. A first tick has 120s of startup grace. Later ticks
// stall after the greater of 30s and ten configured periods.
class TickMonitor {
public:
    explicit TickMonitor(std::chrono::milliseconds period, Clock::time_point start = Clock::now());
    void record(Clock::time_point begin, Clock::time_point end = Clock::now());
    [[nodiscard]] TickSnapshot snapshot(Clock::time_point now = Clock::now()) const;

private:
    const std::chrono::milliseconds period_;
    const Clock::time_point start_;
    mutable std::mutex mutex_;
    Clock::time_point last_{};
    TickSnapshot stats_;
    long double total_us_ = 0;
};

} // namespace io::xiaohua::runtime
