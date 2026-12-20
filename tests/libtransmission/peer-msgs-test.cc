// This file Copyright (C) 2013-2022 Mnemosyne LLC.
// It may be used under GPLv2 (SPDX: GPL-2.0-only), GPLv3 (SPDX: GPL-3.0-only),
// or any future license endorsed by Mnemosyne LLC.
// License text can be found in the licenses/ folder.

#include <gtest/gtest.h>

#ifdef __linux__
#include <algorithm>
#include <future>
#include <memory>

#include "libtransmission/inout.h"
#include "libtransmission/session.h"
#include "libtransmission/torrent.h"
#include "test-fixtures.h"

using UploadTest = tr::test::SessionTest;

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
    auto block = std::make_shared<tr_upload_block>();
    block->data.fill(1);
    {
        auto const lock = session_->unique_lock();
        auto const loc = tor->block_loc(0);
        auto canceled = std::make_shared<tr_upload_block>();
        EXPECT_EQ(tr_upload_status::Queued, tr_ioReadUpload(*tor, loc, 16, canceled, []() { ADD_FAILURE(); }));
        canceled.reset();
        auto complete = [done, session = session_]()
        {
            done->set_value(session->am_in_session_thread());
        };
        EXPECT_EQ(tr_upload_status::Queued, tr_ioReadUpload(*tor, loc, 16, block, complete));
        session_->openFiles().close_torrent(tor->id());
    }
    gate.set_value();
    ASSERT_EQ(std::future_status::ready, finished.wait_for(std::chrono::seconds{ 5 }));
    EXPECT_TRUE(finished.get());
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
    EXPECT_EQ(tr_upload_status::Synchronous, tr_ioReadUpload(*tor, loc, 4608, {}, []() { ADD_FAILURE(); }));
}
#endif
