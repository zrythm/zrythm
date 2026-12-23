// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <vector>

#include "dsp/tempo_map_qml_adapter.h"
#include "utils/qt.h"

#include <QCoreApplication>
#include <QSignalSpy>

#include "helpers/scoped_qcoreapplication.h"

#include <gtest/gtest.h>

namespace zrythm::dsp
{
class TempoMapWrapperTest
    : public ::testing::Test,
      private test_helpers::ScopedQCoreApplication
{
protected:
  void SetUp () override
  {
    // Create core tempo map and wrapper
    tempo_map_ = std::make_unique<TempoMap> (units::sample_rate (44100.0));
    wrapper_ = std::make_unique<TempoMapWrapper> (*tempo_map_);
  }

  void TearDown () override
  {
    wrapper_.reset ();
    tempo_map_.reset ();
  }

  std::unique_ptr<TempoMap>        tempo_map_;
  std::unique_ptr<TempoMapWrapper> wrapper_;
};

// Test initial state
TEST_F (TempoMapWrapperTest, InitialState)
{
  // Verify initial tempo event
  auto tempo_events = wrapper_->tempoEvents ();
  ASSERT_EQ (tempo_events.size (), 0);

  auto first_tempo = wrapper_->tempoAtTick (0);
  EXPECT_DOUBLE_EQ (first_tempo, 120.0);

  // Verify initial time signature
  auto time_sig_events = wrapper_->timeSignatureEvents ();
  ASSERT_EQ (time_sig_events.size (), 0);

  auto first_sig_numerator = wrapper_->timeSignatureNumeratorAtTick (0);
  auto first_sig_denominator = wrapper_->timeSignatureDenominatorAtTick (0);
  EXPECT_EQ (first_sig_numerator, 4);
  EXPECT_EQ (first_sig_denominator, 4);

  // Verify sample rate
  EXPECT_DOUBLE_EQ (wrapper_->sampleRate (), 44100.0);
}

// Test the base tempo setter at the QML adapter layer: value change,
// behavioral effect on tempoAtTick(0), and signal emission contract.
TEST_F (TempoMapWrapperTest, BaseBpmSetter)
{
  QSignalSpy base_spy (wrapper_.get (), &TempoMapWrapper::baseBpmChanged);
  QSignalSpy events_spy (wrapper_.get (), &TempoMapWrapper::tempoEventsChanged);

  // Default is 120 BPM.
  EXPECT_DOUBLE_EQ (wrapper_->baseBpm (), 120.0);

  // Change to 150.
  wrapper_->setBaseBpm (150.0);
  EXPECT_EQ (base_spy.count (), 1);
  EXPECT_EQ (events_spy.count (), 1);
  EXPECT_DOUBLE_EQ (wrapper_->baseBpm (), 150.0);
  // Base tempo drives the lookup at tick 0 (no inserted events).
  EXPECT_DOUBLE_EQ (wrapper_->tempoAtTick (0), 150.0);

  // No-op when unchanged: neither signal fires.
  wrapper_->setBaseBpm (150.0);
  EXPECT_EQ (base_spy.count (), 1);
  EXPECT_EQ (events_spy.count (), 1);
}

// Test the base time signature setters at the QML adapter layer: value change,
// behavioral effect on timeSignature...AtTick(0), and signal emission
// contract (both baseTimeSignatureChanged and timeSignatureEventsChanged).
TEST_F (TempoMapWrapperTest, BaseTimeSignatureSetters)
{
  QSignalSpy base_spy (
    wrapper_.get (), &TempoMapWrapper::baseTimeSignatureChanged);
  QSignalSpy events_spy (
    wrapper_.get (), &TempoMapWrapper::timeSignatureEventsChanged);

  // Defaults are 4/4.
  EXPECT_EQ (wrapper_->baseTimeSignatureNumerator (), 4);
  EXPECT_EQ (wrapper_->baseTimeSignatureDenominator (), 4);

  // Change numerator to 3.
  wrapper_->setBaseTimeSignatureNumerator (3);
  EXPECT_EQ (base_spy.count (), 1);
  EXPECT_EQ (events_spy.count (), 1);
  EXPECT_EQ (wrapper_->baseTimeSignatureNumerator (), 3);
  EXPECT_EQ (wrapper_->baseTimeSignatureDenominator (), 4);

  // Change denominator to 8.
  wrapper_->setBaseTimeSignatureDenominator (8);
  EXPECT_EQ (base_spy.count (), 2);
  EXPECT_EQ (events_spy.count (), 2);
  EXPECT_EQ (wrapper_->baseTimeSignatureNumerator (), 3);
  EXPECT_EQ (wrapper_->baseTimeSignatureDenominator (), 8);

  // Base time signature drives the lookup at tick 0 (no inserted events).
  EXPECT_EQ (wrapper_->timeSignatureNumeratorAtTick (0), 3);
  EXPECT_EQ (wrapper_->timeSignatureDenominatorAtTick (0), 8);

  // No-op when unchanged: neither signal fires.
  wrapper_->setBaseTimeSignatureNumerator (3);
  wrapper_->setBaseTimeSignatureDenominator (8);
  EXPECT_EQ (base_spy.count (), 2);
  EXPECT_EQ (events_spy.count (), 2);
}

// Each change of the map emits contentsChanged once, after the event
// wrappers were rebuilt and before the property signals
TEST_F (TempoMapWrapperTest, EachChangeEmitsContentsChangedOnceAfterTheWrappers)
{
  QSignalSpy changed_spy (wrapper_.get (), &TempoMapWrapper::contentsChanged);
  QSignalSpy events_spy (wrapper_.get (), &TempoMapWrapper::tempoEventsChanged);

  // The number of changes when each tempoEventsChanged was emitted
  int              changes{};
  std::vector<int> changes_at_events_changed;
  // The number of tempo events each contentsChanged saw
  std::vector<int> tempo_events_when_changed;
  QObject::connect (
    wrapper_.get (), &TempoMapWrapper::contentsChanged, wrapper_.get (),
    [&] () { ++changes; });
  QObject::connect (
    wrapper_.get (), &TempoMapWrapper::contentsChanged, wrapper_.get (), [&] () {
      tempo_events_when_changed.push_back (
        static_cast<int> (wrapper_->tempoEvents ().size ()));
    });
  QObject::connect (
    wrapper_.get (), &TempoMapWrapper::tempoEventsChanged, wrapper_.get (),
    [&] () { changes_at_events_changed.push_back (changes); });

  wrapper_->setBaseBpm (150.0);
  wrapper_->addTempoEvent (1920, 140.0, TempoEventWrapper::CurveType::Constant);
  wrapper_->clearTempoEvents ();
  wrapper_->addTimeSignatureEvent (1920, 3, 4);
  wrapper_->setBaseTimeSignatureNumerator (5);
  wrapper_->setBaseTimeSignatureDenominator (8);
  wrapper_->clearTimeSignatureEvents ();
  wrapper_->setSampleRate (48000.0);

  // Every kind of change emits the signal once
  EXPECT_EQ (changed_spy.count (), 8);
  EXPECT_EQ (events_spy.count (), 3);

  // The event wrappers were rebuilt when the signal was emitted
  ASSERT_EQ (tempo_events_when_changed.size (), 8u);
  EXPECT_EQ (tempo_events_when_changed[0], 0);
  EXPECT_EQ (tempo_events_when_changed[1], 1);
  EXPECT_EQ (tempo_events_when_changed[2], 0);

  // Each tempoEventsChanged saw its own change already
  ASSERT_EQ (changes_at_events_changed.size (), 3u);
  EXPECT_EQ (changes_at_events_changed[0], 1);
  EXPECT_EQ (changes_at_events_changed[1], 2);
  EXPECT_EQ (changes_at_events_changed[2], 3);
}

// rebuildWrappers reports a map that was changed without the wrapper: it
// emits contentsChanged and every property signal once
TEST_F (TempoMapWrapperTest, RebuildWrappersReportsADirectChange)
{
  QSignalSpy changed_spy (wrapper_.get (), &TempoMapWrapper::contentsChanged);
  QSignalSpy sample_rate_spy (
    wrapper_.get (), &TempoMapWrapper::sampleRateChanged);
  QSignalSpy base_bpm_spy (wrapper_.get (), &TempoMapWrapper::baseBpmChanged);
  QSignalSpy base_signature_spy (
    wrapper_.get (), &TempoMapWrapper::baseTimeSignatureChanged);
  QSignalSpy tempo_events_spy (
    wrapper_.get (), &TempoMapWrapper::tempoEventsChanged);
  QSignalSpy time_signature_events_spy (
    wrapper_.get (), &TempoMapWrapper::timeSignatureEventsChanged);

  // A load of a project writes the map without the wrapper
  tempo_map_->set_base_bpm (units::bpm (150.0));
  tempo_map_->add_tempo_event (
    units::ticks (1920), units::bpm (140.0), TempoMap::CurveType::Constant);

  wrapper_->rebuildWrappers ();

  EXPECT_EQ (changed_spy.count (), 1);
  EXPECT_EQ (sample_rate_spy.count (), 1);
  EXPECT_EQ (base_bpm_spy.count (), 1);
  EXPECT_EQ (base_signature_spy.count (), 1);
  EXPECT_EQ (tempo_events_spy.count (), 1);
  EXPECT_EQ (time_signature_events_spy.count (), 1);
  EXPECT_DOUBLE_EQ (wrapper_->baseBpm (), 150.0);
  EXPECT_EQ (wrapper_->tempoEvents ().size (), 1);
}

// Test tempo event signals and wrappers
TEST_F (TempoMapWrapperTest, TempoEventManagement)
{
  QSignalSpy spy (wrapper_.get (), &TempoMapWrapper::tempoEventsChanged);

  // Add tempo event
  wrapper_->addTempoEvent (1920, 140.0, TempoEventWrapper::CurveType::Constant);
  EXPECT_EQ (spy.count (), 1);

  // Verify wrapper count (only inserted events; base tempo is a separate
  // scalar property, not an entry in the list).
  auto tempo_events = wrapper_->tempoEvents ();
  EXPECT_EQ (tempo_events.size (), 1);

  // Verify new event properties
  auto new_event = tempo_events.at (0);
  EXPECT_EQ (new_event->tick (), 1920);
  EXPECT_DOUBLE_EQ (new_event->bpm (), 140.0);
  EXPECT_EQ (new_event->curve (), TempoEventWrapper::CurveType::Constant);
}

// Test time signature signals and wrappers
TEST_F (TempoMapWrapperTest, TimeSignatureManagement)
{
  QSignalSpy spy (wrapper_.get (), &TempoMapWrapper::timeSignatureEventsChanged);

  // Add time signature
  wrapper_->addTimeSignatureEvent (1920, 3, 4);
  EXPECT_EQ (spy.count (), 1);

  // Verify wrapper count (only inserted events; base time signature is a
  // separate scalar property).
  auto time_sig_events = wrapper_->timeSignatureEvents ();
  EXPECT_EQ (time_sig_events.size (), 1);

  // Verify new event properties
  auto new_sig = time_sig_events.at (0);
  EXPECT_EQ (new_sig->tick (), 1920);
  EXPECT_EQ (new_sig->numerator (), 3);
  EXPECT_EQ (new_sig->denominator (), 4);
}

// Test sample rate changes
TEST_F (TempoMapWrapperTest, SampleRateChanges)
{
  QSignalSpy spy (wrapper_.get (), &TempoMapWrapper::sampleRateChanged);

  // Change sample rate
  wrapper_->setSampleRate (48000.0);
  EXPECT_EQ (spy.count (), 1);
  EXPECT_DOUBLE_EQ (wrapper_->sampleRate (), 48000.0);
  EXPECT_DOUBLE_EQ (
    tempo_map_->get_sample_rate ().in (units::sample_rate), 48000.0);

  // No signal on same value
  wrapper_->setSampleRate (48000.0);
  EXPECT_EQ (spy.count (), 1);
}

// Test list property access
TEST_F (TempoMapWrapperTest, ListPropertyAccess)
{
  // Add multiple events
  wrapper_->addTimeSignatureEvent (1920, 3, 4);
  wrapper_->addTimeSignatureEvent (3840, 5, 8);
  wrapper_->addTempoEvent (1920, 140.0, TempoEventWrapper::CurveType::Constant);
  wrapper_->addTempoEvent (3840, 160.0, TempoEventWrapper::CurveType::Linear);

  // Verify tempo events (only inserted events; base tempo is separate).
  auto tempo_events = wrapper_->tempoEvents ();
  ASSERT_EQ (tempo_events.size (), 2);

  // Verify order (should be sorted by tick)
  EXPECT_EQ (tempo_events.at (0)->tick (), 1920);
  EXPECT_EQ (tempo_events.at (1)->tick (), 3840);

  // Verify time signature events
  auto time_sig_events = wrapper_->timeSignatureEvents ();
  ASSERT_EQ (time_sig_events.size (), 2);
  EXPECT_EQ (time_sig_events.at (0)->tick (), 1920);
  EXPECT_EQ (time_sig_events.at (1)->tick (), 3840);
}

// Test wrapper regeneration on underlying changes
TEST_F (TempoMapWrapperTest, UnderlyingChanges)
{
  // Directly modify underlying map
  tempo_map_->add_time_signature_event (
    units::ticks (1920), TimeSignature{ 3, 4 });
  tempo_map_->add_tempo_event (
    units::ticks (1920), units::bpm (140.0), TempoMap::CurveType::Constant);

  // Manually trigger rebuild (normally done via signals in real app)
  wrapper_->rebuildWrappers ();

  // Verify updates (only inserted events; base values are separate scalars).
  auto tempo_events = wrapper_->tempoEvents ();
  EXPECT_EQ (tempo_events.size (), 1);

  auto time_sig_events = wrapper_->timeSignatureEvents ();
  EXPECT_EQ (time_sig_events.size (), 1);
}

// Test musical position conversion
TEST_F (TempoMapWrapperTest, MusicalPositionConversion)
{
  // Add test data to underlying map
  tempo_map_->add_time_signature_event (
    units::ticks (1920), TimeSignature{ 3, 4 });
  wrapper_->rebuildWrappers ();

  // Test tick to musical position
  const int64_t testTick1 = 960;
  auto          posWrapper = wrapper_->getMusicalPosition (testTick1);
  auto          posDirect =
    tempo_map_->tick_to_musical_position (units::ticks (testTick1));
  EXPECT_EQ (posWrapper->bar (), posDirect.bar);
  EXPECT_EQ (posWrapper->beat (), posDirect.beat);
  EXPECT_EQ (posWrapper->sixteenth (), posDirect.sixteenth);
  EXPECT_EQ (posWrapper->tick (), posDirect.tick);
  delete posWrapper;

  // Test position after time signature change
  const int64_t testTick2 = 1920;
  posWrapper = wrapper_->getMusicalPosition (testTick2);
  posDirect = tempo_map_->tick_to_musical_position (units::ticks (testTick2));
  EXPECT_EQ (posWrapper->bar (), posDirect.bar);
  EXPECT_EQ (posWrapper->beat (), posDirect.beat);
  EXPECT_EQ (posWrapper->sixteenth (), posDirect.sixteenth);
  EXPECT_EQ (posWrapper->tick (), posDirect.tick);
  delete posWrapper;
}

// Test musical position string representation
TEST_F (TempoMapWrapperTest, MusicalPositionString)
{
  // Test basic position
  const int64_t testTick1 = 0;
  auto          strWrapper = wrapper_->getMusicalPositionString (testTick1);
  auto          posDirect =
    tempo_map_->tick_to_musical_position (units::ticks (testTick1));
  auto expectedStr = fmt::format (
    "{}.{}.{}.000", posDirect.bar, posDirect.beat, posDirect.sixteenth);
  EXPECT_EQ (utils::to_std_string (strWrapper), expectedStr);

  // Test position after some ticks
  const int64_t testTick2 = 481;
  strWrapper = wrapper_->getMusicalPositionString (testTick2);
  posDirect = tempo_map_->tick_to_musical_position (units::ticks (testTick2));
  expectedStr = fmt::format (
    "{}.{}.{}.001", posDirect.bar, posDirect.beat, posDirect.sixteenth);
  EXPECT_EQ (utils::to_std_string (strWrapper), expectedStr);
}

// Test tick from musical position conversion
TEST_F (TempoMapWrapperTest, TickFromMusicalPosition)
{
  // Test basic position
  TempoMap::MusicalPosition pos1{ 1, 1, 1, 0 };
  auto                      tickWrapper = wrapper_->getTickFromMusicalPosition (
    pos1.bar, pos1.beat, pos1.sixteenth, pos1.tick);
  auto tickDirect = tempo_map_->musical_position_to_tick (pos1);
  EXPECT_EQ (tickWrapper, tickDirect.asDouble ());

  // Test beat position
  TempoMap::MusicalPosition pos2{ 1, 2, 1, 0 };
  tickWrapper = wrapper_->getTickFromMusicalPosition (
    pos2.bar, pos2.beat, pos2.sixteenth, pos2.tick);
  tickDirect = tempo_map_->musical_position_to_tick (pos2);
  EXPECT_EQ (tickWrapper, tickDirect.asDouble ());

  // Add time signature change and test
  tempo_map_->add_time_signature_event (
    units::ticks (1920), TimeSignature{ 3, 4 });
  TempoMap::MusicalPosition pos3{ 2, 1, 1, 0 };
  tickWrapper = wrapper_->getTickFromMusicalPosition (
    pos3.bar, pos3.beat, pos3.sixteenth, pos3.tick);
  tickDirect = tempo_map_->musical_position_to_tick (pos3);
  EXPECT_EQ (tickWrapper, tickDirect.asDouble ());
}

// Test clearing tempo events via wrapper
TEST_F (TempoMapWrapperTest, ClearTempoEvents)
{
  QSignalSpy spy (wrapper_.get (), &TempoMapWrapper::tempoEventsChanged);

  // Add some tempo events first
  wrapper_->addTempoEvent (960, 140.0, TempoEventWrapper::CurveType::Constant);
  wrapper_->addTempoEvent (1920, 160.0, TempoEventWrapper::CurveType::Linear);
  wrapper_->addTempoEvent (3840, 180.0, TempoEventWrapper::CurveType::Constant);

  // Verify events were added (only inserted events; base tempo is separate).
  auto tempo_events = wrapper_->tempoEvents ();
  EXPECT_EQ (tempo_events.size (), 3);

  // Clear tempo events
  wrapper_->clearTempoEvents ();
  EXPECT_EQ (spy.count (), 4); // Signal emitted during rebuild

  // Verify all tempo events are cleared
  tempo_events = wrapper_->tempoEvents ();
  EXPECT_EQ (tempo_events.size (), 0);

  // Verify tempo lookup returns base tempo
  EXPECT_DOUBLE_EQ (wrapper_->tempoAtTick (960), 120.0);
  EXPECT_DOUBLE_EQ (wrapper_->tempoAtTick (1920), 120.0);
  EXPECT_DOUBLE_EQ (wrapper_->tempoAtTick (3840), 120.0);
}

// Test clearing time signature events via wrapper
TEST_F (TempoMapWrapperTest, ClearTimeSignatureEvents)
{
  QSignalSpy spy (wrapper_.get (), &TempoMapWrapper::timeSignatureEventsChanged);

  // Add some time signature events first
  wrapper_->addTimeSignatureEvent (1920, 3, 4);
  wrapper_->addTimeSignatureEvent (3840, 5, 8);
  wrapper_->addTimeSignatureEvent (5760, 7, 16);

  // Verify events were added (only inserted events; base time signature is
  // separate).
  auto time_sig_events = wrapper_->timeSignatureEvents ();
  EXPECT_EQ (time_sig_events.size (), 3);

  // Clear time signature events
  wrapper_->clearTimeSignatureEvents ();
  EXPECT_EQ (spy.count (), 4); // Signal emitted during rebuild

  // Verify all time signature events are cleared
  time_sig_events = wrapper_->timeSignatureEvents ();
  EXPECT_EQ (time_sig_events.size (), 0);

  // Verify time signature lookup returns base time signature
  EXPECT_EQ (wrapper_->timeSignatureNumeratorAtTick (1920), 4);
  EXPECT_EQ (wrapper_->timeSignatureDenominatorAtTick (1920), 4);
  EXPECT_EQ (wrapper_->timeSignatureNumeratorAtTick (3840), 4);
  EXPECT_EQ (wrapper_->timeSignatureDenominatorAtTick (3840), 4);
  EXPECT_EQ (wrapper_->timeSignatureNumeratorAtTick (5760), 4);
  EXPECT_EQ (wrapper_->timeSignatureDenominatorAtTick (5760), 4);
}

// Test clearing both types of events
TEST_F (TempoMapWrapperTest, ClearBothEventTypes)
{
  QSignalSpy tempoSpy (wrapper_.get (), &TempoMapWrapper::tempoEventsChanged);
  QSignalSpy timeSigSpy (
    wrapper_.get (), &TempoMapWrapper::timeSignatureEventsChanged);

  // Add events (time signature first)
  wrapper_->addTimeSignatureEvent (1920, 3, 4);
  wrapper_->addTempoEvent (960, 140.0, TempoEventWrapper::CurveType::Constant);

  // Clear both types
  wrapper_->clearTempoEvents ();
  wrapper_->clearTimeSignatureEvents ();

  EXPECT_EQ (tempoSpy.count (), 2);   // Each clear emits 2 signals
  EXPECT_EQ (timeSigSpy.count (), 2); // Each clear emits 2 signals

  // Verify both are cleared
  auto tempoEvents = wrapper_->tempoEvents ();
  auto timeSigEvents = wrapper_->timeSignatureEvents ();
  EXPECT_EQ (tempoEvents.size (), 0);
  EXPECT_EQ (timeSigEvents.size (), 0);

  // Verify musical position still works with defaults
  auto pos = wrapper_->getMusicalPosition (1920);
  EXPECT_EQ (pos->bar (), 1); // Should be bar 1 in default 4/4 time (1920 ticks
                              // = 0.5 bar)
  EXPECT_EQ (pos->beat (), 3); // 1920 ticks = 2 beats = beat 3
  EXPECT_EQ (pos->sixteenth (), 1);
  EXPECT_EQ (pos->tick (), 0);
  delete pos;
}

// Test clearing empty map
TEST_F (TempoMapWrapperTest, ClearEmptyMap)
{
  QSignalSpy tempoSpy (wrapper_.get (), &TempoMapWrapper::tempoEventsChanged);
  QSignalSpy timeSigSpy (
    wrapper_.get (), &TempoMapWrapper::timeSignatureEventsChanged);

  // Clear empty map - should still emit signals
  wrapper_->clearTempoEvents ();
  wrapper_->clearTimeSignatureEvents ();

  EXPECT_EQ (tempoSpy.count (), 1);
  EXPECT_EQ (timeSigSpy.count (), 1);

  // Should still work with defaults
  EXPECT_DOUBLE_EQ (wrapper_->tempoAtTick (0), 120.0);
  EXPECT_EQ (wrapper_->timeSignatureNumeratorAtTick (0), 4);
  EXPECT_EQ (wrapper_->timeSignatureDenominatorAtTick (0), 4);
}

// Test clearing and adding new events
TEST_F (TempoMapWrapperTest, ClearAndAddNewEvents)
{
  // Add initial events (time signature first)
  wrapper_->addTimeSignatureEvent (1920, 3, 4);
  wrapper_->addTempoEvent (960, 140.0, TempoEventWrapper::CurveType::Constant);

  // Clear events
  wrapper_->clearTempoEvents ();
  wrapper_->clearTimeSignatureEvents ();

  // Add new events after clearing (time signature first)
  wrapper_->addTimeSignatureEvent (960, 6, 8);
  wrapper_->addTempoEvent (480, 130.0, TempoEventWrapper::CurveType::Linear);

  // Verify new events work
  EXPECT_DOUBLE_EQ (wrapper_->tempoAtTick (480), 130.0);
  EXPECT_EQ (wrapper_->timeSignatureNumeratorAtTick (960), 6);
  EXPECT_EQ (wrapper_->timeSignatureDenominatorAtTick (960), 8);

  // Verify wrapper counts (only inserted events; base values are separate).
  auto tempoEvents = wrapper_->tempoEvents ();
  auto timeSigEvents = wrapper_->timeSignatureEvents ();
  EXPECT_EQ (tempoEvents.size (), 1);
  EXPECT_EQ (timeSigEvents.size (), 1);
}

// Test musical position after clearing
TEST_F (TempoMapWrapperTest, MusicalPositionAfterClearing)
{
  // Add time signature change
  wrapper_->addTimeSignatureEvent (1920, 3, 4);

  // Verify position before clearing
  auto pos = wrapper_->getMusicalPosition (3840);
  EXPECT_EQ (pos->bar (), 1); // Bar 1 in 4/4 time (3840 ticks = 1 bar)
  delete pos;

  // Clear time signature events
  wrapper_->clearTimeSignatureEvents ();

  // Verify position after clearing (should be in default 4/4 time)
  pos = wrapper_->getMusicalPosition (3840);
  EXPECT_EQ (pos->bar (), 2); // Bar 2 in 4/4 time (3840 ticks = 1 bar)
  EXPECT_EQ (pos->beat (), 1);
  EXPECT_EQ (pos->sixteenth (), 1);
  EXPECT_EQ (pos->tick (), 0);
  delete pos;

  // Test tick from position after clearing
  auto tick = wrapper_->getTickFromMusicalPosition (1, 1, 1, 0);
  EXPECT_EQ (tick, 0);
}

} // namespace zrythm::dsp
