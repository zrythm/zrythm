// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <filesystem>

class QFileDevice;

namespace zrythm::utils::io
{

/**
 * @brief Writes the data written to the open file @p file to the disk.
 *
 * Data that the file object still holds in its buffer is handed to the
 * operating system first. The call returns when the operating system
 * reports the data as stored.
 *
 * @throw ZrythmException when @p file is not open, or when the operating
 *   system reports an error.
 */
void
sync_file_to_disk (QFileDevice &file);

/**
 * @brief Writes the directory entries of @p dir to the disk.
 *
 * After the call, the operating system has written the entries of the
 * files created or renamed in @p dir. Windows has no call for this, so
 * the function does nothing there.
 *
 * A failure is logged and does not reach the caller.
 */
void
sync_directory_to_disk (const std::filesystem::path &dir);

} // namespace zrythm::utils::io
