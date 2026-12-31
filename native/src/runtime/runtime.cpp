#include "io/xiaohua/runtime/runtime.hpp"

#include <algorithm>
#include <array>
#include <condition_variable>
#include <exception>
#include <list>
#include <map>
#include <optional>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace io::xiaohua::runtime {
namespace {
using namespace std::chrono;

Clock::duration elapsed(Clock::time_point begin, Clock::time_point end) noexcept {
    if (begin >= end) return Clock::duration::zero();
    if (begin < Clock::time_point{} && end > begin + Clock::duration::max()) {
        return Clock::duration::max();
    }
    return end - begin;
}

std::int64_t micros(Clock::time_point begin, Clock::time_point end) noexcept {
    return duration_cast<microseconds>(elapsed(begin, end)).count();
}

std::int64_t millis(Clock::time_point begin, Clock::time_point end) noexcept {
    return duration_cast<milliseconds>(elapsed(begin, end)).count();
}

constexpr std::size_t index(Order order) noexcept {
    return static_cast<std::size_t>(order);
}
} // namespace

std::string_view phase_name(Phase phase) noexcept {
    switch (phase) {
        case Phase::fresh: return "NEW";
        case Phase::starting: return "STARTING";
        case Phase::ready: return "READY";
        case Phase::stopping: return "STOPPING";
        case Phase::stopped: return "STOPPED";
        case Phase::failed: return "FAILED";
    }
    return "UNKNOWN";
}

struct Lifecycle::State {
    std::mutex mutex;
    std::condition_variable released;
    std::thread::id owner;
    LifecycleSnapshot current;
    bool stopping = false;

    // Only the transition owner touches the hooks. No lock spans a callback.
    std::array<std::vector<Action>, index(Order::storage) + 1> hooks;

    void request_locked() {
        stopping = true;
        if (current.phase == Phase::starting || current.phase == Phase::ready) {
            current.phase = Phase::stopping;
        }
    }

    void finish_locked(Phase phase) {
        current.phase = phase;
        owner = {};
        released.notify_all();
    }

    void drain(std::exception_ptr failure = {}) {
        {
            std::lock_guard lock(mutex);
            request_locked();
            current.phase = Phase::stopping;
        }
        std::size_t errors = 0;
        for (auto& group : hooks) {
            while (!group.empty()) {
                auto action = std::move(group.back());
                group.pop_back();
                try {
                    action();
                } catch (...) {
                    ++errors;
                    if (!failure) failure = std::current_exception();
                }
            }
        }
        {
            std::lock_guard lock(mutex);
            current.cleanup_failures = errors;
            finish_locked(failure ? Phase::failed : Phase::stopped);
        }
        if (failure) std::rethrow_exception(failure);
    }
};

Lifecycle::Lifecycle() : state_(std::make_unique<State>()) {}

Lifecycle::~Lifecycle() {
    try {
        stop();
    } catch (...) {
        // Explicit stop() is the reporting path. All hooks have been attempted.
    }
}

bool Lifecycle::start(std::vector<Step> steps) {
    auto& s = *state_;
    std::unordered_set<std::string_view> names;
    std::array<std::size_t, index(Order::storage) + 1> counts{};
    for (const auto& step : steps) {
        if (step.name.find_first_not_of(" \t\r\n\v\f") == std::string::npos || !step.start) {
            throw std::invalid_argument("Missing startup step name or action");
        }
        if (!names.insert(step.name).second) {
            throw std::invalid_argument("Duplicate startup step " + step.name);
        }
        for (const auto& hook : step.rollback) {
            if (!hook.action || index(hook.order) >= counts.size()) {
                throw std::invalid_argument("Invalid cleanup for " + step.name);
            }
            ++counts[index(hook.order)];
        }
    }
    {
        std::lock_guard lock(s.mutex);
        if (s.current.phase != Phase::fresh || s.owner != std::thread::id{}) {
            throw std::logic_error("Server lifecycle already used");
        }
        // Preallocate before the first side effect so arming rollback cannot fail.
        for (std::size_t i = 0; i < counts.size(); ++i) s.hooks[i].reserve(counts[i]);
        s.current.timings.reserve(steps.size());
        s.owner = std::this_thread::get_id();
        s.current.phase = s.stopping ? Phase::stopping : Phase::starting;
    }

    std::exception_ptr failure;
    try {
        for (auto& step : steps) {
            {
                std::lock_guard lock(s.mutex);
                if (s.stopping) break;
                s.current.step = step.name;
            }
            for (auto& hook : step.rollback) {
                s.hooks[index(hook.order)].push_back(std::move(hook.action));
            }
            const auto begin = Clock::now();
            step.start();
            const auto duration = millis(begin, Clock::now());
            std::lock_guard lock(s.mutex);
            s.current.timings.push_back({std::move(s.current.step), duration});
            s.current.step.clear();
        }
        std::lock_guard lock(s.mutex);
        if (!s.stopping) {
            s.finish_locked(Phase::ready);
            return true;
        }
    } catch (...) {
        failure = std::current_exception();
    }
    s.drain(failure);
    return false;
}

void Lifecycle::request_stop() {
    std::lock_guard lock(state_->mutex);
    state_->request_locked();
}

bool Lifecycle::stop() {
    return stop(std::chrono::milliseconds::max());
}

bool Lifecycle::stop(std::chrono::milliseconds timeout) {
    using namespace std::chrono;
    if (timeout < 0ms) throw std::invalid_argument("Negative stop timeout");
    auto& s = *state_;
    {
        std::unique_lock lock(s.mutex);
        s.request_locked();
        if (s.owner == std::this_thread::get_id()) return false;
        const auto free = [&] { return s.owner == std::thread::id{}; };
        if (timeout >= duration_cast<milliseconds>(elapsed(Clock::now(), Clock::time_point::max()))) {
            s.released.wait(lock, free);
        } else if (!s.released.wait_for(lock, timeout, free)) {
            return false;
        }
        if (s.current.phase == Phase::failed || s.current.phase == Phase::stopped) return true;
        s.owner = std::this_thread::get_id();
        s.current.phase = Phase::stopping;
    }
    s.drain();
    return true;
}

bool Lifecycle::stop_requested() const {
    std::lock_guard lock(state_->mutex);
    return state_->stopping;
}

bool Lifecycle::ready() const {
    std::lock_guard lock(state_->mutex);
    return state_->current.phase == Phase::ready;
}

bool Lifecycle::live() const {
    std::lock_guard lock(state_->mutex);
    const auto phase = state_->current.phase;
    return phase == Phase::starting || phase == Phase::ready;
}

LifecycleSnapshot Lifecycle::snapshot() const {
    std::lock_guard lock(state_->mutex);
    return state_->current;
}

struct Scheduler::State {
    struct Timer {
        Clock::duration period;
        Action action;
    };

    using Key = std::pair<Clock::time_point, TaskId>;
    using Queue = std::map<Key, std::shared_ptr<Timer>>;

    std::mutex mutex;
    Queue queue;
    std::unordered_map<TaskId, Clock::time_point> deadlines;
    TaskId next = 1;
    SchedulerSnapshot stats;

    TaskId add(std::chrono::milliseconds delay, bool repeat, Action action) {
        using namespace std::chrono;
        if (!action || delay < 0ms || (repeat && delay == 0ms)) {
            throw std::invalid_argument("Invalid timer delay, period or action");
        }
        const auto now = Clock::now();
        if (delay > duration_cast<milliseconds>(elapsed(now, Clock::time_point::max()))) {
            throw std::overflow_error("Timer deadline out of range");
        }
        const auto interval = ceil<Clock::duration>(delay);
        const auto deadline = now + interval;
        auto timer = std::make_shared<Timer>(repeat ? interval : Clock::duration::zero(), std::move(action));

        std::lock_guard lock(mutex);
        if (stats.closed) throw std::logic_error("Scheduler closed");
        if (next == 0) throw std::overflow_error("Timer IDs exhausted");
        const auto id = next++;
        deadlines.emplace(id, deadline);
        try {
            queue.emplace(Key{deadline, id}, timer);
        } catch (...) {
            deadlines.erase(id);
            throw;
        }
        return id;
    }

    // Claim one callback immediately before execution. Cancellation can still
    // remove a later task in the same batch. Reuse the map node on recurrence.
    std::shared_ptr<Timer> claim(Key key, Clock::time_point now) {
        std::lock_guard lock(mutex);
        auto node = queue.extract(key);
        if (node.empty()) return {};
        auto timer = node.mapped();
        if (timer->period > Clock::duration::zero()) {
            const auto delay = timer->period - elapsed(key.first, now) % timer->period;
            if (now <= Clock::time_point::max() - delay) {
                node.key().first = now + delay;
                deadlines.at(key.second) = node.key().first;
                queue.insert(std::move(node));
                return timer;
            }
        }
        deadlines.erase(key.second);
        return timer;
    }
};

Scheduler::Scheduler() : state_(std::make_shared<State>()) {}
Scheduler::~Scheduler() { close(); }

TaskId Scheduler::after(std::chrono::milliseconds delay, Action action) {
    return state_->add(delay, false, std::move(action));
}

TaskId Scheduler::every(std::chrono::milliseconds period, Action action) {
    return state_->add(period, true, std::move(action));
}

std::size_t Scheduler::run_due(Clock::time_point now) {
    // A callback may close or release its owner. Keep the batch state alive.
    auto s = state_;
    std::vector<State::Key> batch;
    {
        std::lock_guard lock(s->mutex);
        if (s->stats.running || s->stats.closed) return 0;
        for (const auto& entry : s->queue) {
            if (entry.first.first > now) break;
            batch.push_back(entry.first);
        }
        if (batch.empty()) return 0;
        s->stats.running = true;
    }

    std::size_t completed = 0;
    std::size_t failed = 0;
    for (const auto& key : batch) {
        if (auto timer = s->claim(key, now)) {
            try {
                timer->action();
            } catch (...) {
                ++failed;
            }
            ++completed;
        }
    }
    {
        std::lock_guard lock(s->mutex);
        s->stats.completed += completed;
        s->stats.failed += failed;
        s->stats.running = false;
    }
    return completed;
}

bool Scheduler::cancel(TaskId id) {
    // Destroy captured objects outside the lock, including on self-cancellation.
    State::Queue::node_type removed;
    std::lock_guard lock(state_->mutex);
    const auto it = state_->deadlines.find(id);
    if (it == state_->deadlines.end()) return false;
    removed = state_->queue.extract({it->second, id});
    state_->deadlines.erase(it);
    ++state_->stats.cancelled;
    return true;
}

void Scheduler::close() {
    State::Queue removed;
    std::lock_guard lock(state_->mutex);
    state_->stats.closed = true;
    state_->stats.cancelled += state_->queue.size();
    state_->queue.swap(removed);
    state_->deadlines.clear();
}

SchedulerSnapshot Scheduler::snapshot() const {
    std::lock_guard lock(state_->mutex);
    auto stats = state_->stats;
    stats.pending = state_->queue.size();
    return stats;
}

struct WorkPool::State {
    struct Job {
        std::optional<std::uint64_t> key;
        Action action;
        Clock::time_point queued_at;
    };
    using Queue = std::list<Job>;

    std::mutex mutex;
    std::condition_variable available;
    Queue ready;
    // An entry means one job with this key is either ready or running. Its
    // successors become runnable one at a time, without occupying idle workers.
    std::unordered_map<std::uint64_t, Queue> successors;
    PoolSnapshot stats;
    long double total_us = 0;

    std::mutex join_mutex;
    std::vector<std::thread> threads;
    inline static thread_local const State* worker = nullptr;

    ~State() {
        // Normally shutdown() already joined everything. If a job released the
        // pool's last owner, the last exiting worker releases this state itself.
        // Only then can the thread handles be discarded without a self-join.
        for (auto& thread : threads) {
            if (thread.joinable()) thread.detach();
        }
    }

    bool submit(std::optional<std::uint64_t> key, Action action) {
        if (!action) throw std::invalid_argument("Empty job");
        Queue job;
        job.emplace_back(key, std::move(action), Clock::now());
        std::unique_lock lock(mutex);
        if (!stats.accepting || stats.queued == stats.capacity) {
            ++stats.rejected;
            return false;
        }

        Queue* target = &ready;
        if (key) {
            const auto [it, first] = successors.try_emplace(*key);
            if (!first) target = &it->second;
        }
        target->splice(target->end(), job);
        ++stats.accepted;
        ++stats.queued;
        stats.high_water = std::max(stats.high_water, stats.queued);
        const bool runnable = target == &ready;
        lock.unlock();
        if (runnable) available.notify_one();
        return true;
    }

    void run() {
        worker = this;
        Queue current;
        for (;;) {
            std::unique_lock lock(mutex);
            available.wait(lock, [&] { return !ready.empty() || !stats.accepting; });
            // After shutdown a key's active worker can drain all its successors.
            if (ready.empty()) return;
            current.splice(current.end(), ready, ready.begin());
            --stats.queued;
            ++stats.active;
            const auto start = Clock::now();
            auto& job = current.front();
            const auto key = job.key;
            stats.max_wait_us = std::max(stats.max_wait_us, micros(job.queued_at, start));
            lock.unlock();

            bool failed = false;
            try {
                job.action();
            } catch (...) {
                failed = true;
            }
            current.clear(); // Release user captures before advancing the key.
            const auto duration = micros(start, Clock::now());

            lock.lock();
            --stats.active;
            ++stats.completed;
            if (failed) ++stats.failed;
            total_us += duration;
            stats.average_us = static_cast<std::int64_t>(total_us / stats.completed);
            stats.max_us = std::max(stats.max_us, duration);
            if (key) {
                auto it = successors.find(*key);
                auto& waiting = it->second;
                if (waiting.empty()) {
                    successors.erase(it);
                } else {
                    ready.splice(ready.end(), waiting, waiting.begin());
                    available.notify_one();
                }
            }
        }
    }
};

WorkPool::WorkPool(std::size_t workers, std::size_t capacity) : state_(std::make_shared<State>()) {
    if (workers == 0 || capacity == 0) throw std::invalid_argument("Empty worker pool or queue");
    state_->stats.workers = workers;
    state_->stats.capacity = capacity;
    state_->threads.reserve(workers);
    try {
        for (std::size_t i = 0; i < workers; ++i) {
            state_->threads.emplace_back([state = state_] { state->run(); });
        }
    } catch (...) {
        shutdown();
        throw;
    }
}

WorkPool::~WorkPool() { shutdown(); }

bool WorkPool::submit(Action action) {
    return state_->submit(std::nullopt, std::move(action));
}

bool WorkPool::submit_ordered(std::uint64_t key, Action action) {
    return state_->submit(key, std::move(action));
}

PoolSnapshot WorkPool::snapshot() const {
    std::lock_guard lock(state_->mutex);
    return state_->stats;
}

void WorkPool::shutdown() {
    auto s = state_;
    {
        std::lock_guard lock(s->mutex);
        s->stats.accepting = false;
    }
    s->available.notify_all();
    if (State::worker == s.get()) return;
    std::lock_guard join(s->join_mutex);
    for (auto& thread : s->threads) {
        if (thread.joinable()) thread.join();
    }
}

TickMonitor::TickMonitor(std::chrono::milliseconds period, Clock::time_point start)
    : period_(period), start_(start) {
    if (period.count() <= 0) throw std::invalid_argument("Nonpositive tick interval");
}

void TickMonitor::record(Clock::time_point begin, Clock::time_point end) {
    const auto duration = elapsed(begin, end);
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(duration).count();
    std::lock_guard lock(mutex_);
    if (stats_.completed == 0 || end > last_) last_ = end;
    ++stats_.completed;
    if (std::chrono::ceil<std::chrono::milliseconds>(duration) > period_) ++stats_.overruns;
    stats_.last_us = us;
    stats_.max_us = std::max(stats_.max_us, us);
    total_us_ += us;
    stats_.average_us = static_cast<std::int64_t>(total_us_ / stats_.completed);
}

TickSnapshot TickMonitor::snapshot(Clock::time_point now) const {
    std::lock_guard lock(mutex_);
    auto view = stats_;
    view.uptime_ms = millis(start_, now);
    if (view.completed == 0) {
        view.stalled = view.uptime_ms > 120'000;
    } else {
        view.age_ms = millis(last_, now);
        // Compare strictly against ten periods without overflowing on a huge period.
        view.stalled = view.age_ms > 30'000 && (view.age_ms - 1) / 10 >= period_.count();
    }
    return view;
}

} // namespace io::xiaohua::runtime
