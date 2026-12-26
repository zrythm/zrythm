// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "frontends/gui/qquick/clip_canvas_item_base.h"

#include <QColor>

#include <juce_audio_basics/juce_audio_basics.h>

namespace zrythm::frontends::gui::qquick
{

class WaveformCanvasRenderer;

/**
 * @brief Generic base for hardware-accelerated waveform rendering.
 *
 * Owns the audio buffer storage and visual properties.
 * Subclasses fill audio_buffer_ or call setAudioBufferSource().
 * Not registered to QML — use a derived class for QML usage.
 */
class WaveformCanvasItem : public ClipCanvasItemBase
{
  Q_OBJECT

  Q_PROPERTY (
    QColor waveformColor READ waveformColor WRITE setWaveformColor NOTIFY
      waveformColorChanged)
  Q_PROPERTY (
    QColor outlineColor READ outlineColor WRITE setOutlineColor NOTIFY
      outlineColorChanged)

public:
  explicit WaveformCanvasItem (QQuickItem * parent = nullptr);

  QCanvasPainterItemRenderer * createItemRenderer () const override;

  QColor waveformColor () const { return waveform_color_; }
  void   setWaveformColor (const QColor &color);
  QColor outlineColor () const { return outline_color_; }
  void   setOutlineColor (const QColor &color);

  const juce::AudioSampleBuffer * audioBuffer () const
  {
    const auto * buffer =
      audio_buffer_source_ != nullptr ? audio_buffer_source_ : &audio_buffer_;
    return buffer->getNumSamples () > 0 ? buffer : nullptr;
  }

  /**
   * @brief Monotonically increasing counter bumped on each buffer change.
   *
   * The renderer compares this against its own stored value to decide
   * whether peak recomputation is needed — pure read-only access.
   */
  uint64_t bufferGeneration () const { return buffer_generation_; }

protected:
  /**
   * @brief Bumps the generation counter and schedules a repaint.
   *
   * Call after the audio buffer or its source changes.
   */
  void notifyBufferChanged ();

  /**
   * @brief Sets the audio the waveform shows to a buffer owned elsewhere.
   *
   * The buffer must stay alive while the item shows it. Pass nullptr to
   * show @ref audio_buffer_.
   */
  void setAudioBufferSource (const juce::AudioSampleBuffer * buffer)
  {
    audio_buffer_source_ = buffer;
  }

  juce::AudioSampleBuffer audio_buffer_;

private:
  /** Buffer owned elsewhere that the waveform shows, or nullptr. */
  const juce::AudioSampleBuffer * audio_buffer_source_{};

Q_SIGNALS:
  void waveformColorChanged ();
  void outlineColorChanged ();

private:
  QColor   waveform_color_;
  QColor   outline_color_;
  uint64_t buffer_generation_ = 0;
};

} // namespace zrythm::frontends::gui::qquick
