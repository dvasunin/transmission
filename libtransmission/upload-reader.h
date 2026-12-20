#pragma once

#ifndef __TRANSMISSION__
#error only libtransmission should #include this header.
#endif

#include <condition_variable>
#include <cstddef>
#include <functional>
#include <mutex>
#include <queue>
#include <thread>
#include <utility>
#include <vector>

class tr_upload_reader
{
    tr_upload_reader() = default;

public:
    explicit tr_upload_reader(size_t count)
        : tr_upload_reader{}
    {
        workers_.reserve(count);
        for (size_t i = 0; i < count; ++i)
        {
            workers_.emplace_back([this]() { run(); });
        }
    }

    ~tr_upload_reader()
    {
        {
            auto lock = std::lock_guard{ mutex_ };
            stopping_ = true;
        }
        ready_.notify_all();
        for (auto& worker : workers_)
        {
            worker.join();
        }
    }

    [[nodiscard]] bool submit(std::function<void()> job)
    {
        {
            auto lock = std::lock_guard{ mutex_ };
            if (stopping_ || jobs_.size() >= 64U)
            {
                return false;
            }
            jobs_.push(std::move(job));
        }
        ready_.notify_one();
        return true;
    }

private:
    void run()
    {
        for (;;)
        {
            auto lock = std::unique_lock{ mutex_ };
            ready_.wait(lock, [this]() { return stopping_ || !jobs_.empty(); });
            if (jobs_.empty())
            {
                return;
            }
            auto job = std::move(jobs_.front());
            jobs_.pop();
            lock.unlock();
            job();
        }
    }

    std::mutex mutex_;
    std::condition_variable ready_;
    std::queue<std::function<void()>> jobs_;
    bool stopping_ = false;
    std::vector<std::thread> workers_;
};
