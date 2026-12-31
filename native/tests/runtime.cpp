#include "io/xiaohua/runtime/runtime.hpp"

#include <array>
#include <atomic>
#include <cstdlib>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace io::xiaohua::runtime;
using namespace std::chrono_literals;

namespace {

// Fail even in a callback whose exceptions the runtime intentionally catches.
[[noreturn]] void fail(const char* expression, int line) {
    std::cerr << "runtime.cpp:" << line << ": check failed: " << expression << std::endl;
    std::abort();
}
#define CHECK(condition) do { if (!(condition)) fail(#condition, __LINE__); } while (false)

template<class Error>
void expect_throw(auto action) {
    try {
        action();
    } catch (const Error&) {
        return;
    }
    fail("expected exception", __LINE__);
}

// Avoid both sleeps and indefinite hangs on missed wakeups.
struct Event {
    std::promise<void> promise;
    std::shared_future<void> future = promise.get_future().share();
    void signal() { promise.set_value(); }
    void wait() const { CHECK(future.wait_for(10s) == std::future_status::ready); }
};

void lifecycle_order() {
    std::vector<std::string> events;
    Lifecycle life;
    CHECK(!life.ready() && !life.live() && !life.stop_requested());
    CHECK(phase_name(life.snapshot().phase) == "NEW");
    auto hook = [&](Order order, std::string name) {
        return Cleanup{order, [&, name] {
            CHECK(life.snapshot().phase == Phase::stopping);
            CHECK(!life.stop(0ms));
            events.push_back(name);
        }};
    };
    CHECK(life.start({
        {"db", [&] { events.push_back("open"); }, {hook(Order::storage, "db")}},
        {"workers", [] {}, {hook(Order::workers, "executor"), hook(Order::writers, "queue")}},
        {"listeners", [] {}, {hook(Order::ingress, "http"), hook(Order::ingress, "ws")}},
        {"jobs", [] {}, {hook(Order::scheduled_work, "timer"), hook(Order::services, "game")}},
        {"extensions", [] {}, {hook(Order::extensions, "plugin"), hook(Order::monitors, "monitor")}},
        {"late listener", [] {}, {hook(Order::ingress, "game socket")}}
    }));
    auto ready = life.snapshot();
    CHECK(life.ready() && life.live() && ready.step.empty());
    CHECK(ready.timings.size() == 6 && ready.timings.front().step == "db");
    for (const auto& t : ready.timings) CHECK(t.millis >= 0);
    life.request_stop();
    CHECK(!life.ready() && !life.live() && life.stop_requested());
    CHECK(phase_name(life.snapshot().phase) == "STOPPING");
    {
        std::vector<std::jthread> callers;
        for (int i = 0; i < 8; ++i) callers.emplace_back([&] { CHECK(life.stop()); });
    }
    CHECK(life.stop(0ms));
    CHECK(phase_name(ready.phase) == "READY");
    CHECK(phase_name(life.snapshot().phase) == "STOPPED");
    CHECK((events == std::vector<std::string>{"open", "monitor", "game socket", "ws", "http",
                                              "timer", "plugin", "game", "executor", "queue", "db"}));
    expect_throw<std::logic_error>([&] { life.start({}); });
}

void lifecycle_rollback() {
    struct BindFailure {};
    std::vector<int> trace;
    Lifecycle life;
    Step step{"duplicate", [] { CHECK(false); }};
    expect_throw<std::invalid_argument>([&] { life.start({step, step}); });
    expect_throw<std::invalid_argument>([&] { life.start({{" ", [] {}}}); });
    expect_throw<std::invalid_argument>([&] { life.start({{"name", {}}}); });
    expect_throw<std::invalid_argument>([&] { life.start({{step.name, step.start, {{Order::storage, {}}}}}); });
    expect_throw<std::invalid_argument>([&] { life.stop(-1ms); });
    CHECK(life.snapshot().phase == Phase::fresh);
    expect_throw<BindFailure>([&] {
        life.start({
            {"first", [] {}, {{Order::storage, [&] { trace.push_back(4); }},
                              {Order::writers, [&] { trace.push_back(3); throw 3; }}}},
            {"socket", [] { throw BindFailure{}; }, {{Order::ingress, [&] { trace.push_back(2); }},
                                                      {Order::ingress, [&] { trace.push_back(1); throw 1; }}}},
            {"skipped", [] { CHECK(false); }, {{Order::ingress, [] { CHECK(false); }}}}
        });
    });
    CHECK((trace == std::vector{1, 2, 3, 4}));
    CHECK(life.stop() && life.stop_requested() && !life.ready() && !life.live());
    auto failed = life.snapshot();
    CHECK(phase_name(failed.phase) == "FAILED" && failed.step == "socket");
    CHECK(failed.timings.size() == 1 && failed.timings[0].step == "first");
    CHECK(failed.cleanup_failures == 2);

    Lifecycle closing;
    CHECK(closing.start({{"test", [] {}, {{Order::writers, [] { throw BindFailure{}; }},
                                         {Order::storage, [&] { trace.push_back(5); throw 5; }}}}}));
    expect_throw<BindFailure>([&] { closing.stop(); });
    CHECK(closing.snapshot().phase == Phase::failed && trace.back() == 5);
    {
        Lifecycle automatic;
        CHECK(automatic.start({{"test", [] {}, {{Order::writers, [&] { trace.push_back(6); throw 6; }}}}}));
    }
    CHECK(trace.back() == 6);
}

void lifecycle_cancellation() {
    bool closed = false;
    Lifecycle internal;
    CHECK(!internal.start({
        {"cancel", [&] { CHECK(!internal.stop()); }, {{Order::storage, [&] { closed = true; }}}},
        {"skip", [] { CHECK(false); }}
    }));
    CHECK(closed && internal.snapshot().phase == Phase::stopped);

    Event acquired, release;
    Lifecycle concurrent;
    closed = false;
    std::jthread startup([&] {
        CHECK(!concurrent.start({
            {"blocked", [&] { acquired.signal(); release.wait(); }, {{Order::workers, [&] { closed = true; }}}},
            {"skip", [] { CHECK(false); }}
        }));
    });
    acquired.wait();
    CHECK(concurrent.live() && !concurrent.ready());
    CHECK(phase_name(concurrent.snapshot().phase) == "STARTING" && concurrent.snapshot().step == "blocked");
    expect_throw<std::logic_error>([&] { concurrent.start({}); });
    CHECK(!concurrent.stop(1ms));
    CHECK(concurrent.snapshot().phase == Phase::stopping && !closed);
    release.signal();
    CHECK(concurrent.stop(10s));
    startup.join();
    CHECK(closed && concurrent.snapshot().phase == Phase::stopped);
}

void timer_batch() {
    Scheduler timers;
    std::vector<int> order;
    TaskId cancelled = 0;
    auto first = timers.after(0ms, [&] {
        order.push_back(1);
        CHECK(timers.cancel(cancelled));
        timers.after(0ms, [&] { order.push_back(3); });
        CHECK(timers.run_due() == 0);
    });
    cancelled = timers.after(0ms, [] { CHECK(false); });
    timers.after(0ms, [] { throw 42; });
    timers.after(0ms, [&] { order.push_back(2); });
    CHECK(timers.run_due() == 3 && (order == std::vector{1, 2}));
    CHECK(!timers.cancel(first) && !timers.cancel(cancelled));
    CHECK(timers.run_due() == 1 && (order == std::vector{1, 2, 3}));
    auto stats = timers.snapshot();
    CHECK(stats.completed == 4 && stats.failed == 1 && stats.cancelled == 1 && !stats.running);
    CHECK(stats.pending == 0 && !stats.closed);
    timers.after(0ms, [&] { timers.close(); });
    timers.after(0ms, [] { CHECK(false); });
    CHECK(timers.run_due() == 1);
    CHECK(timers.snapshot().closed && timers.snapshot().cancelled == 2);
    expect_throw<std::logic_error>([&] { timers.after(0ms, [] {}); });
    timers.close();
}

void timer_recurrence() {
    Scheduler timers;
    expect_throw<std::invalid_argument>([&] { timers.every(0ms, [] {}); });
    expect_throw<std::invalid_argument>([&] { timers.after(-1ms, [] {}); });
    expect_throw<std::invalid_argument>([&] { timers.after(0ms, {}); });
    expect_throw<std::overflow_error>([&] { timers.after(std::chrono::milliseconds::max(), [] {}); });
    std::vector<int> order;
    timers.after(2h, [&] { order.push_back(2); });
    TaskId id = 0;
    id = timers.every(1h, [&] {
        order.push_back(1);
        if (order.size() == 1) throw std::runtime_error("first call");
        CHECK(timers.cancel(id));
    });
    const auto now = Clock::now();
    CHECK(timers.run_due(now) == 0);
    CHECK(timers.run_due(now + 5h + 45min) == 2);
    CHECK(timers.run_due(now + 5h + 55min) == 0);
    CHECK(timers.run_due(now + 6h) == 1);
    CHECK(timers.run_due(now + 7h) == 0);
    CHECK((order == std::vector{1, 2, 1}));
    CHECK(timers.snapshot().failed == 1 && timers.snapshot().pending == 0);
}

void timer_concurrency() {
    Event entered, release;
    Scheduler timers;
    timers.after(0ms, [&] { entered.signal(); release.wait(); });
    timers.after(0ms, [] { CHECK(false); });
    std::jthread pump([&] { CHECK(timers.run_due() == 1); });
    entered.wait();
    CHECK(timers.snapshot().running && timers.run_due() == 0);
    {
        std::vector<std::jthread> producers;
        for (int i = 0; i < 4; ++i) {
            producers.emplace_back([&] {
                for (int n = 0; n < 100; ++n) {
                    auto id = timers.after(0ms, [] { CHECK(false); });
                    if (n % 2 == 0) CHECK(timers.cancel(id));
                }
            });
        }
    }
    CHECK(timers.snapshot().pending == 201);
    timers.close();
    CHECK(timers.snapshot().cancelled == 401);
    release.signal();
    pump.join();
    CHECK(!timers.snapshot().running && timers.snapshot().completed == 1);
}

void timer_lifetime() {
    Scheduler timers;
    bool released = false;
    auto token = std::shared_ptr<void>(nullptr, [&](void*) {
        CHECK(timers.snapshot().pending == 0);
        released = true;
    });
    auto id = timers.after(1h, [token] {});
    token.reset();
    CHECK(!released && timers.cancel(id) && released);

    auto owner = std::make_unique<Scheduler>();
    owner->after(0ms, [&] { owner.reset(); });
    owner->after(0ms, [] { CHECK(false); });
    CHECK(owner->run_due() == 1);
    CHECK(!owner);
}

void pool_capacity() {
    expect_throw<std::invalid_argument>([] { WorkPool pool(0, 4); });
    expect_throw<std::invalid_argument>([] { WorkPool pool(1, 0); });

    Event entered, release, other_key;
    std::vector<int> order;
    WorkPool pool(2, 3);
    expect_throw<std::invalid_argument>([&] { (void)pool.submit({}); });
    CHECK(pool.submit_ordered(7, [&] {
        entered.signal();
        release.wait();
        order.push_back(1);
    }));
    entered.wait();
    CHECK(pool.submit_ordered(7, [&] { order.push_back(2); throw 2; }));
    CHECK(pool.submit_ordered(7, [&] { order.push_back(3); }));
    CHECK(pool.submit_ordered(17, [&] { other_key.signal(); }));
    other_key.wait(); // No head-of-line blocking behind the first key.
    CHECK(pool.submit_ordered(7, [&] { order.push_back(4); }));
    CHECK(!pool.submit([] { CHECK(false); }));
    CHECK(!pool.submit_ordered(7, [] { CHECK(false); }));
    auto stats = pool.snapshot();
    CHECK(stats.workers == 2 && stats.capacity == 3 && stats.queued == 3 && stats.high_water == 3);
    CHECK(stats.rejected == 2 && stats.accepting && stats.active > 0);
    CHECK(stats.accepted == stats.completed + stats.active + stats.queued);
    release.signal();
    pool.shutdown();
    CHECK(!pool.submit([] { CHECK(false); }));
    CHECK((order == std::vector{1, 2, 3, 4}));
    stats = pool.snapshot();
    CHECK(!stats.accepting && stats.active == 0 && stats.queued == 0);
    CHECK(stats.completed == 5 && stats.accepted == 5 && stats.failed == 1 && stats.rejected == 3);
    CHECK(stats.max_us >= stats.average_us && stats.max_wait_us >= 0);
}

void pool_shutdown() {
    Event entered, release, stopping;
    std::vector<int> order;
    WorkPool pool(1, 4);
    CHECK(pool.submit([&] {
        entered.signal();
        release.wait();
        pool.shutdown();
        CHECK(!pool.snapshot().accepting);
        stopping.signal();
        order.push_back(1);
    }));
    entered.wait();
    CHECK(pool.submit([&] { order.push_back(2); throw 1; }));
    CHECK(pool.submit([&] { order.push_back(3); }));
    {
        std::vector<std::jthread> callers;
        for (int i = 0; i < 4; ++i) callers.emplace_back([&] { pool.shutdown(); });
        release.signal();
        stopping.wait();
    }
    CHECK((order == std::vector{1, 2, 3}));
    CHECK(pool.snapshot().completed == 3 && pool.snapshot().failed == 1);
}

void pool_lifetime() {
    std::atomic<int> count = 0;
    {
        WorkPool pool(2, 10);
        for (int i = 0; i < 10; ++i) CHECK(pool.submit([&] { ++count; }));
    }
    CHECK(count == 10);

    // The last owner can be a queued closure. Destroying its captures should
    // neither hold the queue mutex nor attempt to join the executing thread.
    auto pool = std::make_shared<WorkPool>(2, 3);
    std::weak_ptr<WorkPool> observer = pool;
    auto release = std::make_shared<Event>();
    auto drained = std::make_shared<Event>();
    CHECK(pool->submit_ordered(0, [pool, release] { release->wait(); }));
    CHECK(pool->submit_ordered(0, [observer, drained] {
        CHECK(observer.expired());
        drained->signal();
    }));
    pool.reset();
    release->signal();
    drained->wait();
}

void pool_producers() {
    constexpr std::size_t producers = 4;
    constexpr int jobs = 500;
    std::array<int, producers> next{};
    std::atomic<int> admitted = 0;
    WorkPool pool(3, producers * jobs);
    {
        std::vector<std::jthread> threads;
        for (std::size_t i = 0; i < producers; ++i) {
            threads.emplace_back([&, i] {
                for (int n = 0; n < jobs; ++n) {
                    CHECK(pool.submit_ordered(i, [&, i, n] {
                        CHECK(next[i]++ == n);
                        if (n % 100 == 0) throw n;
                    }));
                    ++admitted;
                    const auto stats = pool.snapshot();
                    CHECK(stats.accepted == stats.completed + stats.active + stats.queued);
                    CHECK(stats.active <= stats.workers && stats.queued <= stats.capacity);
                }
            });
        }
    }
    pool.shutdown();
    for (const auto value : next) CHECK(value == jobs);
    const auto stats = pool.snapshot();
    CHECK(stats.completed == static_cast<std::uint64_t>(admitted.load()));
    CHECK(stats.failed == 20 && stats.rejected == 0 && !stats.accepting);
}

void tick_health() {
    const auto start = Clock::now();
    expect_throw<std::invalid_argument>([] { TickMonitor invalid(0ms); });
    TickMonitor ticks(20ms, start);
    auto view = ticks.snapshot(start + 120s);
    CHECK(!view.ready() && !view.stalled && view.age_ms == -1 && view.max_us == -1);
    CHECK(ticks.snapshot(start + 120s + 1ms).stalled);
    ticks.record(start, start + 20ms);
    ticks.record(start + 20ms, start + 44ms);
    view = ticks.snapshot(start + 54ms);
    CHECK(view.ready() && view.uptime_ms == 54 && view.age_ms == 10);
    CHECK(view.completed == 2 && view.overruns == 1 && view.average_us == 22'000);
    CHECK(view.last_us == 24'000 && view.max_us == 24'000);
    CHECK(ticks.snapshot(start).age_ms == 0);
    CHECK(ticks.snapshot(start + 44ms + 30s).ready());
    CHECK(ticks.snapshot(start + 45ms + 30s).stalled);
    ticks.record(start + 31s, start + 31s + 1us);
    CHECK(ticks.snapshot(start + 32s).ready());
    TickMonitor slow(4s, start);
    slow.record(start, start);
    CHECK(slow.snapshot(start + 40s).ready());
    CHECK(slow.snapshot(start + 40s + 1ms).stalled);
    TickMonitor busy(10ms, start);
    std::jthread writer([&] {
        for (int n = 1; n <= 2'000; ++n) busy.record(start, start + n * 1us);
    });
    for (int i = 0; i < 2'000; ++i) {
        const auto current = busy.snapshot();
        if (current.completed) CHECK(current.last_us == static_cast<std::int64_t>(current.completed));
    }
    writer.join();
    CHECK(busy.snapshot().max_us == 2'000);
}

} // namespace

int main() {
    lifecycle_order();
    lifecycle_rollback();
    lifecycle_cancellation();
    timer_batch();
    timer_recurrence();
    timer_concurrency();
    timer_lifetime();
    pool_capacity();
    pool_shutdown();
    pool_lifetime();
    pool_producers();
    tick_health();
    std::cout << "Runtime checks passed\n";
}
