// This file Copyright © Mnemosyne LLC.
// It may be used under GPLv2 (SPDX: GPL-2.0-only), GPLv3 (SPDX: GPL-3.0-only),
// or any future license endorsed by Mnemosyne LLC.
// License text can be found in the licenses/ folder.

#pragma once

#ifndef __TRANSMISSION__
#error only libtransmission should #include this header.
#endif

#include <array>
#include <cstddef>
#include <cstdint> // uint8_t
#include <functional>
#include <memory>
#include <span>

#include "libtransmission/error-types.h"
#include "libtransmission/block-info.h"
#include "libtransmission/types.h"

class tr_open_files;
class tr_upload_reader;
struct tr_torrent;

struct tr_upload_block
{
    std::array<uint8_t, tr_block_info::BlockSize> data;
    tr_error_code_t error = 0;
    std::weak_ptr<tr_upload_reader> reader;
    bool ready = false;

    [[nodiscard]] bool pending() const noexcept
    {
        return !ready && !reader.expired();
    }
};

enum class tr_upload_status
{
    Queued,
    Busy,
    Synchronous
};

[[nodiscard]] tr_upload_status tr_ioReadUpload(
    tr_torrent const& tor,
    tr_block_info::Location const& loc,
    size_t len,
    std::shared_ptr<tr_upload_block>& block,
    std::function<void()> complete);

/**
 * Reads the block specified by the piece index, offset, and length.
 * @return 0 on success, or an errno value on failure.
 */
[[nodiscard]] tr_error_code_t tr_ioRead(
    tr_torrent const& tor,
    tr_open_files& open_files,
    tr_block_info::Location const& loc,
    std::span<uint8_t> setme);

/**
 * Writes the block specified by the piece index, offset, and length.
 * @return 0 on success, or an errno value on failure.
 */
[[nodiscard]] tr_error_code_t tr_ioWrite(
    tr_torrent& tor,
    tr_open_files& open_files,
    tr_block_info::Location const& loc,
    std::span<uint8_t const> writeme);

/**
 * @brief Test to see if the piece matches its metainfo's SHA1 checksum.
 */
[[nodiscard]] bool tr_ioTestPiece(tr_torrent const& tor, tr_piece_index_t piece);
