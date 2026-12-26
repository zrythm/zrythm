// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include "dsp/rendered_clip.h"
#include "dsp/tick_types.h"
#include "dsp/time_warp_map.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/loop_segment_iterator.h"
#include "utils/audio.h"
#include "utils/units.h"

#include <juce_audio_basics/juce_audio_basics.h>

namespace zrythm::structure::arrangement
{

/** Why a clip cannot be rendered. */
enum class ClipRenderError : std::uint8_t
{
  /** The clip is shorter than one tick, or its loop markers do not form a
   * loop region of positive length inside the clip. */
  InvalidLoopMarkers,
  /** The audio source of the clip is absent or cannot be read. */
  SourceUnreadable,
};

/** Returns the name of @p error. */
constexpr std::string_view
to_string (ClipRenderError error)
{
  switch (error)
    {
    case ClipRenderError::InvalidLoopMarkers:
      return "invalid loop markers";
    case ClipRenderError::SourceUnreadable:
      return "unreadable audio source";
    }
  return "unknown error";
}

/** How a rendered clip plays. */
enum class ClipRenderMode : std::uint8_t
{
  /** The clip plays over its span and stops at its end. Every pass of the
   * clip lies where the tempo map puts it. */
  Timeline,
  /** The clip plays its first pass and repeats its loop pass for as long as
   * it plays. Both passes lie where the tempo map puts them when the clip is
   * rendered. A later pass repeats the loop pass at its rendered length, so
   * a tempo change or ramp after the loop pass leaves the clip out of step
   * with the tempo map. */
  Launcher,
};

/**
 * @brief Renders the playback data of clips and automation curves.
 */
class ClipRenderer final
{
public:
  /**
   * @brief Renders the MIDI events of @p clip in the layout of @p mode.
   *
   * With @ref ClipRenderMode::Timeline the clip holds a first pass and one
   * loop pass when every pass of its span has the same timeline length, and
   * one pass over the whole span otherwise.
   *
   * @return The rendered clip, or @ref ClipRenderError::InvalidLoopMarkers
   * when the loop markers do not form a first pass and a loop region of
   * positive length.
   */
  [[nodiscard]] static std::
    expected<std::shared_ptr<const dsp::RenderedMidiClip>, ClipRenderError>
    render_midi (const MidiClip &clip, ClipRenderMode mode);

  /**
   * @brief Renders the MIDI events of the chords of @p clip in the layout of
   * @p mode, with the behavior of render_midi().
   *
   * @return The rendered clip, or @ref ClipRenderError::InvalidLoopMarkers
   * when the loop markers do not form a first pass and a loop region of
   * positive length.
   */
  [[nodiscard]] static std::
    expected<std::shared_ptr<const dsp::RenderedMidiClip>, ClipRenderError>
    render_midi (const ChordClip &clip, ClipRenderMode mode);

  /**
   * @brief Renders the audio of @p clip in the layout of @p mode, in two
   * channels at the sample rate of the project, with the clip gain
   * applied and no fades.
   *
   * With @ref ClipRenderMode::Timeline the clip holds a first pass and one
   * loop pass when every pass of its span is stretched the same way, and
   * one pass over the whole span otherwise.
   *
   * The loop pass is stretched with the audio that follows it as context,
   * then cut.
   *
   * @return The rendered clip, or the reason why it cannot be rendered.
   */
  [[nodiscard]] static std::
    expected<std::shared_ptr<const dsp::RenderedAudioClip>, ClipRenderError>
    render_audio (const AudioClip &clip, ClipRenderMode mode);

  /**
   * @brief Returns whether the Timeline render of @p clip is its audio
   * source itself, played once.
   *
   * This holds when @p clip has no transform entries, repeats no loop pass
   * over its span, and is not stretched. The clip start marker is then at
   * the first frame of the source: each sample of the render is the source
   * frame at the index of the sample, with the clip gain applied, and
   * samples past the end of the source are silent.
   *
   * @return false when @p clip has no audio source or when its loop markers
   * do not form a loop region.
   */
  [[nodiscard]] static bool plays_the_source_once (const AudioClip &clip);

  /**
   * @brief Returns the render of @p clip in ClipRenderMode::Timeline for
   * its current length.
   *
   * @p rendered is the Timeline render of @p clip at another length. When
   * @p clip plays its source once (see @ref plays_the_source_once), the
   * audio after the end of @p rendered is read and appended to a copy of
   * @p rendered, which is cut at the end of @p clip when @p rendered is
   * longer than @p clip. Otherwise the clip is rendered again as by
   * render_audio().
   *
   * @pre When @p clip plays its source once, only the length of @p clip
   * changed since @p rendered was made.
   * @return The rendered clip, or the reason why it cannot be rendered.
   */
  [[nodiscard]] static std::expected<
    std::shared_ptr<const dsp::RenderedAudioClip>,
    ClipRenderError>
  extend_audio_render (
    const AudioClip              &clip,
    const dsp::RenderedAudioClip &rendered);

  /**
   * @brief Returns the Timeline render of @p clip for its current length
   * after frames were appended to its audio source, from the render of
   * @p clip made before the append.
   *
   * @p rendered is the Timeline render of @p clip before the append. The
   * length of @p clip may have changed since @p rendered was made. When
   * @p clip plays its source once (see @ref plays_the_source_once), the
   * samples of @p rendered before @p first_new_frame are kept, up to the
   * end of @p clip, and the playback stream of @p clip is read again from
   * the end of the kept samples on and appended to them. Otherwise the
   * clip is rendered again as by render_audio().
   *
   * @param rendered The Timeline render of @p clip before the append.
   * @param first_new_frame The number of frames of the audio source of
   * @p clip before the append.
   * @pre @p clip played its source once when @p rendered was made. Since
   * then the clip start marker and the gain of @p clip did not change, and
   * the audio source of @p clip gained frames only by the append.
   * @pre @p first_new_frame is not negative.
   * @return The rendered clip, or the reason why it cannot be rendered.
   */
  [[nodiscard]] static std::expected<
    std::shared_ptr<const dsp::RenderedAudioClip>,
    ClipRenderError>
  render_audio_from_source_frame (
    const AudioClip              &clip,
    const dsp::RenderedAudioClip &rendered,
    units::sample_t               first_new_frame);

  /**
   * @brief A single control point in a rendered automation curve.
   *
   * Positions are timeline ticks relative to the clip start (tick 0 = clip
   * start). Curve parameters come from the AutomationPoint whose curve
   * segment drives the region starting at this point.
   *
   * The @c curve_origin_* fields carry the original AP-pair domain so that
   * when a boundary point splits an AP pair (e.g. clip-start or loop-wrap),
   * the consumer can evaluate the curve at the correct ratio within the
   * original domain — not the truncated [boundary, next-AP] span.
   */
  struct RenderedAutomationPoint
  {
    dsp::TimelineTick            position;
    float                        value;
    dsp::CurveOptions::Algorithm curve_algo;
    float                        curve_curviness;

    /// The AP pair that drives the curve starting at this point.
    /// For actual APs: origin_start == position, value_a == value.
    /// For boundary interpolations: spans the full original AP-to-AP range.
    dsp::TimelineTick curve_origin_start;
    dsp::TimelineTick curve_origin_end;
    float             curve_origin_value_a;
    float             curve_origin_value_b;
  };

  /**
   * @brief Serializes an AutomationClip to a list of control points in
   * timeline-tick space (relative to clip start).
   *
   * Walks the loop segments of the clip. When a loop iteration boundary
   * falls between two automation points, an interpolated control point is
   * inserted so the curve resumes correctly.
   *
   * Points are sorted by position. Callers that need absolute timeline
   * positions should add @c clip.position()->asTick() to each point's
   * position.
   *
   * @param clip The automation clip to serialize.
   * @param points Output vector of control points.
   */
  static void serialize_to_points (
    const AutomationClip                 &clip,
    std::vector<RenderedAutomationPoint> &points) [[clang::blocking]];

private:
  struct LoopParameters;

  /**
   * @brief Returns the loop bounds of @p clip with the loop markers limited
   * to the clip length and a loop region of at least one tick.
   *
   * The loop start moves down to lengthen a shorter loop. The loop end
   * moves up when the loop ends inside the first tick of the clip.
   *
   * @return std::nullopt when the clip is shorter than one tick or when its
   * loop region is empty, starts at or beyond the end of the clip, or lies
   * before the clip start.
   */
  static std::optional<LoopParameters> get_loop_bounds (const Clip &clip);

  template <ClipObject ClipT>
  static std::
    expected<std::shared_ptr<const dsp::RenderedMidiClip>, ClipRenderError>
    render_midi_impl (const ClipT &clip, ClipRenderMode mode);

  /**
   * @brief Renders the audio of @p clip as one pass that plays the whole
   * clip and does not repeat.
   */
  static std::
    expected<std::shared_ptr<const dsp::RenderedAudioClip>, ClipRenderError>
    render_audio_unrolled (const AudioClip &clip, const LoopParameters &bounds);

  /**
   * @brief Renders the audio of @p clip as its first pass and one loop pass.
   */
  static std::
    expected<std::shared_ptr<const dsp::RenderedAudioClip>, ClipRenderError>
    render_audio_looping (const AudioClip &clip, const LoopParameters &bounds);

  /**
   * @brief Plan of an audio render up to a position of unwound content: the
   * length of that content in native and in timeline samples, and the map
   * from one to the other.
   */
  struct AudioRenderPlan
  {
    /// Length of the rendered content at the speed of the audio source.
    units::sample_t native_length;
    /// Length of the rendered content on the timeline.
    units::sample_t timeline_length;
    /// Whether the native audio must be stretched to reach the timeline
    /// length.
    bool needs_stretch{};
    /// Map from native to timeline samples. Its source length equals @ref
    /// native_length and its output length equals @ref timeline_length. The
    /// map is empty when the clip has no source BPM.
    dsp::TimeWarpMap warp;
  };

  /**
   * @brief Plans the render of the content of @p clip up to @p render_end of
   * unwound content.
   */
  static AudioRenderPlan
  plan_audio_render (const AudioClip &clip, dsp::ContentTick render_end);

  /**
   * @brief Positions of the passes of a clip on its playback stream, in
   * native samples of the audio source.
   *
   * The first pass reads from @ref clip_start to @ref loop_end. Each later
   * pass reads from @ref loop_start to @ref loop_end.
   */
  struct NativeLoopLayout
  {
    units::sample_t clip_start{};
    units::sample_t loop_start{};
    units::sample_t loop_end{};
    /// Whether the stream repeats the loop region after the first pass.
    bool loop{};

    /// Length of the first pass, in stream samples.
    [[nodiscard]] units::sample_t first_pass_length () const
    {
      return loop_end - clip_start;
    }

    /// Length of the loop region, in stream samples (at least one sample).
    [[nodiscard]] units::sample_t loop_length () const
    {
      return max (units::sample_t{ units::samples (1) }, loop_end - loop_start);
    }

    /// Returns the source position played at @p stream_pos.
    [[nodiscard]] units::sample_t
    source_position_at (units::sample_t stream_pos) const
    {
      if (!loop)
        return clip_start + stream_pos;
      const auto first_pass = first_pass_length ();
      if (stream_pos < first_pass)
        return clip_start + stream_pos;
      return loop_start + ((stream_pos - first_pass) % loop_length ());
    }
  };

  /** A read range of a clip's playback stream and the layout it follows. */
  struct NativeLoopRead
  {
    utils::audio::AudioBuffer buffer;
    NativeLoopLayout          layout;
  };

  /**
   * @brief Common loop parameters extracted from a clip.
   */
  struct LoopParameters
  {
    dsp::ContentTick loop_start;
    dsp::ContentTick loop_end;
    dsp::ContentTick clip_start;
    dsp::ContentTick loop_length;
    dsp::ContentTick clip_length;

    LoopParameters (const Clip &clip);

    /// Length of the first pass, in unwound content ticks.
    [[nodiscard]] dsp::ContentTick first_pass_length () const
    {
      return loop_end - clip_start;
    }

    /// Length of the first pass and one loop pass, in unwound content
    /// ticks.
    [[nodiscard]] dsp::ContentTick passes_length () const
    {
      return first_pass_length () + loop_length;
    }
  };

  static void handle_midi_clip_range (
    const MidiClip            &clip,
    juce::MidiMessageSequence &events,
    const LoopSegment         &segment);

  static void handle_chord_clip_range (
    const ChordClip           &clip,
    juce::MidiMessageSequence &events,
    const LoopSegment         &segment);

  static void handle_automation_clip_range (
    const AutomationClip                 &clip,
    std::vector<RenderedAutomationPoint> &points,
    const LoopSegment                    &segment);

  /**
   * @brief Reads the looped stream of @p clip for an output sample range,
   * at the clip's native sample rate.
   *
   * @p out_start and @p out_end are output positions in native samples
   * relative to the clip start. Only the source frames that the range plays
   * are read, unless the clip has transform entries.
   *
   * @param bounds The loop bounds of @p clip, limited to the clip length.
   * @param force_loop Makes the stream repeat the loop region also for a
   * clip whose loop covers the whole clip.
   * @return The stream and its pass layout, or std::nullopt when the source
   * cannot be read.
   */
  static std::optional<NativeLoopRead> read_native_looped_buffer (
    const AudioClip      &clip,
    const LoopParameters &bounds,
    units::sample_t       out_start,
    units::sample_t       out_end,
    bool                  force_loop);

  /**
   * @brief Returns the Timeline render of @p clip for its current length
   * from the samples of @p rendered.
   *
   * When @p clip plays its source once, the samples of @p rendered before
   * @p keep_from are kept, up to the end of @p clip, and the playback
   * stream of @p clip is read again from the end of the kept samples on
   * and appended to them. Otherwise the clip is rendered again as by
   * render_audio().
   *
   * @param rendered An earlier Timeline render of @p clip.
   * @param keep_from The first position on the playback stream of @p clip,
   * in samples from the start of the clip, that is read again.
   * @pre @p keep_from is not negative.
   * @pre Each sample of @p rendered before @p keep_from equals the sample
   * at the same index of the Timeline render of @p clip.
   * @return The rendered clip, or the reason why it cannot be rendered.
   */
  [[nodiscard]] static std::expected<
    std::shared_ptr<const dsp::RenderedAudioClip>,
    ClipRenderError>
  render_audio_keeping_stream_start (
    const AudioClip              &clip,
    const dsp::RenderedAudioClip &rendered,
    units::sample_t               keep_from);

  /**
   * @brief Returns whether the Timeline render of @p clip is its audio
   * source itself, played once, for the loop @p bounds and the render
   * @p plan of the whole clip.
   */
  [[nodiscard]] static bool plays_the_source_once (
    const AudioClip       &clip,
    const LoopParameters  &bounds,
    const AudioRenderPlan &plan);

  /**
   * Applies gain to the entire audio buffer as a separate pass.
   */
  static void
  apply_gain_pass (const AudioClip &clip, juce::AudioSampleBuffer &buffer);
};

} // namespace zrythm::structure::arrangement
