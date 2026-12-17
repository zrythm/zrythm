// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <memory>

#include "structure/project/chord_pad_bank.h"
#include "structure/project/project.h"
#include "undo/undo_stack.h"

#include "helpers/project_fixture.h"
#include "helpers/test_project_operations.h"

namespace zrythm::test_helpers
{

/**
 * @brief A minimal project with a chord pad bank and the operations
 * over both.
 *
 * The operations reach @c bank_ as the chord pad bank of the session,
 * and the undo stack runs every command at once.
 */
class ChordPadFixture : public ProjectTestFixture
{
protected:
  void SetUp () override
  {
    ProjectTestFixture::SetUp ();
    project_ = create_minimal_project ();
    bank_ = std::make_unique<structure::project::ChordPadBank> ();
    undo_stack_ = std::make_unique<undo::UndoStack> ([] (auto action, bool) {
      action ();
    });
    operations_ = std::make_unique<TestProjectOperations> (
      *project_, *undo_stack_, *plugin_catalog_, project_->pluginFactory (),
      *bank_);
  }

  void TearDown () override
  {
    operations_.reset ();
    undo_stack_.reset ();
    bank_.reset ();
    project_.reset ();
    ProjectTestFixture::TearDown ();
  }

  /** The operations of the same project in a session that has no chord
   * pad bank. */
  [[nodiscard]] std::unique_ptr<TestProjectOperations>
  make_operations_without_bank () const
  {
    return std::make_unique<TestProjectOperations> (
      *project_, *undo_stack_, *plugin_catalog_, project_->pluginFactory ());
  }

  std::unique_ptr<structure::project::Project>      project_;
  std::unique_ptr<structure::project::ChordPadBank> bank_;
  std::unique_ptr<undo::UndoStack>                  undo_stack_;
  std::unique_ptr<TestProjectOperations>            operations_;
};

} // namespace zrythm::test_helpers
