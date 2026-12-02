#include <Mantids30/Core/Threads/garbagecollector.h>
#include <Mantids30/Core/Threads/safe_map.h>
#include <Mantids30/Core/Threads/safe_queue.h>
#include <Mantids30/Core/Threads/threaded.h>
#include <Mantids30/Core/Threads/threadpool.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace Mantids30::Core::Threads;
using namespace std::chrono_literals;

namespace Mantids30::Tests::CoreThreads {

/** @brief Reports a regression failure independently of assertion build flags. */
void require(bool condition, const char *message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

/** @brief Supplies observable destruction and reentrant callbacks for raw maps. */
struct Item : Safe::MapItem
{
    std::function<void()> onStop;
    std::function<void()> onDestroy;

    /** @brief Runs the destruction observer through the MapItem base pointer. */
    ~Item() override
    {
        if (onDestroy)
        {
            onDestroy();
        }
    }

    /** @brief Runs a reader cancellation callback. */
    void stopSignal() override
    {
        if (onStop)
        {
            onStop();
        }
    }
};

/** @brief Verifies null rejection and polymorphic destruction outside the map lock. */
void mapDestruction()
{
    Safe::Map<int> map;
    bool destroyed = false;
    auto item = new Item;
    item->onDestroy = [&]
    {
        require(map.openElement(1) == nullptr, "A deleting item must be unavailable");
        destroyed = true;
    };
    require(map.addElement(1, item), "Map insertion failed");
    require(map.destroyElement(1), "Map removal failed");
    require(destroyed, "The derived destructor was not called");
    require(!map.isMember(1), "The removed key remains registered");
    require(!map.addElement(0, nullptr), "A null item must not reserve a key");
    require(!map.isMember(0), "Rejected items must not remain in the map");
}

/** @brief Verifies callbacks can synchronously release a reader without deadlock. */
void mapReentrantStop()
{
    Safe::Map<int> map;
    auto item = new Item;
    int stops = 0;
    item->onStop = [&]
    {
        ++stops;
        require(map.openElement(1) == nullptr, "A stopping item must reject new readers");
        require(!map.destroyElement(1), "A stopping item must reject a second removal");
        require(map.releaseElement(1), "A callback must be able to release its reader");
    };
    require(map.addElement(1, item), "Map insertion failed");
    require(map.openElement(1) == item, "Reader acquisition failed");
    require(map.destroyElement(1), "Map removal failed");
    require(stops == 1, "Reader cancellation must run once");
}

/** @brief Verifies removal waits for readers and wakes every empty-map waiter. */
void mapWaiters()
{
    Safe::Map<int> map;
    std::promise<void> stopping;
    auto stopped = stopping.get_future();
    std::atomic<bool> destroyed{false};
    auto item = new Item;
    item->onStop = [&] { stopping.set_value(); };
    item->onDestroy = [&] { destroyed = true; };
    require(map.addElement(1, item), "Map insertion failed");
    require(map.openElement(1) == item, "Reader acquisition failed");
    std::vector<std::future<void>> waiters;
    std::atomic<int> waiting{0};
    for (int i = 0; i < 4; ++i)
    {
        waiters.push_back(std::async(std::launch::async, [&]
        {
            ++waiting;
            map.waitForEmptyMap();
        }));
    }
    while (waiting != 4)
    {
        std::this_thread::yield();
    }
    // Allow all waiters to enter the condition wait before the final removal.
    std::this_thread::sleep_for(30ms);
    auto remover = std::async(std::launch::async, [&] { return map.destroyElement(1); });
    require(stopped.wait_for(2s) == std::future_status::ready, "Reader cancellation did not run");
    require(!destroyed, "An active reader's item was destroyed");
    require(map.releaseElement(1), "Reader release failed");
    require(remover.get(), "Map removal failed");
    for (auto &waiter : waiters)
    {
        require(waiter.wait_for(2s) == std::future_status::ready, "An empty-map waiter was not notified");
        waiter.get();
    }
    require(destroyed, "The last reader did not permit destruction");
}

/** @brief Verifies capacity updates wake producers and null restores local storage. */
void queueCapacity()
{
    Safe::Queue<int> queue;
    queue.setMaxItems(1);
    auto first = std::make_shared<int>(1);
    auto second = std::make_shared<int>(2);
    require(!queue.push(nullptr, 0), "Queue accepted a null item");
    require(queue.push(first, 0), "Queue insertion failed");
    require(!queue.push(second, 0), "Full queue accepted an extra item");
    auto producer = std::async(std::launch::async, [&] { return queue.push(second, 2000); });
    require(producer.wait_for(30ms) == std::future_status::timeout, "Producer did not wait for capacity");
    queue.setMaxItems(2);
    require(producer.wait_for(500ms) == std::future_status::ready, "Capacity update did not wake a producer");
    require(producer.get(), "Capacity update did not allow insertion");
    require(queue.pop(0) == first && queue.pop(0) == second, "Queue did not preserve FIFO ordering");
    require(!queue.pop(10), "Empty queue returned an item");

    std::atomic<size_t> external{0};
    queue.setMaxItemsAsExternalPointer(&external);
    require(!queue.push(first, 0), "External zero capacity was ignored");
    auto switched = std::async(std::launch::async, [&] { return queue.push(first, 2000); });
    require(switched.wait_for(30ms) == std::future_status::timeout, "Producer ignored external capacity");
    queue.setMaxItemsAsExternalPointer(nullptr);
    require(switched.wait_for(500ms) == std::future_status::ready, "Changing the limit pointer did not wake a producer");
    require(switched.get() && queue.getMaxItems() == 2, "Local capacity was not restored");
    require(queue.pop(0) == first, "Queue lost an item after changing capacity storage");
}

/** @brief Verifies repeated capacity notifications cannot extend a queue timeout. */
void queueTimeout()
{
    Safe::Queue<int> queue;
    queue.setMaxItems(1);
    auto item = std::make_shared<int>(1);
    require(queue.push(item, 0), "Queue insertion failed");
    std::atomic<bool> notifying{true};
    std::thread notifier([&]
    {
        while (notifying)
        {
            queue.setMaxItems(1);
            std::this_thread::sleep_for(2ms);
        }
    });
    auto producer = std::async(std::launch::async, [&] { return queue.push(item, 80); });
    bool ready = producer.wait_for(500ms) == std::future_status::ready;
    notifying = false;
    notifier.join();
    require(!producer.get(), "A full queue must time out");
    require(ready, "Notifications extended the queue timeout");
}

/** @brief Verifies bounded FIFO transfers under simultaneous producers and consumers. */
void queueConcurrent()
{
    Safe::Queue<int> queue;
    queue.setMaxItems(3);
    std::atomic<int> sum{0};
    std::vector<std::thread> workers;
    for (int i = 0; i < 4; ++i)
    {
        workers.emplace_back([&]
        {
            for (int value = 1; value <= 100; ++value)
            {
                require(queue.push(std::make_shared<int>(value), 2000), "Concurrent queue insertion timed out");
            }
        });
        workers.emplace_back([&]
        {
            for (int j = 0; j < 100; ++j)
            {
                auto value = queue.pop(2000);
                require(value != nullptr, "Concurrent queue retrieval timed out");
                sum += *value;
            }
        });
    }
    for (auto &worker : workers)
    {
        worker.join();
    }
    require(queue.empty() && queue.size() == 0 && sum == 20200, "Concurrent queue transfers lost data");
}

/** @brief Verifies collectors can be destroyed without having started a worker. */
void collectorUnstarted()
{
    {
        GarbageCollector unstarted;
    }
    GarbageCollector collector;
    collector.startGarbageCollector(nullptr, nullptr);
    collector.stopGarbageCollector();
}

/** @brief Keeps a collector callback and completion notification together. */
struct CollectorContext
{
    GarbageCollector *collector;
    std::promise<void> finished;
    std::atomic<int> calls{0};
    std::string name;

    /** @brief Stops the collector from its own callback, then reports completion. */
    static void collect(void *data)
    {
        auto context = static_cast<CollectorContext *>(data);
#ifdef __linux__
        char name[16] = {};
        pthread_getname_np(pthread_self(), name, sizeof(name));
        context->name = name;
#endif
        ++context->calls;
        context->collector->stopGarbageCollector();
        context->finished.set_value();
    }
};

/** @brief Verifies duplicate starts, copied thread names and callback-initiated stop. */
void collectorLifecycle()
{
    // Keep callback storage alive until the collector has joined its worker.
    CollectorContext context{};
    GarbageCollector collector(30);
    context.collector = &collector;
    auto finished = context.finished.get_future();
    {
        std::string name = "GC:Regression";
        collector.startGarbageCollector(CollectorContext::collect, &context, name.c_str());
    }
    collector.startGarbageCollector(CollectorContext::collect, &context);
    require(finished.wait_for(2s) == std::future_status::ready, "Collector callback deadlocked while stopping");
    finished.get();
    require(context.calls == 1, "Collector ran more than one worker");
#ifdef __linux__
    require(context.name == "GC:Regression", "Collector did not preserve the supplied thread name");
#endif
}

/** @brief Waits for a runner to publish its stopped state with a bounded deadline. */
void waitForStopped(const std::shared_ptr<Threaded> &thread)
{
    auto deadline = std::chrono::steady_clock::now() + 2s;
    while (thread->isRunning() && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(1ms);
    }
    require(!thread->isRunning(), "Thread did not publish completion");
}

/** @brief Verifies absent callbacks and detach on an unstarted worker are harmless. */
void threadedUnstarted()
{
    auto thread = std::make_shared<Threaded>();
    thread->stop();
    thread->detach();
    thread->startInBackground();
    require(!thread->isRunning(), "A missing runner must not start a worker");
    thread->execRun();
    require(!thread->isRunning(), "An empty direct runner must finish");
}

/** @brief Verifies completed workers can restart without replacing a joinable handle. */
void threadedRestart()
{
    std::atomic<int> calls{0};
    auto thread = std::make_shared<Threaded>();
    thread->setThreadRunner([](void *data) { ++*static_cast<std::atomic<int> *>(data); }, &calls);
    for (int i = 1; i <= 20; ++i)
    {
        thread->startInBackground();
        waitForStopped(thread);
        require(calls == i, "Restarted worker did not run exactly once");
    }
}

/** @brief Verifies simultaneous starts and callbacks that detach their own worker. */
void threadedConcurrentStart()
{
    struct Context
    {
        Threaded *thread;
        std::promise<void> release;
        std::shared_future<void> gate;
        std::atomic<int> calls{0};
    };
    Context context{};
    context.gate = context.release.get_future().share();
    auto thread = std::make_shared<Threaded>();
    context.thread = thread.get();
    thread->setThreadRunner([](void *data)
    {
        auto context = static_cast<Context *>(data);
        ++context->calls;
        context->gate.wait();
        context->thread->detach();
        context->thread->detach();
    }, &context);
    thread->setThreadStopper([](void *data)
    {
        auto context = static_cast<Context *>(data);
        context->thread->isRunning();
        context->release.set_value();
    }, &context);
    std::vector<std::thread> starters;
    for (int i = 0; i < 8; ++i)
    {
        starters.emplace_back([&] { thread->startInBackground(); });
    }
    for (auto &starter : starters)
    {
        starter.join();
    }
    thread->stop();
    waitForStopped(thread);
    require(context.calls == 1, "Concurrent starts created duplicate workers");
}

/** @brief Counts valid pool callbacks, including callbacks with null payloads. */
void countTask(const std::shared_ptr<void> &data)
{
    if (data)
    {
        ++*std::static_pointer_cast<std::atomic<int>>(data);
    }
}

/** @brief Verifies invalid submissions and a pool with no queues fail normally. */
void poolInputs()
{
    Pool::ThreadPool empty(0, 0);
    require(!empty.pushTask(countTask, nullptr, 0), "A pool without queues accepted work");
    Pool::ThreadPool pool(0, 3);
    require(!pool.pushTask(nullptr, nullptr, 0), "A pool accepted a null callback");
    require(!pool.pushTask(nullptr, std::make_shared<int>(1), 0), "A pool accepted data without a callback");
    const float priorities[] = {-1.0f, 0.0f, 0.5f, 1.0f, 2.0f, std::numeric_limits<float>::quiet_NaN(),
                                std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity()};
    for (float priority : priorities)
    {
        require(pool.pushTask(countTask, nullptr, 0, priority), "Priority normalization rejected a valid callback");
        auto task = pool.popTask();
        require(!task.isNull() && task.task == countTask, "Pool lost a callback with a null payload");
        task.task(task.data);
    }
    pool.stop();
    require(pool.popTask().isNull(), "A stopped empty pool did not return immediately");
    require(!pool.pushTask(countTask, nullptr, 0), "A stopped pool accepted work");
}

/** @brief Verifies repeated starts are harmless and stop drains all queued tasks. */
void poolLifecycle()
{
    auto calls = std::make_shared<std::atomic<int>>(0);
    {
        Pool::ThreadPool pool(4, 3);
        pool.start();
        pool.start();
        for (int i = 0; i < 500; ++i)
        {
            require(pool.pushTask(countTask, calls, 2000, 0.5f, std::to_string(i % 7)), "Pool insertion failed");
        }
        pool.stop();
        pool.stop();
        require(!pool.pushTask(countTask, calls, 0), "A stopping pool accepted work");
    }
    require(*calls == 500, "Pool shutdown did not finish every queued task");
    Pool::ThreadPool stopped(2, 1);
    stopped.stop();
    stopped.start();
    require(stopped.popTask().isNull(), "Starting a stopped pool did not preserve termination");
}

/** @brief Verifies capacity notifications do not reset a pool insertion timeout. */
void poolTimeout()
{
    Pool::ThreadPool pool(0, 1);
    pool.setMaxTasksPerQueue(1);
    require(pool.pushTask(countTask, nullptr, 0), "Pool insertion failed");
    std::atomic<bool> notifying{true};
    std::thread notifier([&]
    {
        while (notifying)
        {
            pool.setMaxTasksPerQueue(1);
            std::this_thread::sleep_for(2ms);
        }
    });
    auto producer = std::async(std::launch::async, [&] { return pool.pushTask(countTask, nullptr, 80); });
    bool ready = producer.wait_for(500ms) == std::future_status::ready;
    notifying = false;
    notifier.join();
    pool.stop();
    require(!producer.get(), "A full pool queue must reject an expired submission");
    require(ready, "Notifications extended the pool timeout");
}

/** @brief Verifies stop wakes producers blocked indefinitely on a full pool queue. */
void poolStopProducer()
{
    Pool::ThreadPool pool(0, 1);
    pool.setMaxTasksPerQueue(1);
    require(pool.pushTask(countTask, nullptr, 0), "Pool insertion failed");
    auto producer = std::async(std::launch::async, [&] { return pool.pushTask(countTask, nullptr); });
    require(producer.wait_for(30ms) == std::future_status::timeout, "Producer did not wait for capacity");
    pool.stop();
    require(producer.wait_for(2s) == std::future_status::ready, "Stopping the pool did not wake a producer");
    require(!producer.get(), "A stopped pool accepted a blocked submission");
    require(!pool.popTask().isNull() && pool.popTask().isNull(), "Stopped pool did not drain before returning null");
}

} // namespace Mantids30::Tests::CoreThreads

/** @brief Runs one regression case so CTest can bound deadlocks independently. */
int main(int argc, char **argv)
{
    using namespace Mantids30::Tests::CoreThreads;
    const std::pair<const char *, void (*)()> cases[] = {
        {"map_destruction", mapDestruction}, {"map_reentrant_stop", mapReentrantStop}, {"map_waiters", mapWaiters},
        {"queue_capacity", queueCapacity}, {"queue_timeout", queueTimeout}, {"queue_concurrent", queueConcurrent},
        {"collector_unstarted", collectorUnstarted}, {"collector_lifecycle", collectorLifecycle},
        {"threaded_unstarted", threadedUnstarted}, {"threaded_restart", threadedRestart}, {"threaded_concurrent_start", threadedConcurrentStart},
        {"pool_inputs", poolInputs}, {"pool_lifecycle", poolLifecycle}, {"pool_timeout", poolTimeout}, {"pool_stop_producer", poolStopProducer}
    };
    try
    {
        require(argc == 2, "A regression case name is required");
        for (const auto &test : cases)
        {
            if (test.first == std::string(argv[1]))
            {
                test.second();
                return 0;
            }
        }
        require(false, "Unknown regression case");
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 1;
}
