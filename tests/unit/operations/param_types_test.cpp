// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <concepts>

#include "dsp/cv_port.h"
#include "dsp/midi_port.h"
#include "dsp/tick_types.h"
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

#include "operations/operation_environment.h"
#include "operations/param_types.h"
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace zrythm::operations
{

/**
 * A minimal but real environment, enough for parameter types that do not
 * resolve references.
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
  OperationEnvironment                       environment_{
    composite_registry_,   registry_,         undo_stack_,
    track_collection_,     track_factory_,    track_routing_,
    channel_send_routing_, singleton_tracks_, port_connections_manager_
  };
};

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

TEST_F (ParamTypesTest, HexColorParamAcceptsSixAndEightDigitHex)
{
  ASSERT_TRUE ((
    HexColorParam::parse (nlohmann::json ("#ff5588"), environment_)
      .has_value ()));
  ASSERT_TRUE ((
    HexColorParam::parse (nlohmann::json ("#ff5588cc"), environment_)
      .has_value ()));
}

TEST_F (ParamTypesTest, HexColorParamRefusesNonHexStrings)
{
  for (const char * bad : { "red", "#ff", "#gg5588", "ff5588", "#ff558" })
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

} // namespace zrythm::operations
