// This file Copyright (C) Mnemosyne LLC.
// It may be used under GPLv2 (SPDX: GPL-2.0-only), GPLv3 (SPDX: GPL-3.0-only),
// or any future license endorsed by Mnemosyne LLC.
// License text can be found in the licenses/ folder.

#include <gtest/gtest.h>

#include "libtransmission/file.h"
#include "libtransmission/session.h"
#include "libtransmission/torrent.h"
#include "libtransmission/transmission.h"
#include "test-fixtures.h"

using VerifyTest = tr::test::SessionTest;

TEST_F(VerifyTest, findsMissingData)
{
    auto* const tor = zeroTorrentInit(ZeroTorrentState::Complete);
    ASSERT_NE(nullptr, tor);
    blockingTorrentVerify(tor);
    EXPECT_EQ(0U, tr_torrentStat(tor).left_until_done);

    auto const file = tor->find_file(0);
    ASSERT_TRUE(file);
    auto const size = tor->file_size(0);
    auto const fd = tr_sys_file_open(file->filename(), TR_SYS_FILE_WRITE, 0600);
    ASSERT_NE(TR_BAD_SYS_FILE, fd);
    ASSERT_TRUE(tr_sys_file_truncate(fd, 0U));
    ASSERT_TRUE(tr_sys_file_close(fd));

    blockingTorrentVerify(tor);
    auto const stat = tr_torrentStat(tor);
    EXPECT_LE(size, stat.left_until_done);
    EXPECT_EQ(TR_STATUS_STOPPED, stat.activity);
}

// Restarting a verification must not let the results of the previous one change its state.
TEST_F(VerifyTest, restartWhilePollingStats)
{
    auto* const tor = zeroTorrentInit(ZeroTorrentState::Complete);
    ASSERT_NE(nullptr, tor);

    for (int i = 0; i < 50; ++i)
    {
        tr_torrentVerify(tor);
        for (int j = 0; j < 20; ++j)
        {
            auto const stat = tr_torrentStat(tor);
            EXPECT_LE(0.0F, stat.recheck_progress);
            EXPECT_GE(1.0F, stat.recheck_progress);
        }
    }
    blockingTorrentVerify(tor);
    EXPECT_TRUE(tr::test::waitFor([tor]() { return tr_torrentStat(tor).activity == TR_STATUS_STOPPED; }, 5000));
    EXPECT_EQ(0U, tr_torrentStat(tor).left_until_done);
}

TEST_F(VerifyTest, stopAbortsVerification)
{
    auto* const tor = zeroTorrentInit(ZeroTorrentState::Complete);
    ASSERT_NE(nullptr, tor);

    for (int i = 0; i < 50; ++i)
    {
        tr_torrentVerify(tor);
        tr_torrentStop(tor);
        EXPECT_TRUE(tr::test::waitFor([tor]() { return tr_torrentStat(tor).activity == TR_STATUS_STOPPED; }, 5000));
    }
}
