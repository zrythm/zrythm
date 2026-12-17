// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <ranges>

#include "frontends/gui/qquick/live_waveform_canvas_item.h"

#include <QQuickWindow>
#include <QTest>
#include <QTimer>

#include "port_observation_fixture.h"
#include <gtest/gtest.h>

namespace zrythm::frontends::gui::qquick
{

class LiveWaveformCanvasItemTest : public test_helpers::PortObservationTestFixture
{
protected:
  LiveWaveformCanvasItemTest ()
  {
    item_.setWidth (100);
    item_.setHeight (100);
    item_.setStereoPort (port_);
    item_.setPortObservationManager (&manager_);
  }

  // Delivers one block of @p value and runs one waveform update
  void update_with (float value)
  {
    push_samples (value);
    item_.process_audio ();
  }

  float waveform_magnitude () const
  {
    const auto * buffer = item_.audioBuffer ();
    return buffer->getMagnitude (0, 0, buffer->getNumSamples ());
  }

  // Shows the item in an exposed offscreen window so the item observes
  // audio. Returns false when its update timer does not start.
  bool activate_item ()
  {
    item_.setParentItem (window_.contentItem ());
    window_.resize (200, 200);
    window_.show ();
    const auto timers = item_.findChildren<QTimer *> ();
    if (timers.size () != 1)
      {
        ADD_FAILURE () << "expected one update timer, found " << timers.size ();
        return false;
      }
    return QTest::qWaitFor ([&timers] () {
      return timers.front ()->isActive ();
    });
  }

  QQuickWindow           window_;
  LiveWaveformCanvasItem item_;
};

// A signal updates the waveform and schedules a repaint.
TEST_F (LiveWaveformCanvasItemTest, SignalUpdatesWaveform)
{
  ASSERT_TRUE (activate_item ());
  update_with (0.5f);

  EXPECT_EQ (item_.bufferGeneration (), 1u);
  EXPECT_GT (waveform_magnitude (), 0.f);
}

// A viewer that receives silence from the start draws the flat waveform
// once and then schedules no repaint.
TEST_F (LiveWaveformCanvasItemTest, InitialSilenceDrawsOnce)
{
  ASSERT_TRUE (activate_item ());
  update_with (0.f);
  const auto generation = item_.bufferGeneration ();

  update_with (0.f);
  update_with (0.f);

  EXPECT_EQ (item_.bufferGeneration (), generation);
  EXPECT_FLOAT_EQ (waveform_magnitude (), 0.f);
}

// When the signal stops, silence replaces the waveform with a flat line.
// From then on silence schedules no repaint, and a new signal schedules
// one again.
TEST_F (LiveWaveformCanvasItemTest, SilenceStopsUpdatesAtRest)
{
  ASSERT_TRUE (activate_item ());
  update_with (0.5f);

  // The rolling buffers hold 2048 samples per channel. Ten blocks of 256
  // samples replace their content completely.
  for (const auto _ : std::views::iota (0, 10))
    {
      update_with (0.f);
    }
  const auto generation_at_rest = item_.bufferGeneration ();
  EXPECT_FLOAT_EQ (waveform_magnitude (), 0.f);

  update_with (0.f);
  update_with (0.f);
  EXPECT_EQ (item_.bufferGeneration (), generation_at_rest);

  update_with (0.5f);
  EXPECT_GT (item_.bufferGeneration (), generation_at_rest);
}

// Input below the silence threshold is drawn as a flat line. Once the
// rolling buffers hold only such samples, the waveform schedules no
// repaint.
TEST_F (LiveWaveformCanvasItemTest, InaudibleInputStopsUpdatesAtRest)
{
  ASSERT_TRUE (activate_item ());
  constexpr float inaudible = 1e-7f;

  // The rolling buffers hold 2048 samples per channel. Ten blocks of 256
  // samples replace their content completely.
  for (const auto _ : std::views::iota (0, 10))
    {
      update_with (inaudible);
    }
  const auto generation_at_rest = item_.bufferGeneration ();

  update_with (inaudible);
  EXPECT_EQ (item_.bufferGeneration (), generation_at_rest);
  EXPECT_LE (waveform_magnitude (), 1e-6f);

  update_with (0.5f);
  EXPECT_GT (item_.bufferGeneration (), generation_at_rest);
}

// The update timer runs only while the item is shown in an exposed window.
TEST_F (LiveWaveformCanvasItemTest, TimerRunsOnlyWhileShown)
{
  const auto timers = item_.findChildren<QTimer *> ();
  ASSERT_EQ (timers.size (), 1);
  EXPECT_FALSE (timers.front ()->isActive ());

  QQuickWindow window;
  item_.setParentItem (window.contentItem ());
  window.resize (200, 200);
  window.show ();
  ASSERT_TRUE (QTest::qWaitFor ([&timers] () {
    return timers.front ()->isActive ();
  }));

  window.hide ();
  EXPECT_TRUE (QTest::qWaitFor ([&timers] () {
    return !timers.front ()->isActive ();
  }));
}

// The update timer stops when the observed port or manager is cleared.
TEST_F (LiveWaveformCanvasItemTest, TimerStopsWhenPortOrManagerCleared)
{
  ASSERT_TRUE (activate_item ());
  const auto timers = item_.findChildren<QTimer *> ();
  ASSERT_EQ (timers.size (), 1);
  EXPECT_TRUE (timers.front ()->isActive ());

  item_.setStereoPort (nullptr);
  EXPECT_FALSE (timers.front ()->isActive ());

  item_.setStereoPort (port_);
  EXPECT_TRUE (timers.front ()->isActive ());

  item_.setPortObservationManager (nullptr);
  EXPECT_FALSE (timers.front ()->isActive ());

  item_.setStereoPort (nullptr);
  item_.setStereoPort (port_);
  EXPECT_FALSE (timers.front ()->isActive ());

  item_.setPortObservationManager (&manager_);
  EXPECT_TRUE (timers.front ()->isActive ());
}
}
