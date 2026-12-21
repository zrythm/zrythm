// SPDX-FileCopyrightText: © 2019-2021, 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <span>

#include "dsp/fader.h"
#include "dsp/metronome.h"
#include "utils/iobject_registry.h"
#include "utils/object_registry.h"
#include "utils/typed_uuid_reference.h"

namespace zrythm::dsp
{

/**
 * @brief Abstraction to control the signal coming in from Master and going out
 * into the speakers.
 *
 * For example, the control room allows to specify how Listen will work on each
 * Channel and to set overall volume after the Master Channel so you can change
 * the volume without touching the Master Fader.
 */
class ControlRoom : public QObject
{
  Q_OBJECT
  Q_PROPERTY (
    bool dimOutput READ dimOutput WRITE setDimOutput NOTIFY dimOutputChanged)
  Q_PROPERTY (
    zrythm::dsp::ProcessorParameter * muteVolume READ muteVolume CONSTANT)
  Q_PROPERTY (
    zrythm::dsp::ProcessorParameter * listenVolume READ listenVolume CONSTANT)
  Q_PROPERTY (
    zrythm::dsp::ProcessorParameter * dimVolume READ dimVolume CONSTANT)
  Q_PROPERTY (zrythm::dsp::Fader * monitorFader READ monitorFader CONSTANT)
  Q_PROPERTY (zrythm::dsp::Metronome * metronome READ metronome CONSTANT FINAL)
  QML_ELEMENT
  QML_UNCREATABLE ("")

public:
  using RealtimeFaders = std::span<const dsp::Fader * const>;
  using RealtimeFadersProvider = std::function<RealtimeFaders ()>;

  /**
   * @param registry The application registry the control room's state
   *   registers in. It also owns the monitor fader and the metronome, and
   *   the ports and parameters of both are in it.
   * @param metronome_emphasis_sample Bar-click sample played by the metronome.
   * @param metronome_normal_sample Beat-click sample played by the metronome.
   * @param rt_faders_provider Returns the channel faders to scan for Listen
   *   state during each processing cycle.
   */
  ControlRoom (
    utils::ObjectRegistry  &registry,
    juce::AudioSampleBuffer metronome_emphasis_sample,
    juce::AudioSampleBuffer metronome_normal_sample,
    RealtimeFadersProvider  rt_faders_provider,
    QObject *               parent = nullptr);

  // ========================================================================
  // QML Interface
  // ========================================================================

  bool dimOutput () const { return dim_output_.load (); }
  void setDimOutput (bool dim)
  {
    bool expected = !dim;
    if (dim_output_.compare_exchange_strong (expected, dim))
      {
        Q_EMIT dimOutputChanged (dim);
      }
  }
  Q_SIGNAL void dimOutputChanged (bool dim);

  dsp::ProcessorParameter * muteVolume () const { return mute_volume_; }
  dsp::ProcessorParameter * listenVolume () const { return listen_volume_; }
  dsp::ProcessorParameter * dimVolume () const { return dim_volume_; }
  auto * monitorFader () const { return monitor_fader_.get (); }
  auto * metronome () const { return metronome_.get (); }

  // ========================================================================

private:
  /**
   * @brief The application registry the control room's state registers
   * in.
   */
  utils::ObjectRegistry &registry_;

  /**
   * The volume to set muted channels to when
   * soloing/muting.
   */
  utils::TypedUuidReference<dsp::ProcessorParameter> mute_volume_id_;

  /**
   * The volume to set listened channels to when
   * Listen is enabled on a Channel.
   */
  utils::TypedUuidReference<dsp::ProcessorParameter> listen_volume_id_;

  /**
   * The volume to set other channels to when Listen
   * is enabled on a Channel, or the monitor when
   * dim is enabled.
   */
  utils::TypedUuidReference<dsp::ProcessorParameter> dim_volume_id_;

  /**
   * Cached for the processing callbacks, which run on the audio thread
   * and must not touch the registry; the references above keep the
   * objects alive.
   */
  dsp::ProcessorParameter * mute_volume_ = nullptr;
  dsp::ProcessorParameter * listen_volume_ = nullptr;
  dsp::ProcessorParameter * dim_volume_ = nullptr;

  /** Dim the output volume. */
  std::atomic_bool dim_output_ = false;

  /**
   * Monitor fader.
   *
   * The Master stereo out should connect to this. It is registered in
   * @ref registry_, which owns it.
   */
  utils::TypedUuidReference<dsp::Fader> monitor_fader_;

  /**
   * Metronome.
   *
   * The metronome is a global processor that connects to the monitor fader.
   * Its tempo map is set by the active project. It is registered in
   * @ref registry_, which owns it.
   */
  utils::TypedUuidReference<dsp::Metronome> metronome_;

  RealtimeFadersProvider rt_faders_provider_;
};

}
