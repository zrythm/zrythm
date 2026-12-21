// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "dsp/graph_node.h"
#include "dsp/processable_reference.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"
#include "utils/utf8_string.h"

#include "./graph_helpers.h"
#include <gtest/gtest.h>

namespace zrythm::dsp
{

namespace
{

/** A processable that is not an identifiable object. */
class PlainProcessable final : public graph::IProcessable
{
public:
  utils::Utf8String get_node_name () const override
  {
    return utils::Utf8String (u8"plain");
  }
};

} // namespace

// A reference on a registered processable is counted by the registry that
// holds the processable, for as long as it lives
TEST (ProcessableReferenceTest, ReferenceOnARegisteredProcessableIsCounted)
{
  utils::ObjectRegistry registry;
  auto                  reference =
    utils::create_object<graph_test::RegisteredProcessable> (registry);
  const auto uuid = reference.get_object_base ()->raw_uuid ();
  EXPECT_EQ (registry.ref_count (uuid), 1);

  {
    auto taken = acquire_processable_reference (
      graph_test::get_registered_processable (reference));
    EXPECT_EQ (registry.ref_count (uuid), 2);
  }
  EXPECT_EQ (registry.ref_count (uuid), 1);
}

// A processable that is not a registered object is refused: one that is
// not an identifiable object, and an identifiable object that no registry
// holds
TEST (ProcessableReferenceTest, UnregisteredProcessableIsRefused)
{
  PlainProcessable                  plain;
  graph_test::RegisteredProcessable unregistered;
  EXPECT_THROW (
    (void) acquire_processable_reference (plain), std::runtime_error);
  EXPECT_THROW (
    (void) acquire_processable_reference (unregistered), std::runtime_error);
}

}
