// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <ostream>
#include <ranges>
#include <string>
#include <string_view>

#include "frontends/gui/backend/selection_source.h"
#include "frontends/gui/backend/unified_proxy_model.h"
#include "structure/arrangement/arranger_object.h"
#include "structure/arrangement/arranger_object_list_model.h"
#include "structure/arrangement/midi_clip.h"
#include "structure/tracks/midi_track.h"
#include "structure/tracks/track.h"
#include "structure/tracks/track_collection.h"
#include "structure/tracks/tracklist.h"
#include "utils/logger.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"

#include <QItemSelectionModel>

#include "helpers/scoped_qcoreapplication.h"

#include "operations/operation_environment.h"
#include "operations/param_types.h"
#include <gtest/gtest.h>

namespace zrythm::frontends::gui
{

namespace arrangement = structure::arrangement;
using operations::ObjectRef;
using operations::SelectionScope;

} // namespace zrythm::frontends::gui

namespace zrythm::operations
{

/** Prints @p ref as "kind uuid" in the failure report of a test. */
void
PrintTo (const ObjectRef &ref, std::ostream * os)
{
  *os << ref.kind << ' ' << ref.uuid;
}

} // namespace zrythm::operations

namespace zrythm::frontends::gui
{

class SelectionSourceTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    app_ = std::make_unique<test_helpers::ScopedQCoreApplication> ();
    registry_ = std::make_unique<utils::ObjectRegistry> ();
    tempo_map_ = std::make_unique<dsp::TempoMap> (units::sample_rate (44100.0));
    tempo_map_wrapper_ = std::make_unique<dsp::TempoMapWrapper> (*tempo_map_);
    tracklist_ = std::make_unique<structure::tracks::Tracklist> (*registry_);
    source_ = std::make_unique<SelectionSource> ();
  }

  void TearDown () override
  {
    source_.reset ();
    tracklist_.reset ();
    registry_.reset ();
    app_.reset ();
  }

  /**
   * Adds a MIDI track to the tracklist whose first lane holds @p
   * clip_count clips, appended in order. Returns the lane's clip
   * model.
   */
  arrangement::ArrangerObjectListModel * add_midi_track (int clip_count)
  {
    structure::tracks::FinalTrackDependencies deps{
      *tempo_map_wrapper_,
      *registry_,
      [] { return false; },
      {},
    };
    auto track_ref = utils::create_object<structure::tracks::MidiTrack> (
      *registry_, std::move (deps));
    auto * lane = track_ref.get ()->lanes ()->getFirstLane ();
    for (const auto _ : std::views::iota (0, clip_count))
      {
        lane->arrangement::ArrangerObjectOwner<arrangement::MidiClip>::add_object (
          utils::create_object<arrangement::MidiClip> (
            *registry_, *tempo_map_wrapper_, *registry_));
      }
    tracklist_->collection ()->add_track (track_ref);
    return lane->midiClips ();
  }

  /** The UUID of the arranger object at @p row of @p model, as a report writes
   * it. */
  static std::string
  object_uuid_at (const arrangement::ArrangerObjectListModel &model, int row)
  {
    const auto * object =
      model.index (row, 0)
        .data (arrangement::ArrangerObjectListModel::ArrangerObjectPtrRole)
        .value<arrangement::ArrangerObject *> ();
    return operations::uuid_to_string (type_safe::get (object->get_uuid ()));
  }

  /** The UUID of @p track, as a report writes it. */
  static std::string track_uuid (const structure::tracks::Track &track)
  {
    return operations::uuid_to_string (type_safe::get (track.get_uuid ()));
  }

  std::unique_ptr<test_helpers::ScopedQCoreApplication> app_;
  std::unique_ptr<utils::ObjectRegistry>                registry_;
  std::unique_ptr<dsp::TempoMap>                        tempo_map_;
  std::unique_ptr<dsp::TempoMapWrapper>                 tempo_map_wrapper_;
  std::unique_ptr<structure::tracks::Tracklist>         tracklist_;
  std::unique_ptr<SelectionSource>                      source_;
};

// A scope answers with the selected rows of its model, top to bottom.
// The other scopes stay unaffected.
TEST_F (SelectionSourceTest, AScopeAnswersWithTheSelectedRowsTopToBottom)
{
  auto * clips = add_midi_track (3);
  ASSERT_EQ (clips->rowCount (), 3);

  UnifiedProxyModel view;
  view.addSourceModel (clips);
  QItemSelectionModel selection (&view);
  source_->addModel (SelectionScope::MidiEditor, &selection);

  // the view selects the bottom clip, then the top clip
  selection.select (view.index (2, 0), QItemSelectionModel::Select);
  selection.select (view.index (0, 0), QItemSelectionModel::Select);

  EXPECT_EQ (
    source_->selected_items (SelectionScope::MidiEditor),
    (std::vector<ObjectRef>{
      { object_uuid_at (*clips, 0), "midi_clip" },
      { object_uuid_at (*clips, 2), "midi_clip" }
  }));
  EXPECT_TRUE (source_->selected_items (SelectionScope::Timeline).empty ());
}

// A removed model stops answering
TEST_F (SelectionSourceTest, ARemovedModelNoLongerAnswers)
{
  auto *            clips = add_midi_track (2);
  UnifiedProxyModel view;
  view.addSourceModel (clips);
  QItemSelectionModel selection (&view);
  selection.select (view.index (0, 0), QItemSelectionModel::Select);
  source_->addModel (SelectionScope::Timeline, &selection);
  ASSERT_EQ (source_->selected_items (SelectionScope::Timeline).size (), 1);

  source_->removeModel (SelectionScope::Timeline, &selection);

  EXPECT_TRUE (source_->selected_items (SelectionScope::Timeline).empty ());
}

// A scope keeps one selection: a selection in one of its models clears
// the other models of the scope. The other scopes are not touched.
TEST_F (SelectionSourceTest, ASelectionInOneModelClearsTheOtherModelsOfTheScope)
{
  auto *            clips = add_midi_track (2);
  UnifiedProxyModel first_view;
  UnifiedProxyModel second_view;
  first_view.addSourceModel (clips);
  second_view.addSourceModel (clips);
  QItemSelectionModel first_selection (&first_view);
  QItemSelectionModel second_selection (&second_view);
  source_->addModel (SelectionScope::MidiEditor, &first_selection);
  source_->addModel (SelectionScope::MidiEditor, &second_selection);

  // a selection in another scope
  UnifiedProxyModel timeline_view;
  timeline_view.addSourceModel (clips);
  QItemSelectionModel timeline_selection (&timeline_view);
  source_->addModel (SelectionScope::Timeline, &timeline_selection);
  timeline_selection.select (
    timeline_view.index (0, 0), QItemSelectionModel::Select);

  first_selection.select (first_view.index (0, 0), QItemSelectionModel::Select);
  ASSERT_TRUE (first_selection.hasSelection ());

  second_selection.select (
    second_view.index (1, 0), QItemSelectionModel::Select);

  EXPECT_FALSE (first_selection.hasSelection ());
  EXPECT_EQ (
    source_->selected_items (SelectionScope::MidiEditor),
    (std::vector<ObjectRef>{
      { object_uuid_at (*clips, 1), "midi_clip" }
  }));
  EXPECT_TRUE (timeline_selection.hasSelection ());
}

// A model that joins a scope with a selection keeps it, and the other
// models of the scope lose their selection
TEST_F (SelectionSourceTest, AModelThatJoinsWithASelectionClearsTheOtherModels)
{
  auto *            clips = add_midi_track (2);
  UnifiedProxyModel first_view;
  UnifiedProxyModel second_view;
  first_view.addSourceModel (clips);
  second_view.addSourceModel (clips);
  QItemSelectionModel first_selection (&first_view);
  QItemSelectionModel second_selection (&second_view);
  source_->addModel (SelectionScope::MidiEditor, &first_selection);
  first_selection.select (first_view.index (0, 0), QItemSelectionModel::Select);
  ASSERT_TRUE (first_selection.hasSelection ());

  // the second view selects before it joins the scope
  second_selection.select (
    second_view.index (1, 0), QItemSelectionModel::Select);
  source_->addModel (SelectionScope::MidiEditor, &second_selection);

  EXPECT_FALSE (first_selection.hasSelection ());
  EXPECT_EQ (
    source_->selected_items (SelectionScope::MidiEditor),
    (std::vector<ObjectRef>{
      { object_uuid_at (*clips, 1), "midi_clip" }
  }));
}

// A removed model no longer clears the other models of the scope
TEST_F (SelectionSourceTest, ARemovedModelNoLongerClearsTheOtherModels)
{
  auto *            clips = add_midi_track (2);
  UnifiedProxyModel first_view;
  UnifiedProxyModel second_view;
  first_view.addSourceModel (clips);
  second_view.addSourceModel (clips);
  QItemSelectionModel first_selection (&first_view);
  QItemSelectionModel second_selection (&second_view);
  source_->addModel (SelectionScope::MidiEditor, &first_selection);
  source_->addModel (SelectionScope::MidiEditor, &second_selection);
  first_selection.select (first_view.index (0, 0), QItemSelectionModel::Select);
  ASSERT_TRUE (first_selection.hasSelection ());

  source_->removeModel (SelectionScope::MidiEditor, &second_selection);
  second_selection.select (
    second_view.index (1, 0), QItemSelectionModel::Select);

  EXPECT_TRUE (first_selection.hasSelection ());
  EXPECT_EQ (
    source_->selected_items (SelectionScope::MidiEditor),
    (std::vector<ObjectRef>{
      { object_uuid_at (*clips, 0), "midi_clip" }
  }));
}

// A selection model that is destroyed leaves its scope by itself
TEST_F (SelectionSourceTest, ADestroyedModelLeavesItsScope)
{
  auto *            clips = add_midi_track (1);
  UnifiedProxyModel view;
  view.addSourceModel (clips);
  {
    QItemSelectionModel selection (&view);
    source_->addModel (SelectionScope::Timeline, &selection);
    selection.select (view.index (0, 0), QItemSelectionModel::Select);
    EXPECT_EQ (source_->selected_items (SelectionScope::Timeline).size (), 1);
  }

  EXPECT_TRUE (source_->selected_items (SelectionScope::Timeline).empty ());
}

// The track scope answers with the selected tracks of its models
TEST_F (SelectionSourceTest, TrackScopeAnswersWithTheSelectedTracks)
{
  add_midi_track (0);
  add_midi_track (0);
  auto *              collection = tracklist_->collection ();
  QItemSelectionModel selection (collection);
  source_->addModel (SelectionScope::Track, &selection);
  selection.select (collection->index (1, 0), QItemSelectionModel::Select);

  const auto * track =
    collection->index (1, 0)
      .data (structure::tracks::TrackCollection::TrackPtrRole)
      .value<structure::tracks::Track *> ();
  ASSERT_NE (track, nullptr);
  EXPECT_EQ (
    source_->selected_items (SelectionScope::Track),
    (std::vector<ObjectRef>{
      { track_uuid (*track), "track" }
  }));
}

// A scope value outside the enumeration, a null model and a model that
// is not of the type its scope reads are refused with a warning
TEST_F (SelectionSourceTest, MisuseIsRefusedWithAWarning)
{
  utils::init_test_logging ();

  auto *            clips = add_midi_track (0);
  UnifiedProxyModel view;
  view.addSourceModel (clips);
  QItemSelectionModel clip_selection (&view);
  auto *              collection = tracklist_->collection ();
  QItemSelectionModel track_selection (collection);

  const auto no_scope = static_cast<SelectionScope> (1000);
  source_->addModel (no_scope, &clip_selection);
  source_->removeModel (no_scope, &clip_selection);
  source_->addModel (SelectionScope::Track, nullptr);
  // a clip model is neither a track collection nor a plugin group
  source_->addModel (SelectionScope::Track, &clip_selection);
  source_->addModel (SelectionScope::Plugin, &clip_selection);
  // the track collection is not a unified model
  source_->addModel (SelectionScope::Timeline, &track_selection);

  EXPECT_TRUE (source_->selected_items (SelectionScope::Timeline).empty ());
  EXPECT_TRUE (source_->selected_items (SelectionScope::Track).empty ());
  EXPECT_TRUE (source_->selected_items (SelectionScope::Plugin).empty ());

  const auto entries = utils::get_last_log_entries (10);
  const auto warned = [&entries] (std::string_view needle) {
    return std::ranges::any_of (entries, [needle] (const auto &entry) {
      return entry.str ().find (needle) != std::string::npos;
    });
  };
  EXPECT_TRUE (warned ("1000 is not a selection scope"));
  EXPECT_TRUE (warned ("A null selection model cannot join the 'track' scope"));
  EXPECT_TRUE (warned ("cannot feed the 'track' scope"));
  EXPECT_TRUE (warned ("cannot feed the 'plugin' scope"));
  EXPECT_TRUE (warned ("cannot feed the 'timeline' scope"));
}

} // namespace zrythm::frontends::gui
