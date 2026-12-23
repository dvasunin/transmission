// This file may be used under GPLv2 (SPDX: GPL-2.0-only), GPLv3 (SPDX: GPL-3.0-only),
// or any future license endorsed by Mnemosyne LLC.
// License text can be found in the licenses/ folder.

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
    // Bounds the duplicated descriptors held by queued reads.
    static constexpr size_t QueueCapacity = 256U;

    tr_upload_reader(tr_upload_reader const&) = delete;
    tr_upload_reader(tr_upload_reader&&) = delete;
    tr_upload_reader& operator=(tr_upload_reader const&) = delete;
    tr_upload_reader& operator=(tr_upload_reader&&) = delete;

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
        stop();
        for (auto& worker : workers_)
        {
            worker.join();
        }
    }

    void stop()
    {
        decltype(jobs_) discarded;
        {
            auto lock = std::lock_guard{ mutex_ };
            stopping_ = true;
            jobs_.swap(discarded);
        }
        ready_.notify_all();
    }

    // The session thread is the only producer. Workers can only free slots.
    // `reserve` slots stay free for other callers.
    [[nodiscard]] bool has_space(size_t reserve = 0U)
    {
        auto lock = std::lock_guard{ mutex_ };
        return !stopping_ && jobs_.size() + reserve < QueueCapacity;
    }

    [[nodiscard]] bool submit(std::function<void()> job)
    {
        {
            auto lock = std::lock_guard{ mutex_ };
            if (stopping_ || jobs_.size() >= QueueCapacity)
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
