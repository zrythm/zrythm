// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>

#include "operations/builtin_operations.h"
#include "operations/operation_registry.h"
#include "operations/registry_dump.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::operations
{

namespace
{

/** The name of the kind @p kind in a registry dump. */
std::string_view
kind_name (OperationKind kind)
{
  switch (kind)
    {
    case OperationKind::Edit:
      return "edit";
    case OperationKind::Control:
      return "control";
    case OperationKind::Query:
      return "query";
    }
  std::unreachable ();
}

/** The description of the operation @p id in @p dump, or no value. */
std::optional<nlohmann::json>
described (const nlohmann::json &dump, std::string_view id)
{
  const auto &operations = dump.at ("operations");
  const auto  it =
    std::ranges::find_if (operations, [id] (const nlohmann::json &operation) {
      return operation.at ("id").get<std::string> () == id;
    });
  if (it == operations.end ())
    {
      return std::nullopt;
    }
  return std::optional<nlohmann::json>{ *it };
}

class RegistryDumpTest : public ::testing::Test
{
protected:
  void SetUp () override { register_builtin_operations (registry_); }

  OperationRegistry registry_;
};

} // namespace

// Each operation is described after the one registered before it, with
// its kind, its summary, its result and the parameters it declares
TEST_F (RegistryDumpTest, DescribesEveryOperationInRegistrationOrder)
{
  const auto  dump = dump_registry (registry_);
  const auto &described = dump.at ("operations");
  ASSERT_EQ (described.size (), registry_.operations ().size ());
  for (const auto index : std::views::iota (0uz, described.size ()))
    {
      const auto &operation = registry_.operations ().at (index);
      const auto &description = described.at (index);
      const auto  id = operation.id ().to_string ();
      EXPECT_EQ (description.at ("id").get<std::string> (), id) << index;
      EXPECT_EQ (
        description.at ("kind").get<std::string> (),
        kind_name (operation.kind ()))
        << id;
      EXPECT_EQ (
        description.at ("summary").get<std::string> (), operation.summary ())
        << id;
      EXPECT_EQ (
        description.at ("result").at ("description").get<std::string> (),
        operation.result_description ())
        << id;
      EXPECT_EQ (
        description.at ("requires_expected_revision").get<bool> (),
        operation.requires_expected_revision ())
        << id;

      // The expected revision is an argument of the tool definition and
      // not a parameter of the operation
      const auto &names = operation.parameter_names ();
      const auto &parameters = description.at ("parameters");
      ASSERT_EQ (parameters.size (), names.size ()) << id;
      for (const auto parameter_index : std::views::iota (0uz, names.size ()))
        {
          EXPECT_EQ (
            parameters.at (parameter_index).at ("name").get<std::string> (),
            names[parameter_index]);
        }
    }
}

// An edit is described with its parameters, their schemas and the
// description of each
TEST_F (RegistryDumpTest, DescribesAnEditWithItsParameterSchemas)
{
  const auto set_name = described (dump_registry (registry_), "track.set_name");
  ASSERT_TRUE (set_name.has_value ());
  EXPECT_EQ (set_name->at ("kind").get<std::string> (), "edit");
  EXPECT_TRUE (set_name->at ("requires_expected_revision").get<bool> ());

  const auto &parameters = set_name->at ("parameters");
  ASSERT_EQ (parameters.size (), 2);
  const auto &track = parameters.at (0);
  EXPECT_EQ (track.at ("name").get<std::string> (), "track");
  EXPECT_TRUE (track.at ("required").get<bool> ());
  EXPECT_EQ (track.at ("schema").at ("type").get<std::string> (), "string");
  EXPECT_EQ (track.at ("schema").at ("format").get<std::string> (), "uuid");
  EXPECT_EQ (
    track.at ("schema").at ("description").get<std::string> (),
    "UUID of the track to rename");

  const auto &new_name = parameters.at (1);
  EXPECT_EQ (new_name.at ("name").get<std::string> (), "new_name");
  EXPECT_TRUE (new_name.at ("required").get<bool> ());
  EXPECT_EQ (new_name.at ("schema").at ("minLength").get<int> (), 1);
  EXPECT_EQ (new_name.at ("schema").at ("maxLength").get<int> (), 128);
}

// A query is described with its optional parameters and without the
// expected revision
TEST_F (RegistryDumpTest, DescribesAQueryWithItsOptionalParameters)
{
  const auto list = described (dump_registry (registry_), "track.list");
  ASSERT_TRUE (list.has_value ());
  EXPECT_EQ (list->at ("kind").get<std::string> (), "query");
  EXPECT_FALSE (list->at ("requires_expected_revision").get<bool> ());

  const auto &parameters = list->at ("parameters");
  ASSERT_EQ (parameters.size (), 2);
  EXPECT_EQ (parameters.at (0).at ("name").get<std::string> (), "limit");
  EXPECT_FALSE (parameters.at (0).at ("required").get<bool> ());
  EXPECT_EQ (
    parameters.at (0).at ("schema").at ("type").get<std::string> (), "integer");
  EXPECT_EQ (parameters.at (0).at ("schema").at ("default").get<int> (), 1000);
  EXPECT_EQ (parameters.at (1).at ("name").get<std::string> (), "cursor");
  EXPECT_FALSE (parameters.at (1).at ("required").get<bool> ());
}

} // namespace zrythm::operations
