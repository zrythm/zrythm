// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cassert>
#include <ranges>
#include <utility>

#include "commands/command.h"

namespace zrythm::commands
{

void
MacroCommand::undo ()
{
  for (const auto &child : std::views::reverse (children_))
    {
      child->undo ();
    }
}

void
MacroCommand::redo ()
{
  for (const auto &child : children_)
    {
      child->redo ();
    }
}

Command::EngineRequirement
MacroCommand::engine_requirement () const noexcept
{
  auto result = std::to_underlying (EngineRequirement::None);
  for (const auto &child : children_)
    {
      result |= std::to_underlying (child->engine_requirement ());
    }
  return static_cast<EngineRequirement> (result);
}

void
MacroCommand::add_child (std::unique_ptr<Command> child)
{
  children_.push_back (std::move (child));
}

void
MacroCommand::remove_last_child ()
{
  assert (!children_.empty ());
  children_.pop_back ();
}

Command *
MacroCommand::child_at (std::size_t index) noexcept
{
  return index < children_.size () ? children_[index].get () : nullptr;
}

const Command *
MacroCommand::child_at (std::size_t index) const noexcept
{
  return index < children_.size () ? children_[index].get () : nullptr;
}

Command *
MacroCommand::last_child () noexcept
{
  return children_.empty () ? nullptr : children_.back ().get ();
}

const Command *
MacroCommand::last_child () const noexcept
{
  return children_.empty () ? nullptr : children_.back ().get ();
}

} // namespace zrythm::commands
