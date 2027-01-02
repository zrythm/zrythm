// SPDX-FileCopyrightText: © 2025-2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include "dsp/file_audio_source.h"
#include "dsp/rendered_clip.h"
#include "dsp/tick_types.h"
#include "dsp/time_warp_map.h"
#include "dsp/timestretch_engine.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/audio_function.h"
#include "structure/arrangement/loop_segment_iterator.h"
#include "utils/audio.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <juce_audio_basics/juce_audio_basics.h>

namespace zrythm::structure::arrangement
{

/** Why a clip cannot be rendered. */
enum class ClipRenderError : std::uint8_t
{
  /** The clip is shorter than one tick, or its loop markers do not form a
   * loop region of positive length, or after the loop is lengthened the
   * clip start marker or the loop start is negative or the loop end lies
   * at or before the clip start marker. */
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
   * rendered, and the render stretches audio with the short analysis window.
   * A later pass repeats the loop pass at its rendered length. A
   * launched audio clip that follows the live tempo map switches from its
   * launch render to a stretched stream when the tempo map changes. */
  Launcher,
};

/**
 * @brief The outcome of finishing a prepared audio render: the rendered
 * clip, or the reason why it failed.
 */
using AudioRenderResult =
  std::expected<std::shared_ptr<const dsp::RenderedAudioClip>, utils::Utf8String>;

/**
 * @brief What decides the render of an audio clip, without any audio: the
 * layout of the render, the settings of the clip, and the plan of each of
 * its sources.
 *
 * plan_audio_render() returns it. Two clips with equal inputs have equal
 * renders.
 */
struct AudioRenderInputs
{
  /** The plan of one audio source of the clip. */
  struct Source
  {
    /** The id of the audio source. */
    dsp::FileAudioSource::Uuid source_id;
    /** The number of frames of the source. */
    units::sample_t frames{};
    /** Counts the writes of the frames of the source. */
    std::uint64_t content_version{};
    /** The position of the source in the content of the clip. */
    dsp::ContentTick position{};
    /** The length of the playback of the clip that the render reads, in
     * frames of the source, loop passes included. */
    units::sample_t native_length{};
    /** The map from the frames of the playback stream of the source to
     * the timeline. The stream and the map count from the clip start
     * marker of the clip. The map has no anchors when the source has no
     * BPM. */
    dsp::TimeWarpMap warp;
    /** Whether the source must be stretched through @ref warp. */
    bool needs_stretch{};

    [[nodiscard]] bool operator== (const Source &) const = default;
  };

  /** Whether the render holds the first pass and one loop pass of the
   * clip. It holds one pass over the whole clip otherwise. */
  bool looping{};
  /** The loop markers of the clip that the layout follows. */
  dsp::ContentTick clip_start;
  dsp::ContentTick loop_start;
  dsp::ContentTick loop_end;
  /** The playback position that the render reads up to: the length of the
   * clip, or the first pass and two loop passes plus one tick when the
   * render holds loop passes. */
  dsp::ContentTick render_end;
  /** The stretch algorithm of the clip. */
  dsp::StretchOptions::Algorithm algorithm{
    dsp::StretchOptions::Algorithm::Polyphonic
  };
  /** The window used to stretch the sources. */
  dsp::StretchOptions::Window window{ dsp::StretchOptions::Window::Standard };
  /** The sample rate of the render. */
  units::precise_sample_rate_t sample_rate;
  /** The gain of the clip. */
  float gain{};
  /** The transform entries of the clip, in their order. */
  std::vector<AudioFunction::Entry> transform_entries;
  /** The number of samples of the render. */
  units::sample_t length{};
  /** The length of the first pass, in samples. */
  units::sample_t intro_length{};
  /** The length of the loop pass, in samples. It is zero when the render
   * holds one pass. */
  units::sample_t loop_length{};
  /** The plan of each audio source of the clip, in the order of the
   * clip. */
  std::vector<Source> sources;

  [[nodiscard]] bool operator== (const AudioRenderInputs &) const = default;
};

/**
 * @brief An audio render between its two steps: the audio of the sources
 * is read and the stretch of each one is planned, and nothing is stretched
 * or mixed yet.
 *
 * prepare_audio_render() returns it from the thread that reads the clip.
 * finish_audio_render() stretches and mixes it without reading anything
 * else.
 */
struct PreparedAudioRender
{
  /** The audio of one source of the clip, ready to be stretched. */
  struct Source
  {
    /** The playback stream of the source from its first sample that holds
     * audio of the source to its last one. */
    utils::audio::AudioBuffer native;
    /** The position of the first sample of @ref native on the playback
     * stream of the clip, in native samples from the clip start marker. */
    units::sample_t stream_start{};
    /** The stretch map of @ref native: both of its axes count from the
     * first frame of @ref native, and its source length equals the
     * number of frames of @ref native. A source without BPM leaves the
     * map default-constructed, without anchors and with zero lengths. */
    dsp::TimeWarpMap warp;
    /** Whether @ref native must be stretched through @ref warp. */
    bool needs_stretch{};
    /** The position of the first sample of the stretched stream, in
     * samples from the clip start. */
    units::sample_t timeline_offset{};
  };

  /** The sources that hold audio in the render. A source is silent before
   * its position in the content of the clip and after its last frame. */
  std::vector<Source> sources;
  /** The stretch algorithm of the clip. */
  dsp::StretchOptions::Algorithm algorithm{
    dsp::StretchOptions::Algorithm::Polyphonic
  };
  /** The window used to stretch the sources. */
  dsp::StretchOptions::Window window{ dsp::StretchOptions::Window::Standard };
  /** The sample rate of the render. */
  units::precise_sample_rate_t sample_rate;
  /** The gain of the clip. */
  float gain{};
  /** The number of samples of the render. */
  units::sample_t length;
  /** The length of the first pass, in samples. */
  units::sample_t intro_length;
  /** The length of the loop pass, in samples. It is zero when the render
   * holds one pass. */
  units::sample_t loop_length;
};

/**
 * @brief Renders the playback data of clips and automation curves.
 */
class ClipRenderer final
{
public:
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
    /** Whether the stream repeats the loop region after the first pass. */
    bool loop{};

    /** Returns the length of the first pass, in stream samples. */
    [[nodiscard]] units::sample_t first_pass_length () const
    {
      return loop_end - clip_start;
    }

    /** Returns the length of the loop region, in stream samples. */
    [[nodiscard]] units::sample_t loop_length () const
    {
      return max (units::sample_t{ units::samples (1) }, loop_end - loop_start);
    }

    /** Returns the source position played at @p stream_pos. */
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

  /**
   * @brief Audio stream of a launched clip that follows the live tempo map.
   *
   * make_stretch_source() returns it. @ref samples holds the playback stream
   * from the clip start marker through the first pass and one loop pass, in
   * two channels, with the clip gain applied. Its first
   * @ref NativeLoopLayout::first_pass_length() frames are the first pass and
   * its next @ref NativeLoopLayout::loop_length() frames are one loop pass.
   * The loop pass repeats by wrapping from its end to its start.
   */
  struct StretchSource
  {
    utils::audio::AudioBuffer samples;
    NativeLoopLayout          layout;
    /** The tempo at which the playback stream advances, in quarter notes
     * per minute. */
    units::bpm_t bpm{};
    /** The map from playback stream frames to launch render frames. */
    dsp::TimeWarpMap render_warp;
  };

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
   * Every audio source of the clip is rendered. A source plays from its
   * position in the content of the clip to its last frame, at the speed
   * its BPM gives it through the content map of the clip, and follows the
   * loop layout of the clip. The stretched streams of the sources are
   * summed, and the markers of the clip cut the sum. The first source of
   * the clip sets the length of the render.
   *
   * This is plan_audio_render(), prepare_audio_render() and
   * finish_audio_render() in that order.
   *
   * @return The rendered clip, or the reason why it cannot be rendered.
   */
  [[nodiscard]] static std::
    expected<std::shared_ptr<const dsp::RenderedAudioClip>, ClipRenderError>
    render_audio (const AudioClip &clip, ClipRenderMode mode);

  /**
   * @brief Plans the render that render_audio() returns for @p clip in the
   * layout of @p mode, without reading the audio of the sources.
   *
   * @return The inputs of the render, or the reason why the clip cannot be
   * rendered.
   */
  [[nodiscard]] static std::expected<AudioRenderInputs, ClipRenderError>
  plan_audio_render (const AudioClip &clip, ClipRenderMode mode);

  /**
   * @brief Reads the audio sources of @p clip as @p inputs plans them, for
   * the render that render_audio() returns. Each source holds its audio
   * from the first sample that holds audio of it to the last one, and no
   * more frames than @p inputs names for it.
   *
   * @pre @p inputs holds one entry for each audio source of @p clip, in
   * the order of @p clip. Each entry names its source and the position
   * of the source in the content of @p clip. @p inputs holds the
   * transform entries of @p clip.
   * @return The prepared render, or the reason why the clip cannot be
   * rendered.
   */
  [[nodiscard]] static std::expected<PreparedAudioRender, ClipRenderError>
  prepare_audio_render (const AudioClip &clip, const AudioRenderInputs &inputs);

  /**
   * @brief Stretches and mixes the sources of @p prepared, and applies the
   * gain of @p prepared to them.
   *
   * This reads nothing but @p prepared, so it runs on any thread.
   *
   * @return The rendered clip.
   * @throws std::runtime_error when no stretch engine supports the
   * algorithm of @p prepared.
   * @throws std::invalid_argument when the stretch map of a source that
   * must be stretched is not valid for the engine.
   */
  [[nodiscard]] static std::shared_ptr<const dsp::RenderedAudioClip>
  finish_audio_render (PreparedAudioRender &&prepared);

  /**
   * @brief Returns the stream of @p clip that a real-time stretch player
   * follows the live tempo map with.
   *
   * The samples of the sources are summed, with the transform entries of
   * @p clip and the gain of @p prepared applied. Nothing is read: the stream
   * is built from @p inputs and @p prepared.
   *
   * @return std::nullopt when @p clip does not play a loop pass, when its
   * content warp is not in Project mode, when it has no audio source, when
   * its sources do not share one positive source BPM, when its stretch
   * algorithm is Repitch, or when its first pass has no frames or its stream
   * does not fit in one audio buffer.
   * @pre @p prepared was made from @p inputs for @p clip.
   */
  [[nodiscard]] static std::optional<StretchSource> make_stretch_source (
    const AudioClip           &clip,
    const AudioRenderInputs   &inputs,
    const PreparedAudioRender &prepared);

  /**
   * @brief Returns whether the Timeline render of @p clip is its audio
   * source itself, played once.
   *
   * This holds when @p clip has one audio source at the first position
   * of its content, its clip start marker at the first position of its
   * content, no transform entries, repeats no loop pass over its span,
   * and is not stretched. Each sample of the render is then the source
   * frame at the index of the sample, with the clip gain applied, and
   * samples past the end of the source are silent.
   *
   * @return false when @p clip has no audio source or more than one,
   * when its audio source or its clip start marker does not sit at the
   * first position of the content of the clip, or when its loop markers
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

    /**
     * @brief The AP pair that drives the curve starting at this point.
     *
     * For actual APs: origin_start == position, value_a == value. For boundary
     * interpolations: spans the full original AP-to-AP range.
     */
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
   * @brief Returns the loop bounds of @p clip with a loop region of at
   * least one tick.
   *
   * The end of the clip is the clip start marker plus the length of the
   * clip. A loop that starts before the end of the clip ends at most at
   * the end of the clip. A loop that starts at or beyond the end of the
   * clip keeps its end. A Timeline render plays the first pass of such a
   * clip over the span of the clip, and a Launcher render plays the first
   * pass up to the loop end and then the loop.
   *
   * The loop start moves down to lengthen a shorter loop. The loop end
   * moves up when the loop ends inside the first tick of the content.
   *
   * @return std::nullopt when the clip is shorter than one tick or when its
   * loop markers do not form a loop region of positive length, or after
   * the loop is lengthened the clip start marker or the loop start is
   * negative or the loop end lies at or before the clip start marker.
   */
  static std::optional<LoopParameters> get_loop_bounds (const Clip &clip);

  template <ClipObject ClipT>
  static std::
    expected<std::shared_ptr<const dsp::RenderedMidiClip>, ClipRenderError>
    render_midi_impl (const ClipT &clip, ClipRenderMode mode);

  /**
   * @brief Plan of an audio render up to a playback position of the clip:
   * the length of the playback up to it in native and in timeline samples,
   * and the map from one to the other.
   */
  struct AudioRenderPlan
  {
    /** Length of the rendered playback at the speed of the audio source. */
    units::sample_t native_length;
    /** Length of the rendered playback on the timeline. */
    units::sample_t timeline_length;
    /**
     * Whether the native audio must be stretched to reach the timeline length.
     */
    bool needs_stretch{};
    /**
     * @brief Map from native to timeline samples.
     *
     * Its source length equals @ref native_length and its output length equals
     * @ref timeline_length. The map is empty when the clip has no source BPM.
     */
    dsp::TimeWarpMap warp;
  };

  /**
   * @brief Plans the render of @p clip up to the playback position @p
   * render_end, at the speed of the first audio source of @p clip.
   */
  static AudioRenderPlan
  plan_source_render (const AudioClip &clip, dsp::ContentTick render_end);

  /**
   * @brief Plans the render of @p clip up to the playback position @p
   * render_end, at the speed of @p source.
   *
   * The source frames of @ref AudioRenderPlan::warp count from the clip
   * start marker of @p clip.
   */
  static AudioRenderPlan plan_source_render (
    const AudioClip            &clip,
    const dsp::FileAudioSource &source,
    dsp::ContentTick            render_end);

  /** A range of a clip's playback stream that holds audio. */
  struct NativeLoopRead
  {
    utils::audio::AudioBuffer buffer;
    /**
     * The position of the first sample of @ref buffer on the stream, in native
     * samples from the clip start marker of the clip.
     */
    units::sample_t stream_start{};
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

    LoopParameters () = default;
    LoopParameters (const Clip &clip);

    /** Length of the first pass, in playback ticks. */
    [[nodiscard]] dsp::ContentTick first_pass_length () const
    {
      return loop_end - clip_start;
    }

    /** Length of the first pass and one loop pass, in playback ticks. */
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
   * @brief Returns the positions of the passes of @p bounds on the playback
   * stream of a source at @p position of content that plays at @p bpm and
   * @p sample_rate.
   *
   * @param loop Whether the stream repeats the loop region.
   */
  static NativeLoopLayout make_native_layout (
    const LoopParameters        &bounds,
    dsp::ContentTick             position,
    units::bpm_t                 bpm,
    units::precise_sample_rate_t sample_rate,
    bool                         loop);

  /**
   * @brief Reads a range of the playback stream of @p source in @p clip, at
   * the speed of @p source.
   *
   * @p out_start and @p out_end are positions on the stream, in native
   * samples from the clip start marker of @p clip. Only the source
   * frames that the range plays are read, unless the clip has transform
   * entries. A clip with transform entries reads the whole content window
   * of @p source. The read uses the first @p readable_frames frames of
   * @p source at most.
   *
   * @param bounds The loop bounds of @p clip, as @ref get_loop_bounds
   * returns them: its clip start marker and its two loop markers.
   * @param force_loop Makes the stream repeat the loop region also for a
   * clip whose loop covers the whole clip.
   * @param readable_frames The number of frames of @p source that the
   * read uses at most.
   * @return The stream from its first sample that holds audio of @p source
   * to its last one, with the position of that first sample. The buffer is
   * empty when @p source holds no audio in the range. Returns std::nullopt
   * when @p source cannot be read.
   */
  static std::optional<NativeLoopRead> read_native_looped_buffer (
    const AudioClip         &clip,
    const AudioSourceObject &source,
    const LoopParameters    &bounds,
    units::sample_t          out_start,
    units::sample_t          out_end,
    bool                     force_loop,
    units::sample_t          readable_frames);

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
};

} // namespace zrythm::structure::arrangement
