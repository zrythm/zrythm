// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>

#include "frontends/gui/qquick/spectrum_analyzer_canvas_item.h"

#include <QQuickWindow>
#include <QTest>
#include <QTimer>

#include "port_observation_fixture.h"
#include <gtest/gtest.h>

namespace zrythm::frontends::gui::qquick
{

class SpectrumAnalyzerCanvasItemTest
    : public test_helpers::PortObservationTestFixture
{
protected:
  SpectrumAnalyzerCanvasItemTest ()
  {
    item_.setWidth (100);
    item_.setHeight (100);
    item_.setSampleRate (sample_rate_.in<float> (units::sample_rate));
    item_.setStereoPort (port_);
    item_.setPortObservationManager (&manager_);
  }

  // Delivers one block of @p value and runs one spectrum update
  void update_with (float value)
  {
    push_samples (value);
    item_.process_audio ();
  }

  bool spectrum_is_zero () const
  {
    return std::ranges::all_of (item_.spectrumData (), [] (float bin) {
      return bin == 0.f;
    });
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

  QQuickWindow               window_;
  SpectrumAnalyzerCanvasItem item_;
};

// A signal raises the spectrum and schedules a repaint.
TEST_F (SpectrumAnalyzerCanvasItemTest, SignalUpdatesSpectrum)
{
  ASSERT_TRUE (activate_item ());
  update_with (0.5f);

  EXPECT_EQ (item_.spectrumGeneration (), 1u);
  EXPECT_FALSE (spectrum_is_zero ());
}

// When the signal stops, the spectrum falls back to zero within a bounded
// number of updates. From then on silence schedules no repaint, and a new
// signal schedules one again.
TEST_F (SpectrumAnalyzerCanvasItemTest, SilenceStopsUpdatesAtRest)
{
  ASSERT_TRUE (activate_item ());
  update_with (0.5f);

  constexpr int max_falloff_updates = 200;
  int           updates = 0;
  while (!spectrum_is_zero () && updates < max_falloff_updates)
    {
      update_with (0.f);
      ++updates;
    }
  EXPECT_TRUE (spectrum_is_zero ());

  const auto generation_at_rest = item_.spectrumGeneration ();
  update_with (0.f);
  update_with (0.f);
  EXPECT_EQ (item_.spectrumGeneration (), generation_at_rest);

  update_with (0.5f);
  EXPECT_GT (item_.spectrumGeneration (), generation_at_rest);
}

// The update timer runs only while the item is shown in an exposed window.
TEST_F (SpectrumAnalyzerCanvasItemTest, TimerRunsOnlyWhileShown)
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

// A steady spectrum whose bins stay below the smallest drawn height keeps
// the display at rest.
TEST_F (SpectrumAnalyzerCanvasItemTest, SubThresholdSpectrumStaysAtRest)
{
  ASSERT_TRUE (activate_item ());
  // DC at this amplitude gives the lowest bin a level above the -60 dBFS
  // floor and below the smallest drawn height
  constexpr float sub_threshold_dc = 8.05e-6f;
  update_with (sub_threshold_dc);
  update_with (sub_threshold_dc);
  const auto generation = item_.spectrumGeneration ();
  update_with (sub_threshold_dc);
  update_with (sub_threshold_dc);

  EXPECT_EQ (item_.spectrumGeneration (), generation);
  EXPECT_TRUE (spectrum_is_zero ());
}

// The update timer stops when the observed port or manager is cleared.
TEST_F (SpectrumAnalyzerCanvasItemTest, TimerStopsWhenPortOrManagerCleared)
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
