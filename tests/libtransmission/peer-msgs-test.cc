// This file Copyright (C) 2013-2022 Mnemosyne LLC.
// It may be used under GPLv2 (SPDX: GPL-2.0-only), GPLv3 (SPDX: GPL-3.0-only),
// or any future license endorsed by Mnemosyne LLC.
// License text can be found in the licenses/ folder.

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <future>
#include <memory>

#include "libtransmission/file.h"
#include "libtransmission/inout.h"
#include "libtransmission/session.h"
#include "libtransmission/torrent.h"
#include "libtransmission/upload-reader.h"
#include "test-fixtures.h"

using UploadTest = tr::test::SessionTest;

TEST(UploadReader, stopDropsQueuedJobs)
{
    auto reader = tr_upload_reader{ 1 };
    auto gate = std::promise<void>{};
    auto started = std::promise<void>{};
    ASSERT_TRUE(reader.submit(
        [&started, wait = gate.get_future().share()]()
        {
            started.set_value();
            wait.wait();
        }));
    started.get_future().wait();
    auto resource = std::make_shared<int>();
    auto const weak = std::weak_ptr{ resource };
    EXPECT_TRUE(reader.submit([resource]() { ADD_FAILURE() << "Queued job started after stop"; }));
    resource.reset();
    reader.stop();
    EXPECT_TRUE(weak.expired());
    EXPECT_FALSE(reader.submit([]() { ADD_FAILURE(); }));
    gate.set_value();
}

TEST(UploadReader, reserveKeepsSlotsFree)
{
    auto reader = tr_upload_reader{ 1 };
    auto gate = std::promise<void>{};
    auto started = std::promise<void>{};
    ASSERT_TRUE(reader.submit(
        [&started, wait = gate.get_future().share()]()
        {
            started.set_value();
            wait.wait();
        }));
    started.get_future().wait();
    auto constexpr Reserve = tr_upload_reader::QueueCapacity / 2U;
    for (size_t i = 0; i < Reserve; ++i)
    {
        EXPECT_TRUE(reader.has_space(Reserve));
        ASSERT_TRUE(reader.submit([]() {}));
    }
    EXPECT_FALSE(reader.has_space(Reserve));
    EXPECT_TRUE(reader.has_space());
    gate.set_value();
}

TEST_F(UploadTest, disabledReaderUsesSynchronousPath)
{
    auto conf = tr_sessionGetSettings(session_);
    conf.get_if<tr_variant::Map>()->insert_or_assign(TR_KEY_upload_read_threads, int64_t{ 0 });
    tr_sessionSet(session_, conf);
    auto* tor = zeroTorrentInit(ZeroTorrentState::Complete);
    ASSERT_NE(nullptr, tor);
    auto const lock = session_->unique_lock();
    EXPECT_EQ(nullptr, session_->upload_reader);
    auto block = std::shared_ptr<tr_upload_block>{};
    EXPECT_EQ(tr_upload_status::Synchronous, tr_ioReadUpload(*tor, tor->block_loc(0), 16, block, []() { ADD_FAILURE(); }));
    EXPECT_FALSE(block);
}

#ifdef __linux__
TEST_F(UploadTest, readAfterPoolEvictionAndCancel)
{
    auto* tor = zeroTorrentInit(ZeroTorrentState::Complete);
    ASSERT_NE(nullptr, tor);
    ASSERT_NE(nullptr, session_->upload_reader);
    auto gate = std::promise<void>{};
    auto wait = gate.get_future().share();
    ASSERT_TRUE(session_->upload_reader->submit([wait]() { wait.wait(); }));
    auto done = std::make_shared<std::promise<bool>>();
    auto finished = done->get_future();
    auto block = std::shared_ptr<tr_upload_block>{};
    {
        auto const lock = session_->unique_lock();
        auto const loc = tor->block_loc(0);
        auto canceled = std::shared_ptr<tr_upload_block>{};
        EXPECT_EQ(tr_upload_status::Queued, tr_ioReadUpload(*tor, loc, 16, canceled, []() { ADD_FAILURE(); }));
        canceled.reset();
        auto complete = [done, session = session_]()
        {
            done->set_value(session->am_in_session_thread());
        };
        EXPECT_EQ(tr_upload_status::Queued, tr_ioReadUpload(*tor, loc, 16, block, complete));
        if (block)
        {
            block->data.fill(1);
        }
        session_->openFiles().close_torrent(tor->id());
    }
    gate.set_value();
    ASSERT_EQ(std::future_status::ready, finished.wait_for(std::chrono::seconds{ 5 }));
    EXPECT_TRUE(finished.get());
    ASSERT_TRUE(block);
    EXPECT_TRUE(block->ready);
    EXPECT_EQ(0, block->error);
    EXPECT_TRUE(std::all_of(block->data.begin(), block->data.begin() + 16, [](auto byte) { return byte == 0; }));
    EXPECT_EQ(1, block->data[16]);
}

TEST_F(UploadTest, crossFileReadUsesSynchronousPath)
{
    auto* tor = zeroTorrentInit(ZeroTorrentState::Complete);
    ASSERT_NE(nullptr, tor);
    auto const lock = session_->unique_lock();
    auto const loc = tor->block_loc(64);
    auto block = std::shared_ptr<tr_upload_block>{};
    EXPECT_EQ(tr_upload_status::Synchronous, tr_ioReadUpload(*tor, loc, 4608, block, []() { ADD_FAILURE(); }));
    EXPECT_FALSE(block);
}

TEST_F(UploadTest, fullQueueDefersReadAndReloadAllowsRetry)
{
    auto* tor = zeroTorrentInit(ZeroTorrentState::Complete);
    ASSERT_NE(nullptr, tor);
    ASSERT_NE(nullptr, session_->upload_reader);
    auto gate = std::promise<void>{};
    auto started = std::promise<void>{};
    ASSERT_TRUE(session_->upload_reader->submit(
        [&started, wait = gate.get_future().share()]()
        {
            started.set_value();
            wait.wait();
        }));
    started.get_future().wait();
    auto queued = std::shared_ptr<tr_upload_block>{};
    auto const loc = tor->block_loc(0);
    {
        auto const lock = session_->unique_lock();
        EXPECT_EQ(tr_upload_status::Queued, tr_ioReadUpload(*tor, loc, 16, queued, []() { ADD_FAILURE(); }));
        for (size_t i = 1; i < tr_upload_reader::QueueCapacity; ++i)
        {
            EXPECT_TRUE(session_->upload_reader->submit([]() { ADD_FAILURE(); }));
        }
        auto deferred = std::shared_ptr<tr_upload_block>{};
        EXPECT_EQ(tr_upload_status::Busy, tr_ioReadUpload(*tor, loc, 16, deferred, []() { ADD_FAILURE(); }));
        EXPECT_FALSE(deferred);
        session_->upload_reader->stop();
        gate.set_value();
    }
    auto conf = tr_sessionGetSettings(session_);
    conf.get_if<tr_variant::Map>()->insert_or_assign(TR_KEY_upload_read_threads, int64_t{ 2 });
    tr_sessionSet(session_, conf);
    ASSERT_TRUE(queued);
    EXPECT_FALSE(queued->pending());
    EXPECT_FALSE(queued->ready);
    auto done = std::make_shared<std::promise<void>>();
    auto finished = done->get_future();
    {
        auto const lock = session_->unique_lock();
        EXPECT_EQ(tr_upload_status::Queued, tr_ioReadUpload(*tor, loc, 16, queued, [done]() { done->set_value(); }));
    }
    ASSERT_EQ(std::future_status::ready, finished.wait_for(std::chrono::seconds{ 5 }));
    EXPECT_TRUE(queued->ready);
    EXPECT_EQ(0, queued->error);
}

TEST_F(UploadTest, truncatedFileReportsReadError)
{
    auto* tor = zeroTorrentInit(ZeroTorrentState::Complete);
    ASSERT_NE(nullptr, tor);
    auto done = std::make_shared<std::promise<void>>();
    auto finished = done->get_future();
    auto block = std::shared_ptr<tr_upload_block>{};
    {
        auto const lock = session_->unique_lock();
        auto const file = tor->find_file(0);
        ASSERT_TRUE(file);
        auto const fd = tr_sys_file_open(file->filename(), TR_SYS_FILE_WRITE | TR_SYS_FILE_TRUNCATE, 0600);
        ASSERT_NE(TR_BAD_SYS_FILE, fd);
        ASSERT_TRUE(tr_sys_file_close(fd));
        EXPECT_EQ(
            tr_upload_status::Queued,
            tr_ioReadUpload(*tor, tor->block_loc(0), 16, block, [done]() { done->set_value(); }));
    }
    ASSERT_EQ(std::future_status::ready, finished.wait_for(std::chrono::seconds{ 5 }));
    ASSERT_TRUE(block);
    EXPECT_EQ(EIO, block->error);
}
#endif
