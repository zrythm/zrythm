// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <filesystem>

#include "utils/utf8_string.h"

#include <QDir>
#include <QString>

namespace zrythm::test_helpers
{

/** Changes the working directory, and changes it back when destroyed. */
class ScopedWorkingDirectory
{
public:
  explicit ScopedWorkingDirectory (const std::filesystem::path &path)
  {
    QDir::setCurrent (utils::Utf8String::from_path (path).to_qstring ());
  }

  ScopedWorkingDirectory (const ScopedWorkingDirectory &) = delete;
  ScopedWorkingDirectory &operator= (const ScopedWorkingDirectory &) = delete;

  ~ScopedWorkingDirectory () { QDir::setCurrent (previous_); }

private:
  QString previous_ = QDir::currentPath ();
};

} // namespace zrythm::test_helpers
