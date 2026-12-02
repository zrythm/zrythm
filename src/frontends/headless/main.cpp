// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cstdlib>

#include "bootstrap/command_line.h"
#include "frontends/headless/headless_host.h"
#include "utils/logger.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QtGlobal>

/**
 * Entry point of the host without a display.
 */
int
main (int argc, char ** argv)
{
  // GLib integration causes issues so disable (but honor env variable if set)
  if (!qEnvironmentVariableIsSet ("QT_NO_GLIB"))
    {
      qputenv ("QT_NO_GLIB", "1");
    }

  // handled before constructing the application: the checks verify data
  // the application constructor itself requires
  if (
    const auto exit_status =
      zrythm::bootstrap::command_line::run_installation_check (argc, argv))
    {
      return *exit_status;
    }

  QCoreApplication app (argc, argv);
  const auto       request = zrythm::bootstrap::command_line::parse (app);
  if (
    const auto checked =
      zrythm::frontends::headless::HeadlessHost::check_request (request);
    !checked)
    {
      QCommandLineParser::showMessageAndExit (
        QCommandLineParser::MessageType::Error,
        app.applicationName () + ": " + checked.error () + '\n', EXIT_FAILURE);
    }

  try
    {
      zrythm::frontends::headless::HeadlessHost host (request);
      return app.exec ();
    }
  catch (const std::exception &e)
    {
      // startup errors are logged by the HeadlessHost constructor
      // before rethrowing
      z_critical ("Unhandled exception: {}", e.what ());
      return EXIT_FAILURE;
    }
}
