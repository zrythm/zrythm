// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cstdint>
#include <numbers>
#include <utility>

#include "utils/enum_utils.h"
#include "utils/serialization.h"
#include "utils/units.h"

#include <gtest/gtest.h>
#include <magic_enum/magic_enum_bitwise.hpp>

using namespace zrythm;
using namespace zrythm::utils::serialization;

// Test class with basic types
class SimpleObject
{
public:
  int         int_value = 42;
  std::string str_value = "test";
  bool        bool_value = true;
  float       float_value = 3.14f;

  NLOHMANN_DEFINE_TYPE_INTRUSIVE (
    SimpleObject,
    int_value,
    str_value,
    bool_value,
    float_value)
};

// Test class with containers
class ContainerObject
{
public:
  std::vector<int>         int_vec = { 1, 2, 3 };
  std::array<float, 3>     float_arr = { 1.1f, 2.2f, 3.3f };
  std::vector<std::string> str_vec = { "one", "two", "three" };

  NLOHMANN_DEFINE_TYPE_INTRUSIVE (ContainerObject, int_vec, float_arr, str_vec)
};

// Test class with nested objects
class NestedObject
{
public:
  SimpleObject              simple;
  std::vector<SimpleObject> simple_vec = { SimpleObject (), SimpleObject () };
  std::unique_ptr<SimpleObject> simple_ptr = std::make_unique<SimpleObject> ();

  static std::string get_document_type () { return "NestedObject"; }

  NLOHMANN_DEFINE_TYPE_INTRUSIVE (NestedObject, simple, simple_vec, simple_ptr)
};

TEST (SerializationTest, BasicTypes)
{
  SimpleObject obj;
  obj.int_value = 123;
  obj.str_value = "modified";
  obj.bool_value = false;
  obj.float_value = std::numbers::e_v<float>;

  nlohmann::json json = obj;

  auto deserialized = json.get<SimpleObject> ();

  EXPECT_EQ (deserialized.int_value, obj.int_value);
  EXPECT_EQ (deserialized.str_value, obj.str_value);
  EXPECT_EQ (deserialized.bool_value, obj.bool_value);
  EXPECT_FLOAT_EQ (deserialized.float_value, obj.float_value);
}

TEST (SerializationTest, Containers)
{
  ContainerObject obj;
  nlohmann::json  json = obj;

  auto deserialized = json.get<ContainerObject> ();

  EXPECT_EQ (deserialized.int_vec, obj.int_vec);
  EXPECT_EQ (deserialized.float_arr, obj.float_arr);
  EXPECT_EQ (deserialized.str_vec, obj.str_vec);
}

TEST (SerializationTest, NestedObjects)
{
  NestedObject obj;
  obj.simple.int_value = 999;
  obj.simple_vec[1].str_value = "modified vector";
  obj.simple_ptr->bool_value = false;

  nlohmann::json json = obj;

  auto deserialized = json.get<NestedObject> ();

  EXPECT_EQ (deserialized.simple.int_value, obj.simple.int_value);
  EXPECT_EQ (deserialized.simple_vec[1].str_value, obj.simple_vec[1].str_value);
  EXPECT_EQ (deserialized.simple_ptr->bool_value, obj.simple_ptr->bool_value);
}

TEST (SerializationTest, QtTypes)
{
  QUuid   uuid = QUuid::createUuid ();
  QString str = "Qt string";

  nlohmann::json json1 = uuid;
  nlohmann::json json2 = str;

  auto deserialized_uuid = json1.get<QUuid> ();
  auto deserialized_str = json2.get<QString> ();

  EXPECT_EQ (deserialized_uuid, uuid);
  EXPECT_EQ (deserialized_str, str);
}

struct SerializationTestVariantBuilder
{
  template <typename T> auto build () const { return std::make_unique<T> (); }
};

TEST (SerializationTest, VariantSerializationPrimitives)
{
  using VariantT = std::variant<int, std::string, float>;
  VariantT       var = "variant test";
  nlohmann::json json = var;

  VariantT deserialized;
  // clang fails to compile the next line unless this assert is here
  static_assert (!utils::VariantOfPointers<VariantT>);
  variant_from_json_with_builder (
    json, deserialized, SerializationTestVariantBuilder{});

  EXPECT_EQ (deserialized.index (), 1); // string index
  EXPECT_EQ (std::get<std::string> (deserialized), std::get<std::string> (var));
}

TEST (SerializationTest, VariantWithObjects)
{
  // Test variant containing objects
  using VariantT = std::variant<SimpleObject, ContainerObject>;
  VariantT var = SimpleObject{};
  std::get<SimpleObject> (var).int_value = 42;
  std::get<SimpleObject> (var).str_value = "test object";

  nlohmann::json json = var;

  VariantT deserialized;
  variant_from_json_with_builder (
    json, deserialized, SerializationTestVariantBuilder{});

  EXPECT_EQ (deserialized.index (), 0); // SimpleObject index
  EXPECT_EQ (
    std::get<SimpleObject> (deserialized).int_value,
    std::get<SimpleObject> (var).int_value);
  EXPECT_EQ (
    std::get<SimpleObject> (deserialized).str_value,
    std::get<SimpleObject> (var).str_value);
}

TEST (SerializationTest, VariantMixedTypes)
{
  // Test variant with both primitives and objects
  using VariantT = std::variant<int, std::string, SimpleObject>;

  // Test with primitive (string)
  VariantT       var_str = std::string{ "test string" };
  nlohmann::json json_str = var_str;

  VariantT deserialized_str;
  variant_from_json_with_builder (
    json_str, deserialized_str, SerializationTestVariantBuilder{});

  EXPECT_EQ (deserialized_str.index (), 1); // string index
  EXPECT_EQ (std::get<std::string> (deserialized_str), "test string");

  // Test with primitive (int)
  VariantT       var_int = 12345;
  nlohmann::json json_int = var_int;

  VariantT deserialized_int;
  variant_from_json_with_builder (
    json_int, deserialized_int, SerializationTestVariantBuilder{});

  EXPECT_EQ (deserialized_int.index (), 0); // int index
  EXPECT_EQ (std::get<int> (deserialized_int), 12345);

  // Test with object
  VariantT      var_obj = SimpleObject{};
  SimpleObject &obj = std::get<SimpleObject> (var_obj);
  obj.int_value = 999;
  obj.str_value = "mixed variant";
  nlohmann::json json_obj = var_obj;

  VariantT deserialized_obj;
  variant_from_json_with_builder (
    json_obj, deserialized_obj, SerializationTestVariantBuilder{});

  EXPECT_EQ (deserialized_obj.index (), 2); // SimpleObject index
  EXPECT_EQ (std::get<SimpleObject> (deserialized_obj).int_value, 999);
  EXPECT_EQ (
    std::get<SimpleObject> (deserialized_obj).str_value, "mixed variant");
}

TEST (SerializationTest, VariantInvalidTypeIndexThrows)
{
  using VariantT = std::variant<int, std::string, SimpleObject>;

  // an out-of-range type index (e.g. from a corrupt file) must throw instead
  // of leaving the variant holding a null pointer; 2^32 would wrap to 0 and
  // silently deserialize as the first alternative if read as int
  auto json_with_index = [] (std::int64_t index) {
    nlohmann::json j = nlohmann::json::object ();
    j[kVariantTypeKey] = index;
    j[kVariantNonObjectValueKey] = 42;
    return j;
  };

  for (
    const std::int64_t invalid_index :
    { std::int64_t{ -1 }, std::int64_t{ 3 }, std::int64_t{ 100 },
      std::int64_t{ 4294967296 } })
    {
      VariantT deserialized;
      EXPECT_THROW (
        variant_from_json_with_builder (
          json_with_index (invalid_index), deserialized,
          SerializationTestVariantBuilder{}),
        utils::ZrythmException);
    }

  // a missing or non-integer type key must also throw ZrythmException so
  // callers handle all corrupt-file shapes uniformly
  {
    nlohmann::json missing_key = nlohmann::json::object ();
    VariantT       deserialized;
    EXPECT_THROW (
      variant_from_json_with_builder (
        missing_key, deserialized, SerializationTestVariantBuilder{}),
      utils::ZrythmException);
  }
  {
    nlohmann::json non_integer = nlohmann::json::object ();
    non_integer[kVariantTypeKey] = "zero";
    VariantT deserialized;
    EXPECT_THROW (
      variant_from_json_with_builder (
        non_integer, deserialized, SerializationTestVariantBuilder{}),
      utils::ZrythmException);
  }

  // valid indices still work
  VariantT deserialized;
  variant_from_json_with_builder (
    json_with_index (0), deserialized, SerializationTestVariantBuilder{});
  EXPECT_EQ (std::get<int> (deserialized), 42);
}

TEST (SerializationTest, PointerSerialization)
{
  auto ptr = std::make_unique<SimpleObject> ();
  ptr->int_value = 999;

  nlohmann::json json = ptr;

  {
    auto deserialized = json.get<std::unique_ptr<SimpleObject>> ();
    EXPECT_EQ (deserialized->int_value, ptr->int_value);
  }
  {
    std::unique_ptr<SimpleObject> deserialized;
    json.get_to (deserialized);
    EXPECT_EQ (deserialized->int_value, ptr->int_value);
  }

  // check also copy-construction
  {
    auto deserialized = json.get<SimpleObject> ();
    EXPECT_EQ (deserialized.int_value, ptr->int_value);
  }
}

TEST (SerializationTest, NullPointerSerialization)
{
  std::unique_ptr<SimpleObject> ptr;
  nlohmann::json                json = ptr;

  EXPECT_ANY_THROW (
    auto deserialized = json.get<std::unique_ptr<SimpleObject>> (););
}

TEST (SerializationTest, RawPointerSerializesPointee)
{
  int            value = 42;
  int *          ptr = &value;
  nlohmann::json json = ptr;

  EXPECT_EQ (json.get<int> (), 42);

  int *          null_ptr = nullptr;
  nlohmann::json null_json = null_ptr;
  EXPECT_TRUE (null_json.is_null ());
}

TEST (SerializationTest, CharPointerSerializesAsString)
{
  const char *   name = "Audio";
  nlohmann::json json = name;
  EXPECT_TRUE (json.is_string ());
  EXPECT_EQ (json.get<std::string> (), "Audio");

  // the same must hold when the pointer is a value inside an object
  nlohmann::json object = {
    { "type", name }
  };
  EXPECT_EQ (object.at ("type").get<std::string> (), "Audio");

  char           buffer[] = "Midi";
  char *         mutable_name = buffer;
  nlohmann::json mutable_json = mutable_name;
  EXPECT_EQ (mutable_json.get<std::string> (), "Midi");
}

// StrongTypedef test
struct Meters
    : type_safe::strong_typedef<Meters, float>,
      type_safe::strong_typedef_op::equality_comparison<Meters>
{
  using strong_typedef::strong_typedef;
};

TEST (SerializationTest, StrongTypedef)
{
  Meters         m{ 5.5f };
  nlohmann::json json = m;
  auto           deserialized = json.get<Meters> ();

  EXPECT_FLOAT_EQ (type_safe::get (deserialized), 5.5f);
}

TEST (SerializationTest, AuQuantity)
{
  using namespace zrythm::units;

  // Test tick_t (int64_t quantity)
  tick_t         tick_quantity = ticks (100);
  nlohmann::json json1 = tick_quantity;

  auto deserialized_tick = json1.get<tick_t> ();
  EXPECT_EQ (deserialized_tick, tick_quantity);
  EXPECT_EQ (deserialized_tick.in (ticks), 100);

  // Test precise_tick_t (double quantity)
  precise_tick_t precise_quantity = ticks (123.45);
  nlohmann::json json2 = precise_quantity;

  auto deserialized_precise = json2.get<precise_tick_t> ();
  EXPECT_DOUBLE_EQ (deserialized_precise.in (ticks), 123.45);
  EXPECT_EQ (deserialized_precise, precise_quantity);

  // Test quarter_note quantity
  auto           quarter_quantity = quarter_notes (2);
  nlohmann::json json3 = quarter_quantity;

  auto deserialized_quarter = json3.get<decltype (quarter_quantity)> ();
  EXPECT_EQ (deserialized_quarter, quarter_quantity);
  EXPECT_EQ (deserialized_quarter.in (quarter_notes), 2);

  // Test arithmetic operations preserve serialization
  auto           complex_quantity = (tick_quantity + precise_quantity) * 2;
  nlohmann::json json4 = complex_quantity;

  auto deserialized_complex = json4.get<decltype (complex_quantity)> ();
  EXPECT_DOUBLE_EQ (
    deserialized_complex.in (ticks), complex_quantity.in (ticks));
}

// ============================================================================
// Enum serialization
// ============================================================================

enum class TestColor
{
  Red,
  Green,
  Blue
};

enum TestFruit
{
  Apple,
  Banana,
  Cherry
};

enum class TestPermission : std::uint32_t
{
  None = 0,
  Read = 1 << 0,
  Write = 1 << 1,
};
ENUM_ENABLE_BITSET (TestPermission);
MAGIC_ENUM_DEFINE_BITWISE_OPERATORS (TestPermission);

/* keeps its custom lowercase names: the central enum serializer must not
 * take over enums that declare their own to_json */
enum class TestTransport
{
  Car,
  Train
};
NLOHMANN_JSON_SERIALIZE_ENUM (
  TestTransport,
  {
    { TestTransport::Car,   "automobile" },
    { TestTransport::Train, "railway"    }
})
ENUM_CUSTOM_JSON (TestTransport);

TEST (SerializationTest, EnumSerializesAsName)
{
  const nlohmann::json json = TestColor::Green;
  EXPECT_TRUE (json.is_string ());
  EXPECT_EQ (json.get<std::string> (), "Green");
}

TEST (SerializationTest, UnscopedEnumSerializesAsName)
{
  const nlohmann::json json = Banana;
  EXPECT_EQ (json.get<std::string> (), "Banana");
}

TEST (SerializationTest, EnumRoundTrip)
{
  for (const auto color : magic_enum::enum_values<TestColor> ())
    {
      const nlohmann::json json = color;
      EXPECT_EQ (json.get<TestColor> (), color)
        << "round trip failed for " << json;
    }
}

TEST (SerializationTest, EnumIntegerValueThrows)
{
  const nlohmann::json json = 1;
  EXPECT_THROW (json.get<TestColor> (), nlohmann::json::exception);
}

TEST (SerializationTest, EnumUnknownNameThrowsWithAllowedNames)
{
  const nlohmann::json json = "Sparkly";
  try
    {
      const auto color = json.get<TestColor> ();
      FAIL () << "expected throw, got " << static_cast<int> (color);
    }
  catch (const nlohmann::json::exception &e)
    {
      const auto what = std::string (e.what ());
      EXPECT_NE (what.find ("Sparkly"), std::string::npos);
      EXPECT_NE (what.find ("Red, Green, Blue"), std::string::npos);
    }
}

TEST (SerializationTest, EnumNonStringValueThrows)
{
  const nlohmann::json float_json = 1.5;
  EXPECT_THROW (float_json.get<TestColor> (), nlohmann::json::exception);

  const nlohmann::json null_json = nullptr;
  EXPECT_THROW (null_json.get<TestColor> (), nlohmann::json::exception);
}

TEST (SerializationTest, EnumValueWithoutNameThrowsWhenWritten)
{
  const auto unnamed = static_cast<TestColor> (100);
  EXPECT_THROW (
    [&] { (void) nlohmann::json (unnamed); }(), nlohmann::json::exception);
}

TEST (SerializationTest, FlagEnumSerializesAsNameArray)
{
  const auto permissions = TestPermission::Read | TestPermission::Write;
  const nlohmann::json json = permissions;
  ASSERT_TRUE (json.is_array ());
  ASSERT_EQ (json.size (), 2);
  EXPECT_EQ (json[0].get<std::string> (), "Read");
  EXPECT_EQ (json[1].get<std::string> (), "Write");
  EXPECT_EQ (json.get<TestPermission> (), permissions);

  const nlohmann::json single_json = TestPermission::Write;
  ASSERT_TRUE (single_json.is_array ());
  ASSERT_EQ (single_json.size (), 1);
  EXPECT_EQ (single_json[0].get<std::string> (), "Write");
  EXPECT_EQ (single_json.get<TestPermission> (), TestPermission::Write);

  // a zero value round-trips through an empty array
  const nlohmann::json none_json = TestPermission::None;
  EXPECT_TRUE (none_json.empty ());
  EXPECT_EQ (none_json.get<TestPermission> (), TestPermission::None);
}

TEST (SerializationTest, FlagEnumUnknownNameThrows)
{
  const nlohmann::json json = nlohmann::json::array ({ "Read", "Fly" });
  EXPECT_THROW (json.get<TestPermission> (), nlohmann::json::exception);
}

TEST (SerializationTest, FlagEnumNonArrayThrows)
{
  const nlohmann::json string_json = "Read";
  EXPECT_THROW (string_json.get<TestPermission> (), nlohmann::json::exception);

  const nlohmann::json int_json = 3;
  EXPECT_THROW (int_json.get<TestPermission> (), nlohmann::json::exception);
}

TEST (SerializationTest, FlagEnumUnnamedBitThrowsWhenWritten)
{
  const auto unnamed_bit = static_cast<TestPermission> (
    std::to_underlying (TestPermission::Read) << 5);
  EXPECT_THROW (
    [&] { (void) nlohmann::json (unnamed_bit); }(), nlohmann::json::exception);
}

TEST (SerializationTest, EnumWithCustomToJsonKeepsItsMapping)
{
  const nlohmann::json json = TestTransport::Car;
  EXPECT_EQ (json.get<std::string> (), "automobile");

  EXPECT_EQ (
    nlohmann::json ("railway").get<TestTransport> (), TestTransport::Train);
  EXPECT_EQ (
    nlohmann::json ("automobile").get<TestTransport> (), TestTransport::Car);
}
