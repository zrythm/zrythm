// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <filesystem>
#include <system_error>

#include "utils/utf8_string.h"

#include <QString>

namespace zrythm::capture
{

/** @brief Returns @p path as text, for a message. */
inline QString
describe_path (const std::filesystem::path &path)
{
  return utils::Utf8String::from_path (path).to_qstring ();
}

/** @brief Returns the text of an error of the file system. */
inline QString
describe_error (const std::error_code &error)
{
  return utils::Utf8String::from_utf8_encoded_string (error.message ())
    .to_qstring ();
}

} // namespace zrythm::capture
