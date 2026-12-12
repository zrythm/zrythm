// SPDX-FileCopyrightText: © 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "dsp/curve.h"
#include "dsp/position.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "utils/icloneable.h"

#include <nlohmann/json_fwd.hpp>

namespace zrythm::structure::arrangement
{
class ArrangerObjectFadeRange : public QObject
{
  Q_OBJECT
  Q_PROPERTY (zrythm::dsp::Position * fadeInLength READ fadeInLength CONSTANT)
  Q_PROPERTY (zrythm::dsp::Position * fadeOutLength READ fadeOutLength CONSTANT)
  Q_PROPERTY (
    zrythm::dsp::CurveOptionsQmlAdapter * fadeInCurveOpts READ fadeInCurveOpts
      CONSTANT)
  Q_PROPERTY (
    zrythm::dsp::CurveOptionsQmlAdapter * fadeOutCurveOpts READ fadeOutCurveOpts
      CONSTANT)
  QML_ELEMENT
  QML_UNCREATABLE ("")

public:
  ArrangerObjectFadeRange (
    const dsp::Position        &start_position,
    const dsp::TempoMapWrapper &tempo_map_wrapper,
    QObject *                   parent = nullptr);

  // ========================================================================
  // QML Interface
  // ========================================================================

  dsp::Position * fadeInLength () const { return fade_in_length_.get (); }
  dsp::Position * fadeOutLength () const { return fade_out_length_.get (); }
  dsp::CurveOptionsQmlAdapter * fadeInCurveOpts () const
  {
    return fade_in_opts_adapter_.get ();
  }
  dsp::CurveOptionsQmlAdapter * fadeOutCurveOpts () const
  {
    return fade_out_opts_adapter_.get ();
  }

  Q_SIGNAL void fadePropertiesChanged ();

  // ========================================================================

  /**
   * Gets the normalized Y (ie, gain from 0-1) for a normalized X, for a fade.
   *
   * @param x Normalized x.
   * @param fade_in True for in, false for out.
   */
  double get_normalized_y_for_fade (double x, bool fade_in) const
  {
    if (fade_in)
      {
        return fadeInCurveOpts ()->normalizedY (x, false);
      }

    return fadeOutCurveOpts ()->normalizedY (x, true);
  }

protected:
  friend void init_from (
    ArrangerObjectFadeRange       &obj,
    const ArrangerObjectFadeRange &other,
    utils::ObjectCloneType         clone_type)
  {
    obj.fade_in_length_->setTicks (other.fade_in_length_->ticks ());
    obj.fade_out_length_->setTicks (other.fade_out_length_->ticks ());
    obj.fade_in_opts_ = other.fade_in_opts_;
    obj.fade_out_opts_ = other.fade_out_opts_;
  }

private:
  static constexpr auto kFadeInOffsetKey = "fadeInOffset"sv;
  static constexpr auto kFadeOutOffsetKey = "fadeOutOffset"sv;
  static constexpr auto kFadeInOptsKey = "fadeInOpts"sv;
  static constexpr auto kFadeOutOptsKey = "fadeOutOpts"sv;
  friend void
  to_json (nlohmann::json &j, const ArrangerObjectFadeRange &object);
  friend void
  from_json (const nlohmann::json &j, ArrangerObjectFadeRange &object);

  BOOST_DESCRIBE_CLASS (
    ArrangerObjectFadeRange,
    (),
    (),
    (),
    (fade_in_length_, fade_out_length_, fade_in_opts_, fade_out_opts_))

private:
  /**
   * @brief Length of the fade-in, in project ticks counted from the clip
   * start.
   *
   * Fade lengths are not warped through ContentTimeWarp: they apply to the
   * already-stretched output audio.
   *
   * @note Currently tick-based only. Future work may add a seconds-based mode
   * (for real-time fade durations independent of tempo). The most natural
   * extension would be to store @c units::precise_second_t internally and
   * derive ticks for display via the tempo map — or a @c FadeDuration type
   * wrapping a tick/second variant with a user-selectable mode. Plain
   * @c Position today does not constrain either option.
   */
  utils::QObjectUniquePtr<dsp::Position> fade_in_length_;

  /**
   * @brief Length of the fade-out, in project ticks.
   *
   * The fade-out covers the last @c fade_out_length_ ticks of the clip. It is
   * not warped; see @ref fade_in_length_.
   */
  utils::QObjectUniquePtr<dsp::Position> fade_out_length_;

  /** Fade in curve options. */
  dsp::CurveOptions                                    fade_in_opts_;
  utils::QObjectUniquePtr<dsp::CurveOptionsQmlAdapter> fade_in_opts_adapter_;

  /** Fade out curve options. */
  dsp::CurveOptions                                    fade_out_opts_;
  utils::QObjectUniquePtr<dsp::CurveOptionsQmlAdapter> fade_out_opts_adapter_;
};
} // namespace zrythm::structure::arrangement
