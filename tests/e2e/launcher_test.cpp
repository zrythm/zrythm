// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <QtGlobal>

#include "launcher.h"

namespace zrythm::e2e
{

// The environment of a run takes no ZRYTHM_* variable of the process
// that runs the tests
TEST (LauncherTest, EnvironmentLeavesOutZrythmVariablesOfTheProcess)
{
  const ZrythmLauncher launcher;

  QProcessEnvironment base;
  base.insert (QStringLiteral ("PATH"), QStringLiteral ("/usr/bin"));
  base.insert (QStringLiteral ("ZRYTHM_MCP_TOKEN"), QStringLiteral ("e:full:s"));
  base.insert (QStringLiteral ("ZRYTHM_MCP_PORT"), QStringLiteral ("7777"));
  base.insert (
    QStringLiteral ("ZRYTHM_ENGINE_PATH"), QStringLiteral ("/nowhere/engine"));

  const auto environment = launcher.environment_from (base);

  EXPECT_EQ (
    environment.value (QStringLiteral ("PATH")), QStringLiteral ("/usr/bin"));
  QStringList zrythm_variables;
  for (const auto &name : environment.keys ())
    {
      if (name.startsWith (QStringLiteral ("ZRYTHM_"), Qt::CaseInsensitive))
        {
          zrythm_variables << name;
        }
    }
  // The two variables the launcher sets are the only ones left
  zrythm_variables.sort ();
  EXPECT_EQ (
    zrythm_variables,
    QStringList (
      { QStringLiteral ("ZRYTHM_FATAL_DIALOG"),
        QStringLiteral ("ZRYTHM_SKIP_PLUGIN_SCAN") }));
  EXPECT_EQ (
    environment.value (QStringLiteral ("ZRYTHM_FATAL_DIALOG")),
    QStringLiteral ("0"));
  EXPECT_EQ (
    environment.value (QStringLiteral ("QT_QPA_PLATFORM")),
    QStringLiteral ("offscreen"));
}

} // namespace zrythm::e2e
