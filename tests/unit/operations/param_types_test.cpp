// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <concepts>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "dsp/chord_descriptor.h"
#include "dsp/curve.h"
#include "dsp/cv_port.h"
#include "dsp/midi_port.h"
#include "dsp/tick_types.h"
#include "structure/arrangement/audio_function.h"
#include "structure/arrangement/automation_function.h"
#include "structure/arrangement/midi_function.h"
#include "structure/project/port_connections_manager.h"
#include "structure/tracks/channel_send.h"
#include "structure/tracks/channel_send_routing.h"
#include "structure/tracks/track.h"
#include "structure/tracks/track_collection.h"
#include "structure/tracks/track_factory.h"
#include "structure/tracks/track_routing.h"
#include "structure/tracks/tracklist.h"
#include "undo/undo_stack.h"
#include "utils/composite_object_registry.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"
#include "utils/units.h"

#include <QUuid>

#include "helpers/arranger_object_parts.h"

#include "operations/operation_environment.h"
#include "operations/param_types.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::operations
{

/**
 * A real environment around an empty project.
 */
class ParamTypesTest : public ::testing::Test
{
protected:
  dsp::TempoMap         tempo_map_{ units::sample_rate (44100.0) };
  dsp::TempoMapWrapper  tempo_map_wrapper_{ tempo_map_ };
  utils::ObjectRegistry registry_;
  utils::ObjectRegistry app_registry_;
  utils::CompositeObjectRegistry composite_registry_{ registry_, app_registry_ };
  structure::tracks::SoloedTracksExistGetter soloed_tracks_exist_getter_{ [] {
    return false;
  } };
  structure::tracks::SingletonTracks    singleton_tracks_;
  structure::tracks::TrackCollection    track_collection_{ registry_ };
  structure::tracks::TrackRouting       track_routing_{ registry_ };
  structure::tracks::ChannelSendRouting channel_send_routing_{
    track_collection_
  };
  structure::tracks::FinalTrackDependencies factory_deps_{
    tempo_map_wrapper_,
    registry_,
    soloed_tracks_exist_getter_,
    {}
  };
  structure::tracks::TrackFactory track_factory_{
    [this] () -> structure::tracks::FinalTrackDependencies {
      return factory_deps_;
    }
  };
  undo::UndoStack undo_stack_{ [] (auto callback, bool) { callback (); } };
  structure::project::PortConnectionsManager port_connections_manager_;
  test_helpers::ArrangerObjectParts          arranger_parts_{
    tempo_map_wrapper_, registry_, track_collection_
  };
  OperationEnvironment environment_{
    composite_registry_,
    registry_,
    undo_stack_,
    track_collection_,
    track_factory_,
    track_routing_,
    channel_send_routing_,
    singleton_tracks_,
    port_connections_manager_,
    arranger_parts_.arranger_object_factory (),
    arranger_parts_.tempo_object_manager (),
    tempo_map_wrapper_,
    arranger_parts_.scenes ()
  };
};

/**
 * Asserts that @p result is a refusal of @p kind.
 */
template <typename T>
void
expect_refusal_kind (
  const std::expected<T, Refusal> &result,
  utils::RefusalKind               kind)
{
  ASSERT_FALSE (result.has_value ());
  EXPECT_EQ (result.error ().kind, kind);
}

TEST_F (ParamTypesTest, StringParamAcceptsStringWithinBounds)
{
  const auto parsed =
    StringParam<1, 128>::parse (nlohmann::json ("Intro"), environment_);
  ASSERT_TRUE (parsed.has_value ());
  EXPECT_EQ (parsed->value ().view (), "Intro");
}

TEST_F (ParamTypesTest, StringParamRefusesEmptyAndOversize)
{
  EXPECT_FALSE ((
    StringParam<1, 128>::parse (nlohmann::json (""), environment_).has_value ()));
  EXPECT_FALSE ((
    StringParam<1, 4>::parse (nlohmann::json ("too long"), environment_)
      .has_value ()));
  EXPECT_FALSE (
    (StringParam<1, 128>::parse (nlohmann::json{}, environment_).has_value ()))
    << "null (absent parameter) must be refused";
  EXPECT_FALSE ((
    StringParam<1, 128>::parse (nlohmann::json (5), environment_).has_value ()));
}

TEST_F (ParamTypesTest, StringParamRefusesInvalidUtf8)
{
  const auto parsed = StringParam<1, 128>::parse (
    nlohmann::json (std::string ("Bad\xC3\x28 name")), environment_);
  ASSERT_FALSE (parsed.has_value ());
  EXPECT_NE (parsed.error ().reason.find ("UTF-8"), std::string::npos);
}

TEST_F (ParamTypesTest, FromValueValidatesLikeParse)
{
  const auto ok =
    StringParam<1, 128>::from_value (utils::Utf8String (u8"Intro"));
  ASSERT_TRUE (ok.has_value ());
  EXPECT_EQ (ok->value ().view (), "Intro");
  EXPECT_FALSE (
    (StringParam<1, 128>::from_value (utils::Utf8String (u8"")).has_value ()));

  EXPECT_TRUE ((LimitParam::from_value (10).has_value ()));
  EXPECT_FALSE ((LimitParam::from_value (LimitParam::maximum + 1).has_value ()));

  using structure::tracks::Track;
  EXPECT_TRUE (
    (EnumParam<Track::Type>::from_value (Track::Type::Audio).has_value ()));
  EXPECT_FALSE ((
    EnumParam<Track::Type>::from_value (static_cast<Track::Type> (999))
      .has_value ()));

  EXPECT_FALSE ((TrackParam::from_value (nullptr).has_value ()));
}

TEST_F (ParamTypesTest, FromValueTakesATrackAndDerivesItsUuid)
{
  auto ref = track_factory_.create_empty_track<structure::tracks::AudioTrack> ();
  const auto parsed = TrackParam::from_value (ref.get ());
  ASSERT_TRUE (parsed.has_value ());
  EXPECT_EQ (parsed->value (), ref.get ());
  EXPECT_FALSE (parsed->uuid_string ().empty ());
}

TEST_F (ParamTypesTest, SendParamResolvesRegistryObjects)
{
  auto ref = track_factory_.create_empty_track<structure::tracks::AudioTrack> ();
  auto *     group = ref.get ()->channel ()->sends ();
  const auto send_ref = group->append_send (false);
  auto *     send = send_ref.get ();

  const auto by_value = SendParam::from_value (send);
  ASSERT_TRUE (by_value.has_value ());
  EXPECT_EQ (by_value->value (), send);
  EXPECT_EQ (
    by_value->uuid_string (),
    uuid_to_string (type_safe::get (send->get_uuid ())));

  const auto parsed =
    SendParam::parse (nlohmann::json (by_value->uuid_string ()), environment_);
  ASSERT_TRUE (parsed.has_value ());
  EXPECT_EQ (parsed->value (), send);

  const auto unknown = SendParam::parse (
    nlohmann::json ("11111111-1111-1111-1111-111111111111"), environment_);
  ASSERT_FALSE (unknown.has_value ());
  EXPECT_NE (
    unknown.error ().reason.find ("no channel send"), std::string::npos);

  EXPECT_FALSE ((SendParam::from_value (nullptr).has_value ()));
}

TEST_F (ParamTypesTest, BoolParamAcceptsOnlyBooleans)
{
  const auto parsed = BoolParam::parse (nlohmann::json (true), environment_);
  ASSERT_TRUE (parsed.has_value ());
  EXPECT_TRUE (parsed->value ());

  EXPECT_FALSE (
    (BoolParam::parse (nlohmann::json{}, environment_).has_value ()));
  EXPECT_FALSE (
    (BoolParam::parse (nlohmann::json ("yes"), environment_).has_value ()));
  EXPECT_TRUE ((BoolParam::from_value (false).has_value ()));
}

TEST_F (ParamTypesTest, AudioPortParamResolvesRegistryObjects)
{
  auto ref = track_factory_.create_empty_track<structure::tracks::AudioTrack> ();
  auto * port = &ref.get ()->get_track_processor ()->get_stereo_in_port ();

  const auto by_value = AudioPortParam::from_value (port);
  ASSERT_TRUE (by_value.has_value ());
  EXPECT_EQ (by_value->value (), port);
  EXPECT_EQ (
    by_value->uuid_string (),
    uuid_to_string (type_safe::get (port->get_uuid ())));

  const auto parsed = AudioPortParam::parse (
    nlohmann::json (by_value->uuid_string ()), environment_);
  ASSERT_TRUE (parsed.has_value ());
  EXPECT_EQ (parsed->value (), port);

  const auto unknown = AudioPortParam::parse (
    nlohmann::json ("11111111-1111-1111-1111-111111111111"), environment_);
  ASSERT_FALSE (unknown.has_value ());
  EXPECT_NE (unknown.error ().reason.find ("no audio port"), std::string::npos);

  EXPECT_FALSE ((AudioPortParam::from_value (nullptr).has_value ()));
}

TEST_F (ParamTypesTest, PortParamResolvesRegistryObjects)
{
  auto ref = track_factory_.create_empty_track<structure::tracks::AudioTrack> ();
  auto * port = &ref.get ()->get_track_processor ()->get_stereo_in_port ();

  const auto by_value = PortParam::from_value (port);
  ASSERT_TRUE (by_value.has_value ());
  EXPECT_EQ (by_value->value (), port);
  EXPECT_EQ (
    by_value->uuid_string (),
    uuid_to_string (type_safe::get (port->get_uuid ())));

  const auto parsed =
    PortParam::parse (nlohmann::json (by_value->uuid_string ()), environment_);
  ASSERT_TRUE (parsed.has_value ());
  EXPECT_EQ (parsed->value (), port);

  const auto unknown_port = PortParam::parse (
    nlohmann::json ("11111111-1111-1111-1111-111111111111"), environment_);
  ASSERT_FALSE (unknown_port.has_value ());
  EXPECT_NE (
    unknown_port.error ().reason.find ("no port with UUID"), std::string::npos);

  const auto not_a_uuid =
    PortParam::parse (nlohmann::json ("not-a-uuid"), environment_);
  ASSERT_FALSE (not_a_uuid.has_value ());
  EXPECT_NE (not_a_uuid.error ().reason.find ("not a UUID"), std::string::npos);

  EXPECT_FALSE ((PortParam::from_value (nullptr).has_value ()));
}

TEST_F (ParamTypesTest, BoundedFloatParamValidatesRange)
{
  using Param = BoundedFloatParam<-2.0, 2.0>;

  const auto parsed = Param::parse (nlohmann::json (0.5), environment_);
  ASSERT_TRUE (parsed.has_value ());
  EXPECT_DOUBLE_EQ (parsed->value (), 0.5);

  EXPECT_FALSE (
    (Param::parse (nlohmann::json ("0.5"), environment_).has_value ()));
  EXPECT_FALSE (
    (Param::parse (nlohmann::json (2.5), environment_).has_value ()));
  EXPECT_FALSE ((Param::from_value (-2.5).has_value ()));
  EXPECT_TRUE ((Param::from_value (-2.0).has_value ()));
  EXPECT_TRUE ((Param::from_value (2.0).has_value ()));

  const auto schema = Param::describe ();
  EXPECT_EQ (schema.at ("type").get<std::string> (), "number");
  EXPECT_DOUBLE_EQ (schema.at ("minimum").get<double> (), -2.0);
  EXPECT_DOUBLE_EQ (schema.at ("maximum").get<double> (), 2.0);
}

TEST_F (ParamTypesTest, TickParamAcceptsWholeAndFractionalTicks)
{
  using Ticks = TickParam<dsp::TimelineTick, 0.0, 1e12>;

  const auto zero = Ticks::parse (nlohmann::json (0), environment_);
  ASSERT_TRUE (zero.has_value ());
  EXPECT_DOUBLE_EQ (zero->value ().asDouble (), 0.0);

  const auto fractional = Ticks::parse (nlohmann::json (12.5), environment_);
  ASSERT_TRUE (fractional.has_value ());
  EXPECT_DOUBLE_EQ (fractional->value ().asDouble (), 12.5);

  const auto upper_bound = Ticks::parse (nlohmann::json (1e12), environment_);
  EXPECT_TRUE (upper_bound.has_value ());
  EXPECT_TRUE ((
    Ticks::from_value (dsp::TimelineTick{ units::ticks (960.0) }).has_value ()));

  EXPECT_TRUE (Ticks::is_required ());
  const auto schema = Ticks::describe ();
  EXPECT_EQ (schema.at ("type").get<std::string> (), "number");
  EXPECT_DOUBLE_EQ (schema.at ("minimum").get<double> (), 0.0);
  EXPECT_DOUBLE_EQ (schema.at ("maximum").get<double> (), 1e12);
}

TEST_F (ParamTypesTest, TickParamRefusesValuesOutsideItsRange)
{
  using Ticks = TickParam<dsp::TimelineTick, 0.0, 1e12>;

  const auto absent = Ticks::parse (nlohmann::json{}, environment_);
  ASSERT_FALSE (absent.has_value ());
  EXPECT_EQ (absent.error ().kind, utils::RefusalKind::MissingParameter);

  const auto text = Ticks::parse (nlohmann::json ("960"), environment_);
  ASSERT_FALSE (text.has_value ());
  EXPECT_EQ (text.error ().kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (text.error ().reason.find ("number of ticks"), std::string::npos);

  const auto negative = Ticks::parse (nlohmann::json (-1), environment_);
  ASSERT_FALSE (negative.has_value ());
  EXPECT_EQ (negative.error ().kind, utils::RefusalKind::OutOfRange);

  // the range end plus 1 is exactly representable as a double
  const auto too_large = Ticks::parse (nlohmann::json (1e12 + 1), environment_);
  ASSERT_FALSE (too_large.has_value ());
  EXPECT_EQ (too_large.error ().kind, utils::RefusalKind::OutOfRange);

  EXPECT_FALSE ((
    Ticks::from_value (dsp::TimelineTick{ units::ticks (-0.5) }).has_value ()));
  EXPECT_FALSE ((
    Ticks::from_value (dsp::TimelineTick{ units::ticks (1e12 + 1) })
      .has_value ()));
}

// The tick space and the range of a TickParam are its template
// arguments
TEST_F (ParamTypesTest, TickParamTakesItsSpaceAndRangeAsTemplateArguments)
{
  using ClipTicks = TickParam<dsp::ContentTick, -960.0, 960.0>;

  static_assert (std::same_as<ClipTicks::ValueType, dsp::ContentTick>);

  const auto negative = ClipTicks::parse (nlohmann::json (-480), environment_);
  ASSERT_TRUE (negative.has_value ());
  EXPECT_DOUBLE_EQ (negative->value ().asDouble (), -480.0);

  const auto below = ClipTicks::parse (nlohmann::json (-961), environment_);
  ASSERT_FALSE (below.has_value ());
  EXPECT_EQ (below.error ().kind, utils::RefusalKind::OutOfRange);

  const auto schema = ClipTicks::describe ();
  EXPECT_DOUBLE_EQ (schema.at ("minimum").get<double> (), -960.0);
  EXPECT_DOUBLE_EQ (schema.at ("maximum").get<double> (), 960.0);
}

TEST_F (ParamTypesTest, HexColorParamAcceptsSixDigitHex)
{
  const auto parsed =
    HexColorParam::parse (nlohmann::json ("#ff5588"), environment_);
  ASSERT_TRUE (parsed.has_value ());
  EXPECT_NEAR (parsed->value ().red_, 0xff / 255.0f, 1e-6f);
  EXPECT_NEAR (parsed->value ().green_, 0x55 / 255.0f, 1e-6f);
  EXPECT_NEAR (parsed->value ().blue_, 0x88 / 255.0f, 1e-6f);
  EXPECT_NEAR (parsed->value ().alpha_, 1.0f, 1e-6f);
  EXPECT_EQ (
    HexColorParam::describe ().at ("pattern").get<std::string> (),
    "^#[0-9a-fA-F]{6}$");
}

TEST_F (ParamTypesTest, HexColorParamRefusesNonHexStrings)
{
  for (
    const char * bad :
    { "red", "#ff", "#f58", "#gg5588", "ff5588", "#ff558", "#ff5588cc" })
    {
      EXPECT_FALSE ((
        HexColorParam::parse (nlohmann::json (bad), environment_).has_value ()))
        << bad;
    }
}

TEST_F (ParamTypesTest, LimitParamDefaultsWhenAbsentAndValidatesRange)
{
  const auto absent = LimitParam::parse (nlohmann::json{}, environment_);
  ASSERT_TRUE (absent.has_value ());
  EXPECT_EQ (absent->value (), LimitParam::default_value);

  const auto present = LimitParam::parse (nlohmann::json (10), environment_);
  ASSERT_TRUE (present.has_value ());
  EXPECT_EQ (present->value (), 10);

  EXPECT_FALSE (
    (LimitParam::parse (nlohmann::json (0), environment_).has_value ()));
  EXPECT_FALSE ((
    LimitParam::parse (nlohmann::json (LimitParam::maximum + 1), environment_)
      .has_value ()));

  // A number outside int's range must be refused, not wrapped into it
  const auto wrapped = LimitParam::parse (
    nlohmann::json (4294967296LL + LimitParam::maximum), environment_);
  ASSERT_FALSE (wrapped.has_value ());
  EXPECT_EQ (wrapped.error ().kind, utils::RefusalKind::OutOfRange);
}

TEST_F (ParamTypesTest, EnumParamAcceptsKnownNamesAndRefusesUnknown)
{
  using structure::tracks::Track;

  const auto audio =
    EnumParam<Track::Type>::parse (nlohmann::json ("Audio"), environment_);
  ASSERT_TRUE (audio.has_value ());
  EXPECT_EQ (audio->value (), Track::Type::Audio);

  const auto lowercase =
    EnumParam<Track::Type>::parse (nlohmann::json ("audio"), environment_);
  ASSERT_FALSE (lowercase.has_value ());
  const auto reason = lowercase.error ().reason;
  EXPECT_NE (reason.find ("'audio'"), std::string::npos);
  EXPECT_NE (reason.find ("Audio"), std::string::npos);

  const auto numeric =
    EnumParam<Track::Type>::parse (nlohmann::json (0), environment_);
  ASSERT_FALSE (numeric.has_value ());
  EXPECT_NE (
    numeric.error ().reason.find ("expected a name"), std::string::npos);
}

TEST_F (ParamTypesTest, EnumParamSchemaListsAllNames)
{
  using structure::tracks::Track;
  const auto schema = EnumParam<Track::Type>::describe ();
  EXPECT_EQ (schema.at ("type").get<std::string> (), "string");

  const auto &names = schema.at ("enum");
  ASSERT_EQ (names.size (), magic_enum::enum_count<Track::Type> ());
  bool found_audio = false;
  for (const auto &name : names)
    {
      found_audio |= name.get<std::string> () == "Audio";
    }
  EXPECT_TRUE (found_audio);
}

TEST_F (ParamTypesTest, MusicalNoteParamTakesTheNamesAndTheSharpAndFlatSpellings)
{
  for (const auto &entry : magic_enum::enum_entries<dsp::MusicalNote> ())
    {
      const auto named = MusicalNoteParam::parse (
        nlohmann::json (std::string (entry.second)), environment_);
      ASSERT_TRUE (named.has_value ()) << entry.second;
      EXPECT_EQ (named->value (), entry.first);
    }

  // "C#" and "Db" name the note that "CSharp" names
  const auto sharp =
    MusicalNoteParam::parse (nlohmann::json ("C#"), environment_);
  ASSERT_TRUE (sharp.has_value ());
  EXPECT_EQ (sharp->value (), dsp::MusicalNote::CSharp);
  const auto flat =
    MusicalNoteParam::parse (nlohmann::json ("Db"), environment_);
  ASSERT_TRUE (flat.has_value ());
  EXPECT_EQ (flat->value (), dsp::MusicalNote::CSharp);
  const auto bass =
    MusicalNoteParam::parse (nlohmann::json ("Bb"), environment_);
  ASSERT_TRUE (bass.has_value ());
  EXPECT_EQ (bass->value (), dsp::MusicalNote::ASharp);

  // the spellings are exact: a lowercase name and a number are refused
  const auto lowercase =
    MusicalNoteParam::parse (nlohmann::json ("c"), environment_);
  ASSERT_FALSE (lowercase.has_value ());
  EXPECT_EQ (lowercase.error ().kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (lowercase.error ().reason.find ("'c'"), std::string::npos);
  EXPECT_NE (lowercase.error ().reason.find ("Db"), std::string::npos);
  const auto numeric =
    MusicalNoteParam::parse (nlohmann::json (1), environment_);
  ASSERT_FALSE (numeric.has_value ());
  EXPECT_NE (
    numeric.error ().reason.find ("expected a note name"), std::string::npos);
  const auto missing = MusicalNoteParam::parse (nlohmann::json (), environment_);
  ASSERT_FALSE (missing.has_value ());
  EXPECT_EQ (missing.error ().kind, utils::RefusalKind::MissingParameter);
}

TEST_F (ParamTypesTest, MusicalNoteParamSchemaListsEachNoteWithItsOtherSpellings)
{
  const auto schema = MusicalNoteParam::describe ();
  EXPECT_EQ (schema.at ("type").get<std::string> (), "string");

  const auto &names = schema.at ("enum");
  ASSERT_EQ (names.size (), magic_enum::enum_count<dsp::MusicalNote> () + 10);
  EXPECT_EQ (names[0].get<std::string> (), "C");
  EXPECT_EQ (names[1].get<std::string> (), "CSharp");
  EXPECT_EQ (names[2].get<std::string> (), "C#");
  EXPECT_EQ (names[3].get<std::string> (), "Db");
  EXPECT_EQ (names[4].get<std::string> (), "D");
  EXPECT_EQ (names.back ().get<std::string> (), "B");

  // every listed spelling parses
  for (const auto &name : names)
    {
      EXPECT_TRUE (MusicalNoteParam::parse (name, environment_).has_value ())
        << name.dump ();
    }
}

TEST_F (
  ParamTypesTest,
  MusicalNoteParamFromValueRefusesAValueOutsideTheEnumeration)
{
  ASSERT_TRUE (MusicalNoteParam::from_value (dsp::MusicalNote::B).has_value ());

  const auto outside =
    MusicalNoteParam::from_value (static_cast<dsp::MusicalNote> (12));
  ASSERT_FALSE (outside.has_value ());
  EXPECT_EQ (outside.error ().kind, utils::RefusalKind::InvalidParameter);
}

TEST_F (ParamTypesTest, TrackParamRefusesNonUuidInput)
{
  const auto parsed =
    TrackParam::parse (nlohmann::json ("not-a-uuid"), environment_);
  ASSERT_FALSE (parsed.has_value ());
  EXPECT_NE (parsed.error ().reason.find ("not a UUID"), std::string::npos);
}

TEST_F (ParamTypesTest, TrackParamRefusesUuidNotInCollection)
{
  const auto parsed = TrackParam::parse (
    nlohmann::json ("123e4567-e89b-12d3-a456-426614174000"), environment_);
  ASSERT_FALSE (parsed.has_value ());
  EXPECT_NE (
    parsed.error ().reason.find ("no track with UUID"), std::string::npos);
}

// UuidParam takes a UUID in any of its string forms and gives it back
// in the form of reports
TEST_F (ParamTypesTest, UuidParamTakesAUUIDInAnyOfStringForms)
{
  const auto plain = UuidParam::parse (
    nlohmann::json ("123e4567-e89b-12d3-a456-426614174000"), environment_);
  ASSERT_TRUE (plain.has_value ());
  EXPECT_EQ (plain->uuid_string (), "123e4567-e89b-12d3-a456-426614174000");

  const auto braced = UuidParam::parse (
    nlohmann::json ("{123E4567-E89B-12D3-A456-426614174000}"), environment_);
  ASSERT_TRUE (braced.has_value ());
  EXPECT_EQ (braced->uuid_string (), "123e4567-e89b-12d3-a456-426614174000");
}

TEST_F (ParamTypesTest, UuidParamRefusesAValueThatIsNoUUID)
{
  const auto not_a_uuid =
    UuidParam::parse (nlohmann::json ("not-a-uuid"), environment_);
  ASSERT_FALSE (not_a_uuid.has_value ());
  EXPECT_EQ (not_a_uuid.error ().kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (not_a_uuid.error ().reason.find ("not a UUID"), std::string::npos);

  const auto absent = UuidParam::parse (nlohmann::json{}, environment_);
  ASSERT_FALSE (absent.has_value ());
  EXPECT_EQ (absent.error ().kind, utils::RefusalKind::MissingParameter);

  const auto number = UuidParam::parse (nlohmann::json (5), environment_);
  ASSERT_FALSE (number.has_value ());
  EXPECT_EQ (number.error ().kind, utils::RefusalKind::InvalidParameter);

  EXPECT_FALSE (UuidParam::from_value (QUuid{}).has_value ());
}

TEST_F (ParamTypesTest, UuidParamDescribesARequiredUUIDString)
{
  const auto schema = UuidParam::describe ();
  EXPECT_EQ (schema.at ("type"), "string");
  EXPECT_EQ (schema.at ("format"), "uuid");
  EXPECT_TRUE (UuidParam::is_required ());
}

TEST_F (ParamTypesTest, SelectionScopeParamAcceptsTheWireNames)
{
  for (const auto scope : kSelectionScopes)
    {
      const auto parsed = SelectionScopeParam::parse (
        nlohmann::json (to_string (scope)), environment_);
      ASSERT_TRUE (parsed.has_value ()) << to_string (scope);
      EXPECT_EQ (parsed->value (), scope);
    }

  const auto numeric =
    SelectionScopeParam::parse (nlohmann::json (1), environment_);
  ASSERT_FALSE (numeric.has_value ());
  EXPECT_EQ (numeric.error ().kind, utils::RefusalKind::InvalidParameter);

  const auto missing =
    SelectionScopeParam::parse (nlohmann::json{}, environment_);
  ASSERT_FALSE (missing.has_value ());
  EXPECT_EQ (missing.error ().kind, utils::RefusalKind::MissingParameter);

  EXPECT_TRUE (SelectionScopeParam::is_required ());
  const auto schema = SelectionScopeParam::describe ();
  EXPECT_EQ (schema.at ("type").get<std::string> (), "string");
  EXPECT_EQ (schema.at ("enum").size (), kSelectionScopes.size ());
}

TEST_F (ParamTypesTest, SelectionScopeRoundTripsThroughItsWireName)
{
  for (const auto scope : kSelectionScopes)
    {
      const auto parsed = selection_scope_from_string (to_string (scope));
      ASSERT_TRUE (parsed.has_value ());
      EXPECT_EQ (*parsed, scope);
    }
  EXPECT_FALSE (selection_scope_from_string ("MidiEditor").has_value ());
}

TEST_F (ParamTypesTest, SelectionRefTakesNoValue)
{
  using Ref = SelectionRef<SelectionScope::Timeline>;

  // a value is refused: the parameter takes its objects from the session
  const auto valued = Ref::parse (nlohmann::json ("a-uuid"), environment_);
  ASSERT_FALSE (valued.has_value ());
  EXPECT_EQ (valued.error ().kind, utils::RefusalKind::InvalidParameter);

  // this environment has no views, so it holds no selection
  const auto absent = Ref::parse (nlohmann::json{}, environment_);
  ASSERT_FALSE (absent.has_value ());
  EXPECT_EQ (absent.error ().kind, utils::RefusalKind::Unavailable);

  EXPECT_FALSE (Ref::is_required ());
  EXPECT_EQ (Ref::describe ().at ("type").get<std::string> (), "null");

  // a caller that holds the selection passes it directly
  const auto direct = Ref::from_value (
    std::vector<ObjectRef>{
      { "a", "track" }
  });
  ASSERT_TRUE (direct.has_value ());
  ASSERT_EQ (direct->items ().size (), 1);
  EXPECT_EQ (direct->items ().front ().uuid, "a");
}

TEST_F (ParamTypesTest, SelectionScopeParamRejectsAValueOutsideTheEnumeration)
{
  const auto outside = static_cast<SelectionScope> (kSelectionScopes.size ());
  const auto rejected = SelectionScopeParam::from_value (outside);
  ASSERT_FALSE (rejected.has_value ());
  EXPECT_EQ (rejected.error ().kind, utils::RefusalKind::InvalidParameter);

  for (const auto scope : kSelectionScopes)
    {
      const auto accepted = SelectionScopeParam::from_value (scope);
      ASSERT_TRUE (accepted.has_value ());
      EXPECT_EQ (accepted->value (), scope);
    }
}

TEST_F (ParamTypesTest, BoundedIntParamValidatesItsRange)
{
  using Param = BoundedIntParam<1, 128>;
  const auto parsed = Param::parse (nlohmann::json (8), environment_);
  ASSERT_TRUE (parsed.has_value ());
  EXPECT_EQ (parsed->value (), 8);

  const auto outside = Param::parse (nlohmann::json (129), environment_);
  ASSERT_FALSE (outside.has_value ());
  EXPECT_EQ (outside.error ().kind, utils::RefusalKind::OutOfRange);

  const auto not_a_number = Param::parse (nlohmann::json ("8"), environment_);
  ASSERT_FALSE (not_a_number.has_value ());
  EXPECT_EQ (not_a_number.error ().kind, utils::RefusalKind::InvalidParameter);

  const auto absent = Param::parse (nlohmann::json{}, environment_);
  ASSERT_FALSE (absent.has_value ());
  EXPECT_EQ (absent.error ().kind, utils::RefusalKind::MissingParameter);

  // An unsigned number above INT64_MAX is refused as out of range
  const auto huge = Param::parse (
    nlohmann::json (std::uint64_t{ 18446744073709551615ULL }), environment_);
  ASSERT_FALSE (huge.has_value ());
  EXPECT_EQ (huge.error ().kind, utils::RefusalKind::OutOfRange);

  EXPECT_FALSE ((Param::from_value (0).has_value ()));
}

TEST_F (ParamTypesTest, OptionalParamTakesAnAbsentValue)
{
  using Param = OptionalParam<BoundedIntParam<0, 127>>;
  const auto absent = Param::parse (nlohmann::json{}, environment_);
  ASSERT_TRUE (absent.has_value ());
  EXPECT_FALSE (absent->value ().has_value ());

  const auto given = Param::parse (nlohmann::json (90), environment_);
  ASSERT_TRUE (given.has_value ());
  ASSERT_TRUE (given->value ().has_value ());
  EXPECT_EQ (*given->value (), 90);

  const auto outside = Param::parse (nlohmann::json (128), environment_);
  ASSERT_FALSE (outside.has_value ());
  EXPECT_EQ (outside.error ().kind, utils::RefusalKind::OutOfRange);

  EXPECT_FALSE (Param::is_required ());
  EXPECT_EQ (Param::describe (), (BoundedIntParam<0, 127>::describe ()));
}

TEST_F (ParamTypesTest, ArrayParamValidatesEachElement)
{
  using Param = ArrayParam<BoundedIntParam<0, 127>, 1, 3>;
  const auto parsed =
    Param::parse (nlohmann::json::array ({ 1, 2, 3 }), environment_);
  ASSERT_TRUE (parsed.has_value ());
  ASSERT_EQ (parsed->value ().size (), 3u);
  EXPECT_EQ (parsed->value ().back (), 3);

  const auto too_many =
    Param::parse (nlohmann::json::array ({ 1, 2, 3, 4 }), environment_);
  ASSERT_FALSE (too_many.has_value ());
  EXPECT_EQ (too_many.error ().kind, utils::RefusalKind::OutOfRange);

  const auto empty = Param::parse (nlohmann::json::array (), environment_);
  ASSERT_FALSE (empty.has_value ());
  EXPECT_EQ (empty.error ().kind, utils::RefusalKind::OutOfRange);

  const auto bad_element =
    Param::parse (nlohmann::json::array ({ 1, 200 }), environment_);
  ASSERT_FALSE (bad_element.has_value ());
  EXPECT_NE (bad_element.error ().reason.find ("element 1"), std::string::npos);

  const auto not_an_array = Param::parse (nlohmann::json (1), environment_);
  ASSERT_FALSE (not_an_array.has_value ());
}

TEST_F (ParamTypesTest, MidiNoteSpecParamParsesItsFieldsAndValidatesTheNote)
{
  const nlohmann::json note{
    { "pitch",        60    },
    { "velocity",     90    },
    { "midi_channel", 0     },
    { "start_ticks",  0.0   },
    { "length_ticks", 480.0 }
  };
  const auto parsed = MidiNoteSpecParam::parse (note, environment_);
  ASSERT_TRUE (parsed.has_value ()) << parsed.error ().reason;
  EXPECT_EQ (parsed->value ().pitch, 60);
  // the value of the parameter holds the end of the note
  EXPECT_DOUBLE_EQ (parsed->value ().end_ticks.in (units::ticks), 480.0);

  auto without_velocity = note;
  without_velocity.erase ("velocity");
  const auto missing = MidiNoteSpecParam::parse (without_velocity, environment_);
  ASSERT_FALSE (missing.has_value ());
  EXPECT_EQ (missing.error ().kind, utils::RefusalKind::MissingParameter);

  // a length below one tick is refused on the JSON path and on the typed
  // path
  auto no_length = note;
  no_length["length_ticks"] = 0.0;
  const auto zero = MidiNoteSpecParam::parse (no_length, environment_);
  ASSERT_FALSE (zero.has_value ());
  EXPECT_EQ (zero.error ().kind, utils::RefusalKind::OutOfRange);
  dsp::MidiFile::Note no_length_note;
  no_length_note.pitch = 60;
  no_length_note.velocity = 90;
  const auto zero_typed = MidiNoteSpecParam::from_value (no_length_note);
  ASSERT_FALSE (zero_typed.has_value ());
  EXPECT_EQ (zero_typed.error ().kind, utils::RefusalKind::OutOfRange);

  // A position outside the bounds of the tick parameters is refused on
  // the typed path too, as it is on the JSON path
  dsp::MidiFile::Note too_far = no_length_note;
  too_far.start_ticks = units::ticks (480.0);
  too_far.end_ticks = units::ticks (1e12 + 1);
  EXPECT_FALSE (MidiNoteSpecParam::from_value (too_far).has_value ());
  const nlohmann::json too_far_note{
    { "pitch",        60         },
    { "velocity",     90         },
    { "midi_channel", 0          },
    { "start_ticks",  1e12 - 480 },
    { "length_ticks", 960        }
  };
  const auto too_far_parsed = MidiNotesParam::parse (
    nlohmann::json::array ({ too_far_note }), environment_);
  ASSERT_FALSE (too_far_parsed.has_value ());
  EXPECT_EQ (too_far_parsed.error ().kind, utils::RefusalKind::OutOfRange);

  // The schema states the bounds of every field
  const auto  schema = MidiNoteSpecParam::describe ();
  const auto &start = schema.at ("properties").at ("start_ticks");
  EXPECT_EQ (start.at ("type").get<std::string> (), "number");
  EXPECT_DOUBLE_EQ (start.at ("minimum").get<double> (), 0.0);
  EXPECT_DOUBLE_EQ (start.at ("maximum").get<double> (), 1e12);
  const auto &length = schema.at ("properties").at ("length_ticks");
  EXPECT_DOUBLE_EQ (length.at ("minimum").get<double> (), 1.0);
  EXPECT_DOUBLE_EQ (length.at ("maximum").get<double> (), 1e12);
  EXPECT_EQ (
    schema.at ("required"),
    (nlohmann::json::array (
      { "pitch", "velocity", "midi_channel", "start_ticks", "length_ticks" })));
}

TEST_F (ParamTypesTest, TickLengthParamTakesALengthFromOneTickToTheTickBound)
{
  for (const auto accepted : { 1.0, 480.5 })
    {
      const auto parsed =
        TickLengthParam::parse (nlohmann::json (accepted), environment_);
      ASSERT_TRUE (parsed.has_value ());
      EXPECT_DOUBLE_EQ (parsed->value ().in (units::ticks), accepted);
    }

  // one tick is the smallest length of an arranger object
  for (const auto length : { 0.0, 0.5, -1.0, 1e12 + 1 })
    {
      const auto refused = TickLengthParam::from_value (units::ticks (length));
      ASSERT_FALSE (refused.has_value ()) << length;
      EXPECT_EQ (refused.error ().kind, utils::RefusalKind::OutOfRange);
    }
  EXPECT_FALSE (
    TickLengthParam::parse (nlohmann::json ("long"), environment_).has_value ());
  const auto schema = TickLengthParam::describe ();
  EXPECT_EQ (schema.at ("type").get<std::string> (), "number");
  EXPECT_DOUBLE_EQ (schema.at ("minimum").get<double> (), 1.0);
  EXPECT_DOUBLE_EQ (schema.at ("maximum").get<double> (), 1e12);
}

TEST_F (ParamTypesTest, ChordSpecParamParsesItsFieldsAndValidatesTheChord)
{
  // D minor 7 with the bass note A, first inversion
  const nlohmann::json chord{
    { "ticks",        480       },
    { "root_note",    "D"       },
    { "chord_type",   "Minor"   },
    { "chord_accent", "Seventh" },
    { "bass_note",    "A"       },
    { "inversion",    1         }
  };
  const auto parsed = ChordSpecParam::parse (chord, environment_);
  ASSERT_TRUE (parsed.has_value ()) << parsed.error ().reason;
  const auto &value = parsed->value ();
  EXPECT_DOUBLE_EQ (value.ticks.in (units::ticks), 480.0);
  EXPECT_EQ (value.root_note, dsp::MusicalNote::D);
  EXPECT_EQ (value.chord_type, dsp::ChordType::Minor);
  EXPECT_EQ (value.chord_accent, dsp::ChordAccent::Seventh);
  EXPECT_EQ (value.bass_note, dsp::MusicalNote::A);
  EXPECT_EQ (value.inversion, 1);

  // the bass note is optional
  auto without_bass = chord;
  without_bass.erase ("bass_note");
  const auto no_bass = ChordSpecParam::parse (without_bass, environment_);
  ASSERT_TRUE (no_bass.has_value ());
  EXPECT_FALSE (no_bass->value ().bass_note.has_value ());

  // a missing field and an unknown name are refused with the name of the
  // field
  auto without_type = chord;
  without_type.erase ("chord_type");
  const auto missing = ChordSpecParam::parse (without_type, environment_);
  ASSERT_FALSE (missing.has_value ());
  EXPECT_EQ (missing.error ().kind, utils::RefusalKind::MissingParameter);
  EXPECT_NE (missing.error ().reason.find ("chord_type"), std::string::npos);
  auto unknown_root = chord;
  unknown_root["root_note"] = "H";
  const auto unknown = ChordSpecParam::parse (unknown_root, environment_);
  ASSERT_FALSE (unknown.has_value ());
  EXPECT_EQ (unknown.error ().kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (unknown.error ().reason.find ("root_note"), std::string::npos);

  // An inversion outside the range of the chord is refused on both
  // paths, and a negative one within it is taken (the chord runs from
  // -3 to 3)
  for (const auto inversion : { -16, 16 })
    {
      SCOPED_TRACE (inversion);
      auto out_of_range = chord;
      out_of_range["inversion"] = inversion;
      const auto refused = ChordSpecParam::parse (out_of_range, environment_);
      ASSERT_FALSE (refused.has_value ());
      EXPECT_EQ (refused.error ().kind, utils::RefusalKind::OutOfRange);
      auto typed = value;
      typed.inversion = inversion;
      const auto refused_typed = ChordSpecParam::from_value (typed);
      ASSERT_FALSE (refused_typed.has_value ());
      EXPECT_EQ (refused_typed.error ().kind, utils::RefusalKind::OutOfRange);
    }
  auto negative = chord;
  negative["inversion"] = -3;
  const auto parsed_negative = ChordSpecParam::parse (negative, environment_);
  ASSERT_TRUE (parsed_negative.has_value ()) << parsed_negative.error ().reason;
  EXPECT_EQ (parsed_negative->value ().inversion, -3);
  auto typed_negative = value;
  typed_negative.inversion = -3;
  const auto negative_typed = ChordSpecParam::from_value (typed_negative);
  ASSERT_TRUE (negative_typed.has_value ());
  EXPECT_EQ (negative_typed->value ().inversion, -3);

  // the schema names the required fields
  const auto required = ChordSpecParam::describe ().at ("required");
  EXPECT_FALSE (std::ranges::contains (required, nlohmann::json ("bass_note")));
  EXPECT_TRUE (std::ranges::contains (required, nlohmann::json ("inversion")));
}

TEST_F (
  ParamTypesTest,
  AutomationPointSpecParamParsesItsFieldsAndValidatesThePoint)
{
  const nlohmann::json point{
    { "ticks", 240  },
    { "value", 0.25 }
  };
  const auto parsed = AutomationPointSpecParam::parse (point, environment_);
  ASSERT_TRUE (parsed.has_value ());
  EXPECT_DOUBLE_EQ (parsed->value ().ticks.in (units::ticks), 240.0);
  EXPECT_DOUBLE_EQ (parsed->value ().value, 0.25);

  auto too_much = point;
  too_much["value"] = 1.5;
  const auto refused = AutomationPointSpecParam::parse (too_much, environment_);
  ASSERT_FALSE (refused.has_value ());
  EXPECT_EQ (refused.error ().kind, utils::RefusalKind::OutOfRange);
  EXPECT_FALSE (
    AutomationPointSpecParam::from_value (
      { .ticks = units::ticks (0.0), .value = 1.5 })
      .has_value ());
}

TEST_F (ParamTypesTest, RegistryObjectParamResolvesARegisteredObjectOfItsType)
{
  auto clip_ref = utils::create_object<structure::arrangement::MidiClip> (
    registry_, tempo_map_wrapper_, registry_);
  auto * clip = clip_ref.get ();

  const auto by_value = MidiClipParam::from_value (clip);
  ASSERT_TRUE (by_value.has_value ());
  EXPECT_EQ (by_value->value (), clip);

  const auto parsed = MidiClipParam::parse (
    nlohmann::json (by_value->uuid_string ()), environment_);
  ASSERT_TRUE (parsed.has_value ());
  EXPECT_EQ (parsed->value (), clip);

  auto track_ref =
    track_factory_.create_empty_track<structure::tracks::AudioTrack> ();
  const auto other_type = MidiClipParam::parse (
    nlohmann::json (
      uuid_to_string (type_safe::get (track_ref.get ()->get_uuid ()))),
    environment_);
  ASSERT_FALSE (other_type.has_value ());
  EXPECT_NE (other_type.error ().reason.find ("midi clip"), std::string::npos);

  EXPECT_FALSE ((MidiClipParam::from_value (nullptr).has_value ()));
}

TEST_F (ParamTypesTest, VariantParamTakesAnObjectOfEachKindAndRefusesAnother)
{
  using Owner = ClipOwnerParam;
  auto track_ref =
    track_factory_.create_empty_track<structure::tracks::AudioTrack> ();
  auto * track = track_ref.get ();
  track_collection_.add_track (track_ref);
  track->lanes ()->create_missing_lanes (0);
  auto * lane = track->lanes ()->at (0);
  auto   slot_ref =
    utils::create_object<structure::scenes::ClipSlot> (registry_, registry_);
  auto * slot = slot_ref.get ();
  auto   clip_ref = utils::create_object<structure::arrangement::MidiClip> (
    registry_, tempo_map_wrapper_, registry_);
  const auto clip_id =
    uuid_to_string (type_safe::get (clip_ref.get ()->get_uuid ()));

  // the schema has one branch per kind
  const auto  schema = Owner::describe ();
  const auto &branches = schema.at ("anyOf");
  ASSERT_EQ (branches.size (), 3u);
  EXPECT_EQ (branches.at (0).at ("description").get<std::string> (), "a track");
  EXPECT_EQ (
    branches.at (1).at ("description").get<std::string> (), "a track lane");
  EXPECT_EQ (branches.at (2).at ("format").get<std::string> (), "uuid");

  const auto parsed = [&] (const auto &object) {
    return Owner::parse (
      nlohmann::json (uuid_to_string (type_safe::get (object.get_uuid ()))),
      environment_);
  };
  const auto track_value = parsed (*track);
  ASSERT_TRUE (track_value.has_value ()) << track_value.error ().reason;
  EXPECT_EQ (
    std::get<structure::tracks::Track *> (track_value->value ()), track);
  const auto lane_value = parsed (*lane);
  ASSERT_TRUE (lane_value.has_value ());
  EXPECT_EQ (
    std::get<structure::tracks::TrackLane *> (lane_value->value ()), lane);
  const auto slot_value = parsed (*slot);
  ASSERT_TRUE (slot_value.has_value ());
  EXPECT_EQ (
    std::get<structure::scenes::ClipSlot *> (slot_value->value ()), slot);

  // a registered object of another kind
  const auto other_kind = parsed (*clip_ref.get ());
  ASSERT_FALSE (other_kind.has_value ());
  EXPECT_EQ (other_kind.error ().kind, utils::RefusalKind::NotFound);
  EXPECT_EQ (
    other_kind.error ().reason,
    "no track, track lane or clip slot with UUID " + clip_id);
  // A value that is not a UUID names the cause
  const auto no_uuid = Owner::parse (nlohmann::json ("piano"), environment_);
  ASSERT_FALSE (no_uuid.has_value ());
  EXPECT_EQ (no_uuid.error ().kind, utils::RefusalKind::InvalidParameter);
  const auto missing = Owner::parse (nlohmann::json (nullptr), environment_);
  ASSERT_FALSE (missing.has_value ());
  EXPECT_EQ (missing.error ().kind, utils::RefusalKind::MissingParameter);

  // a pointer given directly
  const auto by_value = Owner::from_value (Owner::ValueType (lane));
  ASSERT_TRUE (by_value.has_value ());
  EXPECT_EQ (
    std::get<structure::tracks::TrackLane *> (by_value->value ()), lane);
  const auto null = Owner::from_value (
    Owner::ValueType (static_cast<structure::tracks::TrackLane *> (nullptr)));
  ASSERT_FALSE (null.has_value ());
  EXPECT_EQ (null.error ().kind, utils::RefusalKind::MissingParameter);
}

TEST_F (ParamTypesTest, MidiFunctionParamParsesAndValidatesEveryKind)
{
  using structure::arrangement::MidiFunction;

  const auto  schema = MidiFunctionParam::describe ();
  const auto &branches = schema.at ("anyOf");
  ASSERT_EQ (branches.size (), 8u);
  for (const auto &branch : branches)
    {
      EXPECT_EQ (branch.at ("type"), "object");
      EXPECT_EQ (branch.at ("additionalProperties"), false);
      EXPECT_EQ (branch.at ("required"), nlohmann::json::array ({ "kind" }));
      EXPECT_EQ (branch.at ("properties").at ("kind").at ("enum").size (), 1u);
    }

  // Defaults for parameterized kinds
  const auto default_cresc = MidiFunctionParam::parse (
    nlohmann::json{
      { "kind", "crescendo" }
  },
    environment_);
  ASSERT_TRUE (default_cresc.has_value ()) << default_cresc.error ().reason;
  const auto * cresc =
    std::get_if<MidiFunction::Crescendo> (&default_cresc->value ());
  ASSERT_NE (cresc, nullptr);
  EXPECT_EQ (cresc->start_vel, 1);
  EXPECT_EQ (cresc->end_vel, 127);
  EXPECT_EQ (cresc->curve_algo, dsp::CurveOptions::Algorithm::SuperEllipse);
  EXPECT_DOUBLE_EQ (cresc->curviness, 0.5);

  // Explicit options for crescendo, flam, and strum
  const auto custom_cresc = MidiFunctionParam::parse (
    nlohmann::json{
      { "kind",            "crescendo" },
      { "start_velocity",  20          },
      { "end_velocity",    100         },
      { "curve_algorithm", "Exponent"  },
      { "curviness",       -0.25       },
  },
    environment_);
  ASSERT_TRUE (custom_cresc.has_value ()) << custom_cresc.error ().reason;
  const auto * custom_c =
    std::get_if<MidiFunction::Crescendo> (&custom_cresc->value ());
  ASSERT_NE (custom_c, nullptr);
  EXPECT_EQ (custom_c->start_vel, 20);
  EXPECT_EQ (custom_c->end_vel, 100);
  EXPECT_EQ (custom_c->curve_algo, dsp::CurveOptions::Algorithm::Exponent);
  EXPECT_DOUBLE_EQ (custom_c->curviness, -0.25);

  const auto flam = MidiFunctionParam::parse (
    nlohmann::json{
      { "kind",     "flam" },
      { "time_ms",  -25.0  },
      { "velocity", 80     }
  },
    environment_);
  ASSERT_TRUE (flam.has_value ()) << flam.error ().reason;
  const auto * flam_v = std::get_if<MidiFunction::Flam> (&flam->value ());
  ASSERT_NE (flam_v, nullptr);
  EXPECT_DOUBLE_EQ (flam_v->time.in (units::seconds), -0.025);
  EXPECT_EQ (flam_v->vel, 80);

  const auto strum = MidiFunctionParam::parse (
    nlohmann::json{
      { "kind",            "strum" },
      { "ascending",       false   },
      { "curve_algorithm", "Vital" },
      { "curviness",       0.0     },
      { "time_ms",         120.0   },
  },
    environment_);
  ASSERT_TRUE (strum.has_value ()) << strum.error ().reason;
  const auto * strum_v = std::get_if<MidiFunction::Strum> (&strum->value ());
  ASSERT_NE (strum_v, nullptr);
  EXPECT_FALSE (strum_v->ascending);
  EXPECT_EQ (strum_v->curve_algo, dsp::CurveOptions::Algorithm::Vital);
  EXPECT_DOUBLE_EQ (strum_v->curviness, 0.0);
  EXPECT_DOUBLE_EQ (strum_v->time.in (units::seconds), 0.120);

  // All parameterless kinds parse cleanly
  for (
    const auto name :
    { "flip_horizontal", "flip_vertical", "legato", "portato", "staccato" })
    {
      const auto parsed = MidiFunctionParam::parse (
        nlohmann::json{
          { "kind", name }
      },
        environment_);
      EXPECT_TRUE (parsed.has_value ()) << name;
    }

  // Missing, non-object, unknown kind, unknown field, out-of-range refusals
  expect_refusal_kind (
    MidiFunctionParam::parse (nlohmann::json{}, environment_),
    utils::RefusalKind::MissingParameter);
  expect_refusal_kind (
    MidiFunctionParam::parse (nlohmann::json ("staccato"), environment_),
    utils::RefusalKind::InvalidParameter);
  expect_refusal_kind (
    MidiFunctionParam::parse (nlohmann::json::object (), environment_),
    utils::RefusalKind::MissingParameter);

  const nlohmann::json unknown_kind{
    { "kind", "flip-horizontal" }
  };
  expect_refusal_kind (
    MidiFunctionParam::parse (unknown_kind, environment_),
    utils::RefusalKind::InvalidParameter);

  const nlohmann::json unknown_field{
    { "kind",          "crescendo" },
    { "startVelocity", 50          }
  };
  expect_refusal_kind (
    MidiFunctionParam::parse (unknown_field, environment_),
    utils::RefusalKind::InvalidParameter);

  const nlohmann::json field_of_another_kind{
    { "kind",    "staccato" },
    { "time_ms", 10.0       }
  };
  expect_refusal_kind (
    MidiFunctionParam::parse (field_of_another_kind, environment_),
    utils::RefusalKind::InvalidParameter);

  const nlohmann::json velocity_below_range{
    { "kind",           "crescendo" },
    { "start_velocity", 0           }
  };
  expect_refusal_kind (
    MidiFunctionParam::parse (velocity_below_range, environment_),
    utils::RefusalKind::OutOfRange);

  const nlohmann::json flam_time_above_range{
    { "kind",    "flam" },
    { "time_ms", 101.0  }
  };
  expect_refusal_kind (
    MidiFunctionParam::parse (flam_time_above_range, environment_),
    utils::RefusalKind::OutOfRange);

  const nlohmann::json strum_time_below_range{
    { "kind",    "strum" },
    { "time_ms", 0.5     }
  };
  expect_refusal_kind (
    MidiFunctionParam::parse (strum_time_below_range, environment_),
    utils::RefusalKind::OutOfRange);

  // Direct C++ from_value validates bounds identically
  MidiFunction::Crescendo bad_cresc;
  bad_cresc.start_vel = 0;
  expect_refusal_kind (
    MidiFunctionParam::from_value (bad_cresc), utils::RefusalKind::OutOfRange);
  MidiFunction::Flam bad_flam;
  bad_flam.time = units::seconds (0.5);
  expect_refusal_kind (
    MidiFunctionParam::from_value (bad_flam), utils::RefusalKind::OutOfRange);
  MidiFunction::Strum bad_strum;
  bad_strum.curviness = 2.0;
  expect_refusal_kind (
    MidiFunctionParam::from_value (bad_strum), utils::RefusalKind::OutOfRange);
}

TEST_F (ParamTypesTest, MidiFunctionParamSchemaFollowsDeclaredParameters)
{
  using structure::arrangement::MidiFunction;
  using Kind = MidiFunction::Kind;

  const auto  schema = MidiFunctionParam::describe ();
  const auto &branches = schema.at ("anyOf");
  [&]<std::size_t... Is> (std::index_sequence<Is...>) {
    ((
      [&] {
        using K = std::variant_alternative_t<Is, Kind>;

        // The branch of the kind is keyed by its id with '-' replaced
        // by '_'
        auto wire_name = std::string (K::kId);
        std::ranges::replace (wire_name, '-', '_');
        const auto branch = std::ranges::find_if (
          branches, [&] (const nlohmann::json &candidate) {
            return candidate.at ("properties").at ("kind").at ("enum").at (0)
                   == wire_name;
          });
        ASSERT_NE (branch, branches.end ()) << wire_name;

        // Its fields are "kind" and the declared parameters, each with
        // the declared description
        const auto &properties = branch->at ("properties");
        EXPECT_EQ (properties.size (), K::params ().size () + 1);
        for (const auto &param : K::params ())
          {
            const auto id = std::string (param.id.view ());
            ASSERT_TRUE (properties.contains (id)) << id;
            EXPECT_EQ (
              properties.at (id).at ("description"),
              std::string (param.description.view ()));
          }

        // A kind built with its defaults is valid
        EXPECT_TRUE (MidiFunctionParam::from_value (K{}).has_value ());
      }(),
      ...));
  }(std::make_index_sequence<std::variant_size_v<Kind>>{});
}

TEST_F (ParamTypesTest, AutomationFunctionParamParsesAndValidatesEveryKind)
{
  using structure::arrangement::AutomationFunction;

  const auto schema = AutomationFunctionParam::describe ();
  EXPECT_EQ (schema.at ("type"), "string");
  EXPECT_EQ (
    schema.at ("enum"),
    nlohmann::json::array ({ "flip_horizontal", "flip_vertical", "flatten" }));

  const auto fh = AutomationFunctionParam::parse (
    nlohmann::json ("flip_horizontal"), environment_);
  ASSERT_TRUE (fh.has_value ());
  EXPECT_NE (
    std::get_if<AutomationFunction::FlipHorizontal> (&fh->value ()), nullptr);

  const auto fv = AutomationFunctionParam::parse (
    nlohmann::json ("flip_vertical"), environment_);
  ASSERT_TRUE (fv.has_value ());
  EXPECT_NE (
    std::get_if<AutomationFunction::FlipVertical> (&fv->value ()), nullptr);

  const auto fl =
    AutomationFunctionParam::parse (nlohmann::json ("flatten"), environment_);
  ASSERT_TRUE (fl.has_value ());
  EXPECT_NE (std::get_if<AutomationFunction::Flatten> (&fl->value ()), nullptr);

  expect_refusal_kind (
    AutomationFunctionParam::parse (nlohmann::json{}, environment_),
    utils::RefusalKind::MissingParameter);
  expect_refusal_kind (
    AutomationFunctionParam::parse (nlohmann::json (42), environment_),
    utils::RefusalKind::InvalidParameter);

  const nlohmann::json unknown_name ("flip-vertical");
  expect_refusal_kind (
    AutomationFunctionParam::parse (unknown_name, environment_),
    utils::RefusalKind::InvalidParameter);

  EXPECT_TRUE (
    AutomationFunctionParam::from_value (AutomationFunction::Flatten{})
      .has_value ());
}

TEST_F (ParamTypesTest, AudioFunctionParamParsesAndValidatesEveryKind)
{
  namespace AudioFunction = structure::arrangement::AudioFunction;

  const auto  schema = AudioFunctionParam::describe ();
  const auto &branches = schema.at ("anyOf");
  ASSERT_EQ (branches.size (), 6u);
  for (const auto &branch : branches)
    {
      EXPECT_EQ (branch.at ("type"), "object");
      EXPECT_EQ (branch.at ("additionalProperties"), false);
      const auto &properties = branch.at ("properties");
      ASSERT_TRUE (properties.contains ("kind"));
      EXPECT_FALSE (properties.contains ("start_ticks"));
      EXPECT_FALSE (properties.contains ("end_ticks"));
      EXPECT_EQ (branch.at ("required"), nlohmann::json::array ({ "kind" }));
      const auto kind_name =
        properties.at ("kind").at ("enum").at (0).get<std::string> ();
      if (kind_name == "fade_in" || kind_name == "fade_out")
        {
          EXPECT_TRUE (properties.contains ("curve_algorithm"));
          EXPECT_TRUE (properties.contains ("curviness"));
        }
      else
        {
          EXPECT_EQ (properties.size (), 1u);
        }
    }

  for (
    const auto name :
    { "invert_polarity", "reverse", "normalize_peak", "normalize_rms" })
    {
      const auto parsed = AudioFunctionParam::parse (
        nlohmann::json{
          { "kind", name }
      },
        environment_);
      ASSERT_TRUE (parsed.has_value ()) << name;
    }
  EXPECT_TRUE (
    std::holds_alternative<AudioFunction::Invert> (
      AudioFunctionParam::parse (
        nlohmann::json{
          { "kind", "invert_polarity" }
  },
        environment_)
        ->value ()));
  EXPECT_TRUE (
    std::holds_alternative<AudioFunction::Reverse> (
      AudioFunctionParam::parse (
        nlohmann::json{
          { "kind", "reverse" }
  },
        environment_)
        ->value ()));
  EXPECT_TRUE (
    std::holds_alternative<AudioFunction::NormalizePeak> (
      AudioFunctionParam::parse (
        nlohmann::json{
          { "kind", "normalize_peak" }
  },
        environment_)
        ->value ()));
  EXPECT_TRUE (
    std::holds_alternative<AudioFunction::NormalizeRms> (
      AudioFunctionParam::parse (
        nlohmann::json{
          { "kind", "normalize_rms" }
  },
        environment_)
        ->value ()));

  // Fade kinds parse with defaults and explicit curve options.
  const auto default_fade = AudioFunctionParam::parse (
    nlohmann::json{
      { "kind", "fade_in" },
  },
    environment_);
  ASSERT_TRUE (default_fade.has_value ()) << default_fade.error ().reason;
  const auto * fade_in =
    std::get_if<AudioFunction::FadeIn> (&default_fade->value ());
  ASSERT_NE (fade_in, nullptr);
  EXPECT_EQ (fade_in->curve.algo_, dsp::CurveOptions::Algorithm::SuperEllipse);
  EXPECT_DOUBLE_EQ (fade_in->curve.curviness_, 0.5);

  // Explicit null optional fields fall back to their defaults.
  const auto null_fade = AudioFunctionParam::parse (
    nlohmann::json{
      { "kind",            "fade_in" },
      { "curve_algorithm", nullptr   },
      { "curviness",       nullptr   },
  },
    environment_);
  ASSERT_TRUE (null_fade.has_value ()) << null_fade.error ().reason;
  const auto * null_fade_in =
    std::get_if<AudioFunction::FadeIn> (&null_fade->value ());
  ASSERT_NE (null_fade_in, nullptr);
  EXPECT_EQ (
    null_fade_in->curve.algo_, dsp::CurveOptions::Algorithm::SuperEllipse);
  EXPECT_DOUBLE_EQ (null_fade_in->curve.curviness_, 0.5);
  const auto custom_fade = AudioFunctionParam::parse (
    nlohmann::json{
      { "kind",            "fade_out"    },
      { "curve_algorithm", "Logarithmic" },
      { "curviness",       -0.75         },
  },
    environment_);
  ASSERT_TRUE (custom_fade.has_value ()) << custom_fade.error ().reason;
  const auto * fade_out =
    std::get_if<AudioFunction::FadeOut> (&custom_fade->value ());
  ASSERT_NE (fade_out, nullptr);
  EXPECT_EQ (fade_out->curve.algo_, dsp::CurveOptions::Algorithm::Logarithmic);
  EXPECT_DOUBLE_EQ (fade_out->curve.curviness_, -0.75);

  // Missing, non-object, unknown kind, unknown field and out-of-range refusals.
  expect_refusal_kind (
    AudioFunctionParam::parse (nlohmann::json{}, environment_),
    utils::RefusalKind::MissingParameter);
  expect_refusal_kind (
    AudioFunctionParam::parse (nlohmann::json ("reverse"), environment_),
    utils::RefusalKind::InvalidParameter);
  expect_refusal_kind (
    AudioFunctionParam::parse (
      nlohmann::json{
        { "kind", "invert-polarity" }
  },
      environment_),
    utils::RefusalKind::InvalidParameter);
  expect_refusal_kind (
    AudioFunctionParam::parse (
      nlohmann::json{
        { "kind",      "reverse" },
        { "curviness", 0.0       }
  },
      environment_),
    utils::RefusalKind::InvalidParameter);
  expect_refusal_kind (
    AudioFunctionParam::parse (
      nlohmann::json{
        { "kind",        "fade_in" },
        { "start_ticks", 0.0       }
  },
      environment_),
    utils::RefusalKind::InvalidParameter);
  expect_refusal_kind (
    AudioFunctionParam::parse (
      nlohmann::json{
        { "kind",      "fade_in" },
        { "curviness", 2.0       }
  },
      environment_),
    utils::RefusalKind::OutOfRange);

  // Direct from_value mirrors parse().
  AudioFunction::FadeIn bad_fade;
  bad_fade.curve.curviness_ = -2.0;
  expect_refusal_kind (
    AudioFunctionParam::from_value (bad_fade), utils::RefusalKind::OutOfRange);
  EXPECT_TRUE (
    AudioFunctionParam::from_value (AudioFunction::Invert{}).has_value ());
  EXPECT_TRUE (
    AudioFunctionParam::from_value (AudioFunction::FadeIn{}).has_value ());
}

TEST_F (ParamTypesTest, ContentTickRangeParamParsesAndValidatesBounds)
{
  const auto schema = ContentTickRangeParam::describe ();
  EXPECT_EQ (schema.at ("type"), "object");
  EXPECT_EQ (schema.at ("additionalProperties"), false);
  EXPECT_EQ (
    schema.at ("required"),
    nlohmann::json::array ({ "start_ticks", "end_ticks" }));

  const auto valid = ContentTickRangeParam::parse (
    nlohmann::json{
      { "start_ticks", 100.0 },
      { "end_ticks",   500.0 },
  },
    environment_);
  ASSERT_TRUE (valid.has_value ()) << valid.error ().reason;
  EXPECT_DOUBLE_EQ (valid->value ().start.asDouble (), 100.0);
  EXPECT_DOUBLE_EQ (valid->value ().end.asDouble (), 500.0);

  expect_refusal_kind (
    ContentTickRangeParam::parse (nlohmann::json{}, environment_),
    utils::RefusalKind::MissingParameter);
  expect_refusal_kind (
    ContentTickRangeParam::parse (nlohmann::json (100.0), environment_),
    utils::RefusalKind::InvalidParameter);
  expect_refusal_kind (
    ContentTickRangeParam::parse (
      nlohmann::json{
        { "start_ticks", 0.0   },
        { "end_ticks",   100.0 },
        { "extra",       1     }
  },
      environment_),
    utils::RefusalKind::InvalidParameter);
  expect_refusal_kind (
    ContentTickRangeParam::parse (
      nlohmann::json{
        { "start_ticks", 0.0 }
  },
      environment_),
    utils::RefusalKind::MissingParameter);
  expect_refusal_kind (
    ContentTickRangeParam::parse (
      nlohmann::json{
        { "end_ticks", 480.0 }
  },
      environment_),
    utils::RefusalKind::MissingParameter);
  expect_refusal_kind (
    ContentTickRangeParam::parse (
      nlohmann::json{
        { "start_ticks", 100.0 },
        { "end_ticks",   100.0 }
  },
      environment_),
    utils::RefusalKind::InvalidParameter);
  expect_refusal_kind (
    ContentTickRangeParam::parse (
      nlohmann::json{
        { "start_ticks", 200.0 },
        { "end_ticks",   100.0 }
  },
      environment_),
    utils::RefusalKind::InvalidParameter);
  expect_refusal_kind (
    ContentTickRangeParam::parse (
      nlohmann::json{
        { "start_ticks", -1.0  },
        { "end_ticks",   100.0 }
  },
      environment_),
    utils::RefusalKind::OutOfRange);

  expect_refusal_kind (
    ContentTickRangeParam::from_value (
      ContentTickRange{
        .start = dsp::ContentTick{ units::ticks (50.0) },
        .end = dsp::ContentTick{ units::ticks (50.0) },
      }),
    utils::RefusalKind::InvalidParameter);
  expect_refusal_kind (
    ContentTickRangeParam::from_value (
      ContentTickRange{
        .start = dsp::ContentTick{ units::ticks (80.0) },
        .end = dsp::ContentTick{ units::ticks (50.0) },
      }),
    utils::RefusalKind::InvalidParameter);
  expect_refusal_kind (
    ContentTickRangeParam::from_value (
      ContentTickRange{
        .start = dsp::ContentTick{ units::ticks (-5.0) },
        .end = dsp::ContentTick{ units::ticks (50.0) },
      }),
    utils::RefusalKind::OutOfRange);
  EXPECT_TRUE (
    ContentTickRangeParam::from_value (
      ContentTickRange{
        .start = dsp::ContentTick{ units::ticks (0.0) },
        .end = dsp::ContentTick{ units::ticks (100.0) },
      })
      .has_value ());
}

} // namespace zrythm::operations
