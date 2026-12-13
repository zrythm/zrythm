// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <memory>
#include <vector>

#include "dsp/curve.h"
#include "dsp/tempo_map.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "structure/arrangement/arranger_object.h"
#include "structure/arrangement/arranger_object_factory.h"
#include "utils/object_registry.h"
#include "utils/units.h"

#include "arranger_object_test_fixture.h"

namespace zrythm::frontends::gui::qml_tests
{
namespace
{
constexpr auto   kDefaultSampleRate = units::sample_rate (44100);
constexpr auto   kDefaultBpm = units::bpm (120.0);
constexpr double kDefaultTimelineLengthTicks = 960.0;
constexpr double kDefaultEditorLengthTicks = 480.0;
}

struct ArrangerObjectTestFixture::Impl
{
  utils::ObjectRegistry                         registry;
  dsp::TempoMap                                 tempo_map{ kDefaultSampleRate };
  dsp::TempoMapWrapper                          tempo_map_wrapper{ tempo_map };
  structure::arrangement::ArrangerObjectFactory factory{
    structure::arrangement::ArrangerObjectFactory::Dependencies{
                                                                .tempo_map_ = tempo_map_wrapper,
                                                                .registry_ = registry,
                                                                .last_timeline_obj_len_provider_ =
        [] { return kDefaultTimelineLengthTicks; },
                                                                .last_editor_obj_len_provider_ = [] { return kDefaultEditorLengthTicks; },
                                                                .automation_curve_algorithm_provider_ =
        [] { return dsp::CurveOptions::Algorithm::Exponent; },
                                                                },
    [] { return kDefaultSampleRate; },
    [] { return kDefaultBpm; }
  };
  std::vector<structure::arrangement::ArrangerObjectUuidReference> objects;
};

ArrangerObjectTestFixture::ArrangerObjectTestFixture (QObject * parent)
    : QObject (parent), impl_ (std::make_unique<Impl> ())
{
}

ArrangerObjectTestFixture::~ArrangerObjectTestFixture () = default;

structure::arrangement::MidiClip *
ArrangerObjectTestFixture::createMidiClip (double start_ticks, double end_ticks)
{
  auto ref =
    impl_->factory.get_builder<structure::arrangement::MidiClip> ()
      .with_start_ticks (units::ticks (start_ticks))
      .with_end_ticks (units::ticks (end_ticks))
      .build_in_registry ();
  auto * clip = ref.get_object_as<structure::arrangement::MidiClip> ();
  impl_->objects.emplace_back (ref);
  return clip;
}

structure::arrangement::Marker *
ArrangerObjectTestFixture::createMarker (double start_ticks)
{
  auto ref =
    impl_->factory.get_builder<structure::arrangement::Marker> ()
      .with_start_ticks (units::ticks (start_ticks))
      .build_in_registry ();
  auto * marker = ref.get_object_as<structure::arrangement::Marker> ();
  impl_->objects.emplace_back (ref);
  return marker;
}

} // namespace zrythm::frontends::gui::qml_tests
