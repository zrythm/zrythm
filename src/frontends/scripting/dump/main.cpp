// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

/**
 * @file
 * Writes the definition files of the operations into a directory.
 *
 *     zrythm-operation-dump <directory>
 *
 * The files are the registry as JSON and the TypeScript declarations of
 * the script surface.
 */

#include <cstdlib>
#include <filesystem>
#include <iostream>

#include "frontends/scripting/definition_files.h"
#include "utils/exceptions.h"
#include "utils/io_utils.h"
#include "utils/utf8_string.h"

#include <QCoreApplication>
#include <QString>

using namespace zrythm;

namespace
{

/** Prints the usage of the tool. */
void
print_usage ()
{
  std::cerr << "Usage: zrythm-operation-dump <directory>\n";
}

} // namespace

int
main (int argc, char * argv[])
{
  const QCoreApplication application (argc, argv);
  const auto             arguments = application.arguments ();
  if (arguments.size () != 2 || arguments.last ().trimmed ().isEmpty ())
    {
      print_usage ();
      return EXIT_FAILURE;
    }
  const auto directory =
    utils::Utf8String::from_qstring (arguments.last ().trimmed ()).to_path ();

  try
    {
      utils::io::mkdir (directory);
      for (const auto &file : frontends::scripting::make_definition_files ())
        {
          const auto path =
            directory
            / utils::Utf8String::from_utf8_encoded_string (file.name).to_path ();
          utils::io::set_file_contents (
            path, utils::Utf8String::from_utf8_encoded_string (file.text));
          std::cout
            << "wrote " << utils::Utf8String::from_path (path).view () << '\n';
        }
    }
  catch (const utils::ZrythmException &e)
    {
      std::cerr << e.what_string ().view () << '\n';
      return EXIT_FAILURE;
    }
  return EXIT_SUCCESS;
}
