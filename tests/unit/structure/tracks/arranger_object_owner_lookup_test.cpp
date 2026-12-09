// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <utility>
#include <variant>
#include <vector>

#include "dsp/tempo_map.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/arranger_object_owner.h"
#include "structure/arrangement/tempo_object_manager.h"
#include "structure/tracks/arranger_object_owner_lookup.h"
#include "structure/tracks/singleton_tracks.h"
#include "structure/tracks/track_all.h"
#include "structure/tracks/track_collection.h"
#include "structure/tracks/track_factory.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"
#include "utils/units.h"
#include "utils/variant_helpers.h"

#include "helpers/scoped_qcoreapplication.h"

#include <gtest/gtest.h>

namespace zrythm::structure::tracks
{

using arrangement::ArrangerObject;
using arrangement::ArrangerObjectOwner;
using arrangement::ArrangerObjectOwnerPtrVariant;
using arrangement::ArrangerObjectPtrVariant;
using arrangement::ArrangerObjectUuidReference;

class ArrangerObjectOwnerLookupTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    app_ = std::make_unique<test_helpers::ScopedQCoreApplication> ();
    tempo_map_ = std::make_unique<dsp::TempoMap> (units::sample_rate (44100.0));
    tempo_map_wrapper_ = std::make_unique<dsp::TempoMapWrapper> (*tempo_map_);

    const FinalTrackDependencies track_deps{
      *tempo_map_wrapper_,
      registry_,
      SoloedTracksExistGetter{ [] () { return false; } },
      {}
    };
    track_factory_ = std::make_unique<TrackFactory> ([track_deps] () {
      return track_deps;
    });
    collection_ = std::make_unique<TrackCollection> (registry_);
    singletons_ = std::make_unique<SingletonTracks> ();
    tempo_manager_ = utils::create_object<arrangement::TempoObjectManager> (
      registry_, registry_);
  }

  /** Adds a track of @p TrackT to the collection and returns it. */
  template <FinalTrackSubclass TrackT> TrackT * add_track ()
  {
    track_refs_.push_back (track_factory_->create_empty_track<TrackT> ());
    collection_->add_track (track_refs_.back ());
    return track_refs_.back ().template get_object_as<TrackT> ();
  }

  /**
   * Registers an arranger object built from @p args and returns it.
   * A clip takes the registry as its argument.
   */
  template <typename ObjectT, typename... Args>
  ObjectT * make_object (Args &&... args)
  {
    object_refs_.push_back (
      utils::create_object<ObjectT> (
        registry_, *tempo_map_wrapper_, std::forward<Args> (args)...));
    return object_refs_.back ().template get_object_as<ObjectT> ();
  }

  /** A MIDI track whose first lane holds a MIDI clip, and the clip. */
  std::pair<MidiTrack *, arrangement::MidiClip *> add_midi_track_with_clip ()
  {
    auto * track = add_track<MidiTrack> ();
    track->lanes ()->create_missing_lanes (0);
    auto * clip = make_object<arrangement::MidiClip> (registry_);
    track->lanes ()->getFirstLane ()->ArrangerObjectOwner<arrangement::MidiClip>::
      add_object (object_refs_.back ());
    return { track, clip };
  }

  /**
   * An audio track whose first automation track holds an automation
   * clip, and the clip.
   */
  std::pair<AudioTrack *, arrangement::AutomationClip *>
  add_audio_track_with_automation_clip ()
  {
    auto * track = add_track<AudioTrack> ();
    auto * clip = make_object<arrangement::AutomationClip> (registry_);
    track->automationTracklist ()
      ->automation_track_at (0)
      ->ArrangerObjectOwner<arrangement::AutomationClip>::add_object (
        object_refs_.back ());
    return { track, clip };
  }

  ArrangerObjectPtrVariant variant_of (const ArrangerObject &object) const
  {
    return utils::convert_to_variant_qobj<ArrangerObjectPtrVariant> (&object);
  }

  /** The full lookup over the parts of the fixture. */
  ArrangerObjectOwnerPtrVariant owner_of (const ArrangerObject &object) const
  {
    return find_arranger_object_owner (
      *collection_, *singletons_, *tempo_manager_, variant_of (object));
  }

  /** Whether @p owner names @p expected as the owner base of @p ObjectT. */
  template <typename ObjectT, typename OwnerT>
  static bool
  owner_is (const ArrangerObjectOwnerPtrVariant &owner, const OwnerT * expected)
  {
    const auto * found = std::get_if<ArrangerObjectOwner<ObjectT> *> (&owner);
    return found != nullptr
           && *found
                == static_cast<const ArrangerObjectOwner<ObjectT> *> (expected);
  }

  /** Whether @p owner is a null pointer of the owner base of @p ObjectT. */
  template <typename ObjectT>
  static bool owner_is_null (const ArrangerObjectOwnerPtrVariant &owner)
  {
    const auto * found = std::get_if<ArrangerObjectOwner<ObjectT> *> (&owner);
    return found != nullptr && *found == nullptr;
  }

  utils::ObjectRegistry                                 registry_;
  std::unique_ptr<test_helpers::ScopedQCoreApplication> app_;
  std::unique_ptr<dsp::TempoMap>                        tempo_map_;
  std::unique_ptr<dsp::TempoMapWrapper>                 tempo_map_wrapper_;
  std::unique_ptr<TrackFactory>                         track_factory_;
  std::unique_ptr<TrackCollection>                      collection_;
  std::unique_ptr<SingletonTracks>                      singletons_;
  arrangement::TempoObjectManagerUuidReference tempo_manager_{ registry_ };
  std::vector<TrackUuidReference>              track_refs_;
  std::vector<ArrangerObjectUuidReference>     object_refs_;
};

// A clip on the timeline is owned by its lane, and the track of the lane
// is reported with it
TEST_F (ArrangerObjectOwnerLookupTest, ALaneClipIsOwnedByItsLane)
{
  auto [track, clip] = add_midi_track_with_clip ();
  auto * lane = track->lanes ()->getFirstLane ();
  auto * audio_clip = make_object<arrangement::AudioClip> (registry_);
  lane->ArrangerObjectOwner<arrangement::AudioClip>::add_object (
    object_refs_.back ());

  const auto found = find_arranger_object_owner_in_tracks (
    *collection_, *singletons_, variant_of (*clip));
  EXPECT_EQ (found.track, track);
  EXPECT_TRUE ((owner_is<arrangement::MidiClip> (found.owner, lane)));
  EXPECT_TRUE ((owner_is<arrangement::MidiClip> (owner_of (*clip), lane)));
  EXPECT_TRUE (
    (owner_is<arrangement::AudioClip> (owner_of (*audio_clip), lane)));
}

TEST_F (
  ArrangerObjectOwnerLookupTest,
  AnAutomationClipIsOwnedByItsAutomationTrack)
{
  auto [track, clip] = add_audio_track_with_automation_clip ();
  auto * automation_track =
    track->automationTracklist ()->automation_track_at (0);

  const auto found = find_arranger_object_owner_in_tracks (
    *collection_, *singletons_, variant_of (*clip));
  EXPECT_EQ (found.track, track);
  EXPECT_TRUE (
    (owner_is<arrangement::AutomationClip> (found.owner, automation_track)));
  EXPECT_TRUE ((owner_is<arrangement::AutomationClip> (
    owner_of (*clip), automation_track)));
}

// A chord clip and a scale are owned by the chord track and a marker by
// the marker track. The lookup finds these tracks through the singletons
// when they are in no collection, and through the collection otherwise.
TEST_F (ArrangerObjectOwnerLookupTest, ASingletonTrackOwnsItsObjects)
{
  auto * chord_clip = make_object<arrangement::ChordClip> (registry_);
  auto * scale = make_object<arrangement::ScaleObject> ();
  auto * marker =
    make_object<arrangement::Marker> (arrangement::Marker::MarkerType::Custom);

  for (const bool in_collection : { false, true })
    {
      auto * chord_track = add_track<ChordTrack> ();
      auto * marker_track = add_track<MarkerTrack> ();
      singletons_->setChordTrack (chord_track);
      singletons_->setMarkerTrack (marker_track);
      if (!in_collection)
        {
          collection_->remove_track (chord_track->get_uuid ());
          collection_->remove_track (marker_track->get_uuid ());
        }
      chord_track->ArrangerObjectOwner<arrangement::ChordClip>::add_object (
        object_refs_[0]);
      chord_track->ArrangerObjectOwner<arrangement::ScaleObject>::add_object (
        object_refs_[1]);
      marker_track->ArrangerObjectOwner<arrangement::Marker>::add_object (
        object_refs_[2]);

      const auto found = find_arranger_object_owner_in_tracks (
        *collection_, *singletons_, variant_of (*chord_clip));
      EXPECT_EQ (found.track, chord_track);
      EXPECT_TRUE (
        (owner_is<arrangement::ChordClip> (found.owner, chord_track)));
      EXPECT_TRUE (
        (owner_is<arrangement::ScaleObject> (owner_of (*scale), chord_track)));
      EXPECT_TRUE (
        (owner_is<arrangement::Marker> (owner_of (*marker), marker_track)));

      // The next pass gives the objects to other tracks
      chord_track->ArrangerObjectOwner<arrangement::ChordClip>::remove_object (
        chord_clip->get_uuid ());
      chord_track->ArrangerObjectOwner<arrangement::ScaleObject>::remove_object (
        scale->get_uuid ());
      marker_track->ArrangerObjectOwner<arrangement::Marker>::remove_object (
        marker->get_uuid ());
    }
}

// A tempo event and a time signature event are owned by the tempo object
// manager; no track holds them
TEST_F (ArrangerObjectOwnerLookupTest, ATempoEventIsOwnedByTheTempoObjectManager)
{
  auto * tempo = make_object<arrangement::TempoObject> ();
  auto * time_signature = make_object<arrangement::TimeSignatureObject> ();
  EXPECT_EQ (
    find_arranger_object_owner_in_tracks (
      *collection_, *singletons_, variant_of (*tempo))
      .track,
    nullptr);

  tempo_manager_->ArrangerObjectOwner<arrangement::TempoObject>::add_object (
    object_refs_[0]);
  tempo_manager_->ArrangerObjectOwner<
    arrangement::TimeSignatureObject>::add_object (object_refs_[1]);

  EXPECT_TRUE ((owner_is<arrangement::TempoObject> (
    owner_of (*tempo), tempo_manager_.get ())));
  EXPECT_TRUE ((owner_is<arrangement::TimeSignatureObject> (
    owner_of (*time_signature), tempo_manager_.get ())));
}

// A note and a chord object are owned by their clip; no track holds them
TEST_F (ArrangerObjectOwnerLookupTest, AnObjectInsideAClipIsOwnedByTheClip)
{
  auto * midi_clip = add_midi_track_with_clip ().second;
  auto * note = make_object<arrangement::MidiNote> ();
  midi_clip->ArrangerObjectOwner<arrangement::MidiNote>::add_object (
    object_refs_.back ());
  auto * chord_clip = make_object<arrangement::ChordClip> (registry_);
  auto * chord = make_object<arrangement::ChordObject> ();
  chord_clip->ArrangerObjectOwner<arrangement::ChordObject>::add_object (
    object_refs_.back ());

  EXPECT_TRUE ((owner_is<arrangement::MidiNote> (owner_of (*note), midi_clip)));
  EXPECT_TRUE (
    (owner_is<arrangement::ChordObject> (owner_of (*chord), chord_clip)));
  EXPECT_EQ (
    find_arranger_object_owner_in_tracks (
      *collection_, *singletons_, variant_of (*note))
      .track,
    nullptr);
}

// An object that nothing holds has no owner: a clip attached to nothing, a
// note without a clip and a tempo event outside the tempo object manager
TEST_F (ArrangerObjectOwnerLookupTest, ADetachedObjectHasNoOwner)
{
  auto * clip = make_object<arrangement::AudioClip> (registry_);
  auto * note = make_object<arrangement::MidiNote> ();
  auto * tempo = make_object<arrangement::TempoObject> ();

  EXPECT_TRUE ((owner_is_null<arrangement::AudioClip> (owner_of (*clip))));
  EXPECT_TRUE ((owner_is_null<arrangement::MidiNote> (owner_of (*note))));
  EXPECT_TRUE ((owner_is_null<arrangement::TempoObject> (owner_of (*tempo))));
}

} // namespace zrythm::structure::tracks
