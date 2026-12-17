// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <QGuiApplication>

#include "helpers/scoped_qcoreapplication.h"

namespace zrythm::test_helpers
{

/**
 * @brief A base class that starts a QGuiApplication on the offscreen
 * platform plugin.
 *
 * For tests of items and windows that need a GUI application. No display
 * server is required.
 */
class ScopedQGuiApplication : public ScopedApplication<QGuiApplication>
{
public:
  ScopedQGuiApplication ()
      : ScopedApplication<QGuiApplication> (
          offscreen_arguments ().argc,
          offscreen_arguments ().argv)
  {
  }

private:
  // The arguments that select the offscreen platform plugin
  struct OffscreenArguments
  {
    int    argc{ 3 };
    char   program[5]{ "test" };
    char   option[10]{ "-platform" };
    char   plugin[10]{ "offscreen" };
    char * argv[4]{ program, option, plugin };

    void restore ()
    {
      argc = 3;
      argv[0] = program;
      argv[1] = option;
      argv[2] = plugin;
      argv[3] = nullptr;
    }
  };

  // QGuiApplication removes the arguments it consumes from the argument
  // vector, so the arguments are restored for every application
  static OffscreenArguments &offscreen_arguments ()
  {
    static OffscreenArguments arguments;
    arguments.restore ();
    return arguments;
  }
};
}
