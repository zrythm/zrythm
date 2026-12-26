// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <exception>
#include <expected>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <type_traits>
#include <utility>
#include <vector>

#include <fmt/std.h>

#include "dsp/chord_descriptor.h"
#include "dsp/curve.h"
#include "dsp/midi_event.h"
#include "dsp/rendered_clip.h"
#include "dsp/tempo_warp_map.h"
#include "dsp/tick_types.h"
#include "dsp/time_warp_map.h"
#include "dsp/timestretch_engine.h"
#include "structure/arrangement/audio_clip.h"
#include "structure/arrangement/automation_clip.h"
#include "structure/arrangement/chord_clip.h"
#include "structure/arrangement/clip_renderer.h"
#include "structure/arrangement/midi_clip.h"
#include "utils/float_ranges.h"
#include "utils/logger.h"
#include "utils/math_utils.h"
#include "utils/units.h"
#include "utils/views.h"

#include <au/math.hh>
#include <au/quantity.hh>

namespace zrythm::structure::arrangement
{

// Define to enable debug logging for clip serializer
static constexpr bool CLIP_SERIALIZER_DEBUG = false;

ClipRenderer::LoopParameters::LoopParameters (const Clip &clip)
{
  loop_start = clip.loopStartPosition ()->asTick ();
  loop_end = clip.loopEndPosition ()->asTick ();
  clip_start = clip.clipStartPosition ()->asTick ();
  loop_length = std::max (dsp::ContentTick{}, loop_end - loop_start);
  clip_length = clip.length ()->asTick ();
}

std::optional<ClipRenderer::LoopParameters>
ClipRenderer::get_loop_bounds (const Clip &clip)
{
  LoopParameters bounds (clip);
  // A loop lasts at least one tick and lies inside the clip, so the clip
  // must be at least one tick long.
  const dsp::ContentTick one_tick{ units::ticks (1.0) };
  if (bounds.clip_length < one_tick)
    return std::nullopt;

  bounds.loop_end = std::min (bounds.loop_end, bounds.clip_length);
  bounds.loop_start = std::min (bounds.loop_start, bounds.loop_end);
  // The loop is empty or starts at the end of the clip.
  if (bounds.loop_end <= bounds.loop_start)
    return std::nullopt;
  // A loop shorter than a tick is lengthened to a tick. Its start moves
  // down first, and its end moves up when the loop ends inside the first
  // tick of the clip.
  if (bounds.loop_end - bounds.loop_start < one_tick)
    {
      bounds.loop_start =
        std::max (bounds.loop_end - one_tick, dsp::ContentTick{});
      bounds.loop_end = std::max (bounds.loop_end, bounds.loop_start + one_tick);
    }
  bounds.loop_length = bounds.loop_end - bounds.loop_start;

  if (
    bounds.clip_start < dsp::ContentTick{}
    || bounds.loop_start < dsp::ContentTick{}
    || bounds.loop_end <= bounds.clip_start)
    return std::nullopt;

  return bounds;
}

// Maps a source-content position to a timeline delta (relative to the clip
// start) within a loop segment. Shared by the MIDI, chord, and automation
// clip range handlers so the loop-projection formula lives in one place.
static dsp::TimelineTick
segment_content_to_timeline_delta (
  const dsp::ContentTimeWarp &warp,
  dsp::TimelineTick           clip_start_tl,
  const LoopSegment          &segment,
  dsp::ContentTick            ct)
{
  return warp.contentToTimeline (segment.abs_start + (ct - segment.virt_start))
         - clip_start_tl;
}

void
ClipRenderer::handle_midi_clip_range (
  const MidiClip            &clip,
  juce::MidiMessageSequence &events,
  const LoopSegment         &segment)
{
  const auto * warp = clip.contentWarp ();
  const auto   clip_start_tl = warp->contentToTimeline (dsp::ContentTick{});

  auto to_timeline = [&] (dsp::ContentTick ct) -> dsp::TimelineTick {
    return segment_content_to_timeline_delta (*warp, clip_start_tl, segment, ct);
  };

  const auto segment_start = to_timeline (segment.virt_start);
  const auto segment_end = to_timeline (segment.virt_end);

  // Add notes for this loop segment
  for (
    const auto * note :
    clip.ArrangerObjectOwner<MidiNote>::get_children_view ()
      | std::views::filter ([] (const auto * n) {
          // Only check unmuted notes
          return !n->mute ()->muted ();
        }))
    {
      const auto note_v_start = note->position ()->asTick ();
      const auto note_v_end = note_v_start + note->length ()->asTick ();

      // Only include notes that fall within the loop range
      if (note_v_start >= segment.virt_end || note_v_end <= segment.virt_start)
        continue;

      const auto note_start =
        std::max (segment_start, to_timeline (note_v_start));
      const auto note_end = std::min (segment_end, to_timeline (note_v_end));

      const auto ch = note->midiChannel () + 1;
      events.addEvent (
        juce::MidiMessage::noteOn (
          ch, note->pitch (), static_cast<std::uint8_t> (note->velocity ())),
        note_start.asDouble ());
      events.addEvent (
        juce::MidiMessage::noteOff (
          ch, note->pitch (), static_cast<std::uint8_t> (note->velocity ())),
        note_end.asDouble ());
    }

  for (
    const auto * ev :
    clip.ArrangerObjectOwner<MidiControlEvent>::get_children_view ()
      | std::views::filter ([&] (const auto * e) {
          const auto start = e->position ()->asTick ();
          return start >= segment.virt_start && start < segment.virt_end;
        }))
    {
      const auto ev_start = to_timeline (ev->position ()->asTick ());

      const auto ch = ev->midiChannel () + 1;
      switch (ev->controlEventType ())
        {
        case MidiControlEvent::EventType::ControlChange:
          events.addEvent (
            juce::MidiMessage::controllerEvent (
              ch, ev->midiController (),
              static_cast<std::uint8_t> (ev->midiValue ())),
            ev_start.asDouble ());
          break;
        case MidiControlEvent::EventType::PitchBend:
          events.addEvent (
            juce::MidiMessage::pitchWheel (
              ch, static_cast<int> (ev->midiValue ())),
            ev_start.asDouble ());
          break;
        case MidiControlEvent::EventType::ChannelPressure:
          events.addEvent (
            juce::MidiMessage::channelPressureChange (
              ch, static_cast<std::uint8_t> (ev->midiValue ())),
            ev_start.asDouble ());
          break;
        case MidiControlEvent::EventType::PolyKeyPressure:
          events.addEvent (
            juce::MidiMessage::aftertouchChange (
              ch, ev->midiController (),
              static_cast<std::uint8_t> (ev->midiValue ())),
            ev_start.asDouble ());
          break;
        case MidiControlEvent::EventType::ProgramChange:
          events.addEvent (
            juce::MidiMessage::programChange (
              ch, static_cast<std::uint8_t> (ev->midiValue ())),
            ev_start.asDouble ());
          break;
        }
    }
}

void
ClipRenderer::handle_chord_clip_range (
  const ChordClip           &clip,
  juce::MidiMessageSequence &events,
  const LoopSegment         &segment)
{
  const auto * warp = clip.contentWarp ();
  const auto   clip_start_tl = warp->contentToTimeline (dsp::ContentTick{});

  auto to_timeline = [&] (dsp::ContentTick ct) -> dsp::TimelineTick {
    return segment_content_to_timeline_delta (*warp, clip_start_tl, segment, ct);
  };

  const auto segment_end = to_timeline (segment.virt_end);

  // Gather the unmuted chord objects that fall within this loop segment,
  // together with their absolute start position. A ChordObject has no
  // duration of its own, so each chord is held until the next chord begins
  // (or until the segment end for the last chord, so that it re-triggers
  // cleanly on loop wrap-around).
  struct ChordInSegment
  {
    const ChordObject * chord;
    dsp::TimelineTick   segment_start;
  };
  std::vector<ChordInSegment> active_chords;
  // Add chord objects for this loop segment
  for (
    const auto * chord_object :
    clip.get_children_view () | std::views::filter ([] (const auto * co) {
      // Only check unmuted chord objects
      return !co->mute ()->muted ();
    }))
    {
      const auto chord_v_start = chord_object->position ()->asTick ();

      // Only include objects that fall within the loop range
      if (
        chord_v_start >= segment.virt_end || chord_v_start < segment.virt_start)
        continue;

      active_chords.push_back ({ chord_object, to_timeline (chord_v_start) });
    }

  std::ranges::sort (active_chords, {}, &ChordInSegment::segment_start);

  for (size_t i = 0; i < active_chords.size (); ++i)
    {
      // The chord stops when the next chord begins, or at the segment end for
      // the last chord in this segment.
      const auto note_off_absolute =
        (i + 1 < active_chords.size ())
          ? active_chords[i + 1].segment_start
          : segment_end;

      // Get the chord descriptor from the chord object
      const auto pitches =
        active_chords[i].chord->chordDescriptor ()->getMidiPitches ();

      // Add note on events for all notes in the chord
      for (auto note : pitches)
        {
          events.addEvent (
            juce::MidiMessage::noteOn (1, note, MidiNote::DEFAULT_VELOCITY),
            active_chords[i].segment_start.asDouble ());
          events.addEvent (
            juce::MidiMessage::noteOff (1, note, MidiNote::DEFAULT_VELOCITY),
            note_off_absolute.asDouble ());
        }
    }
}

namespace
{

/** Converts a sequence to tick events relative to @p offset. */
std::vector<dsp::TickBasedMidiEvent>
to_tick_events (
  const juce::MidiMessageSequence &seq,
  units::precise_tick_t            offset)
{
  return seq | std::views::transform ([offset] (const auto * holder) {
           const auto &message = holder->message;
           return dsp::midi_event::make_raw (
             std::span<const midi_byte_t>{
               message.getRawData (),
               static_cast<size_t> (message.getRawDataSize ()) },
             units::ticks (message.getTimeStamp ()) - offset);
         })
         | std::ranges::to<std::vector> ();
}

/** Returns whether @p warp maps content ticks to timeline ticks by one
 * factor over [0, @p length]. */
bool
is_affine_tick_warp (const dsp::ContentTimeWarp &warp, dsp::ContentTick length)
{
  if (length <= dsp::ContentTick{})
    return true;
  const auto clip_start_tl = warp.contentToTimeline (dsp::ContentTick{});
  const auto span =
    (warp.contentToTimeline (length) - clip_start_tl).asDouble ();
  // Timeline ticks per content tick.
  const auto scale = span / length.asDouble ();
  // Warp points are rounded to whole ticks.
  constexpr auto tolerance = 1e-3;
  return std::ranges::all_of (
    warp.warpPoints (), [scale] (const dsp::ContentTimeWarp::WarpPoint &point) {
      const auto expected = scale * point.content_ticks.asDouble ();
      return std::abs (point.timeline_delta_ticks.asDouble () - expected)
             <= tolerance;
    });
}

} // namespace

template <ClipObject ClipT>
std::expected<std::shared_ptr<const dsp::RenderedMidiClip>, ClipRenderError>
ClipRenderer::render_midi_impl (const ClipT &clip, ClipRenderMode mode)
{
  const auto bounds = get_loop_bounds (clip);
  if (!bounds.has_value ())
    return std::unexpected (ClipRenderError::InvalidLoopMarkers);

  const auto * warp = clip.contentWarp ();
  const auto   clip_start_tl = warp->contentToTimeline (dsp::ContentTick{});
  const auto   first_pass_length = bounds->first_pass_length ();
  const auto   span_length =
    warp->contentToTimeline (bounds->clip_length) - clip_start_tl;

  const auto add_segment =
    [&clip] (juce::MidiMessageSequence &seq, const LoopSegment &segment) {
      if constexpr (std::is_same_v<ClipT, MidiClip>)
        handle_midi_clip_range (clip, seq, segment);
      else
        handle_chord_clip_range (clip, seq, segment);
    };

  // The timeline places every pass of the clip where the tempo map puts
  // it. One pass covers the whole span when the span holds no loop pass or
  // when the passes do not all have the same timeline length.
  if (
    mode == ClipRenderMode::Timeline
    && (first_pass_length >= bounds->clip_length
        || !is_affine_tick_warp (*warp, bounds->clip_length)))
    {
      juce::MidiMessageSequence seq;
      for_each_loop_segment (
        bounds->clip_start, bounds->loop_start, bounds->loop_end,
        bounds->clip_length,
        [&] (const LoopSegment &segment) { add_segment (seq, segment); });
      auto       events = to_tick_events (seq, units::precise_tick_t{});
      const auto span_ticks = span_length.asQuantity ();
      std::erase_if (events, [span_ticks] (const dsp::TickBasedMidiEvent &event) {
        return event.time_ >= span_ticks;
      });
      dsp::midi_event::sort_with_note_off_priority (events);
      return std::make_shared<const dsp::RenderedMidiClip> (dsp::RenderedMidiClip{
        .intro_events = std::move (events),
        .loop_events = {},
        .intro_length = span_length,
        .loop_length = dsp::TimelineTick{},
      });
    }

  // The first pass and one loop pass.
  const auto intro_length =
    warp->contentToTimeline (first_pass_length) - clip_start_tl;
  const auto loop_length =
    warp->contentToTimeline (bounds->passes_length ())
    - warp->contentToTimeline (first_pass_length);

  juce::MidiMessageSequence first_pass_seq;
  add_segment (
    first_pass_seq,
    LoopSegment{
      .virt_start = bounds->clip_start,
      .virt_end = bounds->loop_end,
      .abs_start = dsp::ContentTick{},
      .abs_end = first_pass_length });

  juce::MidiMessageSequence loop_pass_seq;
  add_segment (
    loop_pass_seq,
    LoopSegment{
      .virt_start = bounds->loop_start,
      .virt_end = bounds->loop_end,
      .abs_start = first_pass_length,
      .abs_end = bounds->passes_length () });

  // The events at the end of a pass are the note-offs of the notes held to
  // that end. They belong to the start of the next pass.
  std::vector<dsp::TickBasedMidiEvent> intro_events;
  std::vector<dsp::TickBasedMidiEvent> loop_events;
  const auto first_pass_end = intro_length.asQuantity ();
  for (auto &event : to_tick_events (first_pass_seq, units::precise_tick_t{}))
    {
      if (event.time_ < first_pass_end)
        {
          intro_events.push_back (event);
        }
      else
        {
          event.time_ = units::precise_tick_t{};
          loop_events.push_back (event);
        }
    }
  const auto loop_pass_end = loop_length.asQuantity ();
  for (auto &event : to_tick_events (loop_pass_seq, intro_length.asQuantity ()))
    {
      if (event.time_ >= loop_pass_end)
        event.time_ = units::precise_tick_t{};
      loop_events.push_back (event);
    }

  dsp::midi_event::sort_with_note_off_priority (intro_events);
  dsp::midi_event::sort_with_note_off_priority (loop_events);
  return std::make_shared<const dsp::RenderedMidiClip> (dsp::RenderedMidiClip{
    .intro_events = std::move (intro_events),
    .loop_events = std::move (loop_events),
    .intro_length = intro_length,
    .loop_length = loop_length,
  });
}

std::expected<std::shared_ptr<const dsp::RenderedMidiClip>, ClipRenderError>
ClipRenderer::render_midi (const MidiClip &clip, ClipRenderMode mode)
{
  return render_midi_impl (clip, mode);
}

std::expected<std::shared_ptr<const dsp::RenderedMidiClip>, ClipRenderError>
ClipRenderer::render_midi (const ChordClip &clip, ClipRenderMode mode)
{
  return render_midi_impl (clip, mode);
}

namespace
{

/// Result of evaluating the automation curve at a virtual tick position.
struct EvalResult
{
  float                   value;
  const AutomationPoint * driving_ap; // nullptr if before first AP
  const AutomationPoint * next_ap;    // nullptr if at/after last AP
};

/// Evaluates the automation value at a virtual (content) tick position and
/// returns the value, the AutomationPoint whose curve drives the segment, and
/// the next AP that defines the end of the curve domain.
EvalResult
eval_at_virt_tick (const auto &sorted_points, dsp::ContentTick virt_tick)
{
  if (sorted_points.empty ())
    return { 0.0f, nullptr, nullptr };

  const auto tick_of = [] (const AutomationPoint * ap) {
    return ap->position ()->asTick ();
  };

  const auto first_tick = tick_of (sorted_points.front ());
  const auto last_tick = tick_of (sorted_points.back ());

  // Before the first automation point: no automation applies.
  if (virt_tick < first_tick)
    return { sorted_points.front ()->value (), nullptr, nullptr };

  // At or after the last AP: hold last value, no next AP.
  if (virt_tick >= last_tick)
    return { sorted_points.back ()->value (), sorted_points.back (), nullptr };

  // lower_bound: first AP whose tick >= virt_tick.
  // Guaranteed valid (not begin, not end) because we excluded < first and >=
  // last.
  auto it = std::ranges::lower_bound (sorted_points, virt_tick, {}, tick_of);

  const auto * next_ap = *it;
  const auto   next_tick = tick_of (next_ap);

  // Exact match on an AP — return it directly so the boundary point carries
  // the same curve params as the AP (avoids sort-order ambiguity).
  if (next_tick == virt_tick)
    {
      auto         after_it = it;
      const auto * after =
        (++after_it != sorted_points.end ()) ? *after_it : nullptr;
      return { next_ap->value (), next_ap, after };
    }

  // Interpolation between prev_ap and next_ap.
  const auto * prev_ap = *std::ranges::prev (it);
  const auto   prev_tick = tick_of (prev_ap);
  if (next_tick <= prev_tick)
    return { prev_ap->value (), prev_ap, next_ap };

  const double tick_span = (next_tick - prev_tick).asDouble ();
  const double t =
    std::clamp ((virt_tick - prev_tick).asDouble () / tick_span, 0.0, 1.0);

  const auto val = dsp::evaluate_curve (
    prev_ap->value (), next_ap->value (), prev_ap->curveOpts ()->algorithm (),
    static_cast<float> (prev_ap->curveOpts ()->curviness ()), t);
  return { val, prev_ap, next_ap };
}

} // anonymous namespace

void
ClipRenderer::handle_automation_clip_range (
  const AutomationClip                 &clip,
  std::vector<RenderedAutomationPoint> &points,
  const LoopSegment                    &segment)
{
  const auto * warp = clip.contentWarp ();
  const auto   clip_start_tl = warp->contentToTimeline (dsp::ContentTick{});

  auto to_timeline = [&] (dsp::ContentTick ct) -> dsp::TimelineTick {
    return segment_content_to_timeline_delta (*warp, clip_start_tl, segment, ct);
  };

  // Helper: build a RenderedAutomationPoint from AP + curve-domain info.
  auto make_point =
    [&] (
      const AutomationPoint * ap, const AutomationPoint * next_ap,
      dsp::TimelineTick position, float value) {
      const auto origin_start = to_timeline (ap->position ()->asTick ());
      return RenderedAutomationPoint{
        position,
        value,
        ap->curveOpts ()->algorithm (),
        static_cast<float> (ap->curveOpts ()->curviness ()),
        origin_start,
        next_ap != nullptr
          ? to_timeline (next_ap->position ()->asTick ())
          : origin_start,
        ap->value (),
        next_ap != nullptr ? next_ap->value () : ap->value (),
      };
    };

  const auto sorted_aps = clip.get_sorted_children_view ();
  const auto vs = segment.virt_start;
  const auto ve = segment.virt_end;

  // Boundary point at segment start — skip when an AP already sits at vs
  // (the AP loop below will emit it with identical params).
  {
    auto [val, driving_ap, next_ap] = eval_at_virt_tick (sorted_aps, vs);
    if (driving_ap != nullptr && driving_ap->position ()->asTick () != vs)
      points.push_back (make_point (driving_ap, next_ap, to_timeline (vs), val));
  }

  // Automation points within this loop segment.
  for (auto ap_it = sorted_aps.begin (); ap_it != sorted_aps.end (); ++ap_it)
    {
      const auto * ap = *ap_it;
      const auto   ap_virt = ap->position ()->asTick ();
      if (ap_virt < vs || ap_virt > ve)
        continue;

      auto         next_it = ap_it;
      const auto * next_ap =
        (++next_it != sorted_aps.end ()) ? *next_it : nullptr;

      points.push_back (
        make_point (ap, next_ap, to_timeline (ap_virt), ap->value ()));
    }

  // Boundary point at segment end — gives the RT reader a curve endpoint
  // when the next AP lies beyond the segment boundary.
  {
    auto [val, driving_ap, next_ap] = eval_at_virt_tick (sorted_aps, ve);
    if (
      driving_ap != nullptr && next_ap != nullptr
      && driving_ap->position ()->asTick () != ve)
      points.push_back (make_point (driving_ap, next_ap, to_timeline (ve), val));
  }
}

void
ClipRenderer::serialize_to_points (
  const AutomationClip                 &clip,
  std::vector<RenderedAutomationPoint> &points)
{
  for_each_loop_segment (
    clip.clipStartPosition ()->asTick (), clip.loopStartPosition ()->asTick (),
    clip.loopEndPosition ()->asTick (), clip.length ()->asTick (),
    [&] (const LoopSegment &segment) {
      handle_automation_clip_range (clip, points, segment);
    });
  std::ranges::sort (points, {}, &RenderedAutomationPoint::position);
}

/**
 * Reads a range of a clip's playback stream at the speed of the audio
 * source.
 *
 * A clip with transform entries reads its whole content window. Otherwise
 * only the source frames that the range plays are read.
 */
std::optional<ClipRenderer::NativeLoopRead>
ClipRenderer::read_native_looped_buffer (
  const AudioClip      &clip,
  const LoopParameters &bounds,
  units::sample_t       out_start,
  units::sample_t       out_end,
  bool                  force_loop)
{
  auto      &fs = clip.get_children_view ().front ()->file_audio_source ();
  const int  channels = fs.get_num_channels ();
  const auto total_frames = fs.get_num_frames ();

  // Transform entries are already folded into the content window (in
  // source sample space, before loop expansion), so ranged entries
  // repeat in every loop iteration.
  const bool                has_entries = !clip.transform_entries ().empty ();
  utils::audio::AudioBuffer entry_window;
  // The first source frame that holds no audio.
  units::sample_t readable_end = total_frames;
  if (has_entries)
    {
      auto content_window = AudioFunction::audio_clip_content_window (clip);
      if (!content_window.has_value ())
        {
          z_warning (
            "Cannot read the audio source of clip {}: {}", clip.get_uuid (),
            content_window.error ());
          return std::nullopt;
        }
      entry_window = std::move (*content_window);
      readable_end = units::samples (entry_window.getNumSamples ());
    }

  const auto source_bpm = fs.source_bpm ();
  const auto sr = clip.get_tempo_map ().get_sample_rate ();
  const auto effective_bpm =
    source_bpm > units::bpm (0.0)
      ? source_bpm
      : clip.get_tempo_map ().tempo_at_tick (
          units::ticks (static_cast<int64_t> (clip.position ()->ticks ())));

  // Convert a clip-internal position (in musical ticks) to a native sample
  // offset, using the clip's source BPM (or project tempo fallback).
  const auto native_offset = [&] (dsp::ContentTick ticks) -> units::sample_t {
    return au::round_as<int64_t> (
      units::samples, (ticks.asQuantity () / effective_bpm * sr));
  };

  const units::sample_t no_samples{ units::samples (0) };
  const units::sample_t one_sample{ units::samples (1) };
  NativeLoopLayout      layout;
  // The pass lengths follow the content positions of the clip. A source that
  // ends before a pass ends is silent for the rest of the pass.
  layout.clip_start = max (native_offset (bounds.clip_start), no_samples);
  layout.loop_start = max (native_offset (bounds.loop_start), no_samples);
  layout.loop_end =
    max (native_offset (bounds.loop_end), layout.loop_start + one_sample);
  layout.loop = force_loop || clip.looped ();

  const auto out0 = max (units::samples (0), out_start);
  const auto out1 = max (out0, out_end);
  const auto out_len = out1 - out0;

  // The parts of the range that hold audio: where each part starts on the
  // stream, the source position it reads, and its length.
  struct StreamPart
  {
    units::sample_t stream;
    units::sample_t source;
    units::sample_t length;
  };
  std::vector<StreamPart> parts;

  const auto &loop_start_s = layout.loop_start;
  const auto &loop_end_s = layout.loop_end;
  const bool  do_loop = layout.loop;

  auto read_pos = layout.source_position_at (out0);
  auto write_pos = units::samples (0);
  while (write_pos < out_len)
    {
      if (do_loop && read_pos >= loop_end_s)
        read_pos = loop_start_s;
      const auto this_end = min (loop_end_s, read_pos + (out_len - write_pos));
      const auto this_len = this_end - read_pos;
      if (this_len <= units::samples (0))
        break;
      const auto copy_len =
        max (no_samples, min (this_end, readable_end) - read_pos);
      if (copy_len > no_samples)
        {
          parts.push_back (
            { .stream = write_pos, .source = read_pos, .length = copy_len });
        }
      write_pos += this_len;
      read_pos += this_len;
      if (read_pos >= loop_end_s)
        {
          if (do_loop)
            read_pos = loop_start_s; // wrap to loop start
          else
            break; // un-looped clip: stop, remainder stays silent
        }
    }

  // The source frame at index 0 of the window.
  units::sample_t           window_start{ units::samples (0) };
  utils::audio::AudioBuffer raw_window;
  if (!has_entries && !parts.empty ())
    {
      window_start = parts.front ().source;
      auto window_end = window_start;
      for (const auto &part : parts)
        {
          window_start = min (window_start, part.source);
          window_end = max (window_end, part.source + part.length);
        }
      const auto window_length = window_end - window_start;
      if (
        window_length > units::samples ((std::numeric_limits<int32_t>::max) ()))
        {
          z_warning (
            "Cannot read the audio source of clip {}: the part of it that "
            "the clip plays is too long",
            clip.get_uuid ());
          return std::nullopt;
        }
      raw_window.setSize (channels, window_length.in<int> (units::samples));
      try
        {
          if (!fs.read_span (window_start, window_length, raw_window))
            {
              z_warning (
                "Cannot read the audio source of clip {}", clip.get_uuid ());
              return std::nullopt;
            }
        }
      catch (const std::exception &error)
        {
          z_warning (
            "Cannot read the audio source of clip {}: {}", clip.get_uuid (),
            error.what ());
          return std::nullopt;
        }
    }
  const auto &read_buffer = has_entries ? entry_window : raw_window;

  utils::audio::AudioBuffer b1 (channels, out_len.in<int> (units::samples));
  b1.clear ();
  for (const auto &part : parts)
    {
      for (const auto c : std::views::iota (0, channels))
        b1.copyFrom (
          c, part.stream.in<int> (units::samples), read_buffer, c,
          (part.source - window_start).in<int> (units::samples),
          part.length.in<int> (units::samples));
    }
  return NativeLoopRead{ .buffer = std::move (b1), .layout = layout };
}

namespace
{

/**
 * Returns the output position of a source position of a warp map, by linear
 * interpolation between its anchors.
 */
units::sample_t
output_frame_at (const dsp::TimeWarpMap &warp, units::sample_t source_frame)
{
  const auto &anchors = warp.anchors;
  if (anchors.empty ())
    return source_frame;
  if (source_frame <= anchors.front ().source_frame)
    return anchors.front ().output_frame;
  const auto upper = std::ranges::upper_bound (
    anchors, source_frame, {}, &dsp::WarpAnchor::source_frame);
  if (upper == anchors.end ())
    return anchors.back ().output_frame;
  const auto &lower = *std::ranges::prev (upper);
  const auto  source_span = static_cast<units::precise_sample_t> (
    upper->source_frame - lower.source_frame);
  const auto output_span = static_cast<units::precise_sample_t> (
    upper->output_frame - lower.output_frame);
  // The fraction of the source span that lies before @p source_frame.
  const auto fraction =
    source_span > units::samples (0.0)
      ? au::as_raw_number (
          static_cast<units::precise_sample_t> (source_frame - lower.source_frame)
          / source_span)
      : 0.0;
  return au::round_as<int64_t> (
    units::samples,
    static_cast<units::precise_sample_t> (lower.output_frame)
      + output_span * fraction);
}

/** Returns whether @p warp scales source to output samples by one factor. */
bool
is_uniform_scale (const dsp::TimeWarpMap &warp) noexcept
{
  if (warp.anchors.size () < 2 || warp.source_length <= units::samples (0))
    return true;
  // Output samples per source sample.
  const auto ratio = au::as_raw_number (
    static_cast<units::precise_sample_t> (warp.output_length)
    / static_cast<units::precise_sample_t> (warp.source_length));
  // Anchors are rounded to whole samples.
  const units::precise_sample_t tolerance{ units::samples (2.0) };
  return std::ranges::all_of (
    warp.anchors, [ratio, tolerance] (const dsp::WarpAnchor &anchor) {
      return abs (
               static_cast<units::precise_sample_t> (anchor.output_frame)
               - static_cast<units::precise_sample_t> (anchor.source_frame) * ratio)
             <= tolerance;
    });
}

/** Stretches @p native according to @p plan, or returns it unchanged. */
template <typename PlanT>
utils::audio::AudioBuffer
stretch_native_audio (
  const AudioClip          &clip,
  utils::audio::AudioBuffer native,
  const PlanT              &plan)
{
  if (!plan.needs_stretch)
    return native;
  dsp::StretchOptions stretch_opts;
  stretch_opts.algorithm = clip.effectiveStretchAlgorithm ();
  auto engine = dsp::create_default_timestretch_engine (
    stretch_opts,
    au::round_as<int> (
      units::sample_rate, clip.get_tempo_map ().get_sample_rate ()));
  return engine->stretch (native, plan.warp, stretch_opts);
}

/**
 * @brief Returns the start of @p content as a rendered clip with the pass
 * lengths, in two channels.
 *
 * The clip holds as many samples as the two passes are long.
 */
std::shared_ptr<const dsp::RenderedAudioClip>
make_rendered_clip (
  utils::audio::AudioBuffer content,
  units::sample_t           intro_length,
  units::sample_t           loop_length)
{
  const auto frames = std::max (
    int64_t{ 0 }, (intro_length + loop_length).in<int64_t> (units::samples));
  juce::AudioSampleBuffer samples;
  samples.setSize (2, static_cast<int> (frames));
  samples.clear ();
  const int channels =
    std::min (samples.getNumChannels (), content.getNumChannels ());
  const int count =
    std::min (samples.getNumSamples (), content.getNumSamples ());
  for (const auto channel : std::views::iota (0, channels))
    samples.copyFrom (channel, 0, content, channel, 0, count);

  return std::make_shared<const dsp::RenderedAudioClip> (dsp::RenderedAudioClip{
    .samples = std::move (samples),
    .intro_length = intro_length,
    .loop_length = loop_length,
  });
}

} // anonymous namespace

/**
 * Plans the audio render of a clip up to @p render_end of unwound content.
 */
ClipRenderer::AudioRenderPlan
ClipRenderer::plan_audio_render (
  const AudioClip &clip,
  dsp::ContentTick render_end)
{
  const auto &tempo_map = clip.get_tempo_map ();
  const auto  clip_start_tick = clip.position ()->asTick ();
  auto       &fs = clip.get_children_view ().front ()->file_audio_source ();
  const auto  source_bpm = fs.source_bpm ();
  const auto  effective_bpm =
    source_bpm > units::bpm (0.0)
      ? source_bpm
      : tempo_map.tempo_at_tick (
          units::ticks (static_cast<int64_t> (clip.position ()->ticks ())));

  // Length of the rendered content at the speed of the audio source.
  const auto native_length = max (
    units::sample_t{ units::samples (0) },
    au::round_as<int64_t> (
      units::samples,
      render_end.asQuantity () / effective_bpm * tempo_map.get_sample_rate ()));

  AudioRenderPlan plan;
  plan.native_length = native_length;
  // Without a warp, the content has the same length on the timeline.
  plan.timeline_length = native_length;

  // Compute the sample-space warp map from ContentTimeWarp's canonical warp
  // points. This unified path handles both musical-mode cases: identity warp
  // (musical ON → stretch to project tempo) and tempo-derived warp (musical
  // OFF → native speed). The stretch decision is based on sample-space anchors.
  if (source_bpm > units::bpm (0.0) && plan.native_length > units::samples (0))
    {
      const auto * content_warp = clip.contentWarp ();
      std::vector<dsp::ContentTimeWarp::WarpPoint> warp_points;
      if (render_end == clip.length ()->asTick ())
        {
          const auto points = content_warp->warpPoints ();
          warp_points.assign (points.begin (), points.end ());
        }
      else
        {
          warp_points = content_warp->warp_points_up_to (render_end);
        }
      plan.warp = dsp::to_time_warp_map (
        warp_points, tempo_map, clip_start_tick, source_bpm, plan.native_length);
      plan.needs_stretch = !dsp::is_sample_space_identity (plan.warp.anchors);
      plan.timeline_length = plan.warp.output_length;
    }

  return plan;
}

std::expected<std::shared_ptr<const dsp::RenderedAudioClip>, ClipRenderError>
ClipRenderer::render_audio (const AudioClip &clip, ClipRenderMode mode)
{
  if (clip.get_children_view ().empty ())
    return std::unexpected (ClipRenderError::SourceUnreadable);

  const auto bounds = get_loop_bounds (clip);
  if (!bounds.has_value ())
    return std::unexpected (ClipRenderError::InvalidLoopMarkers);

  if (mode == ClipRenderMode::Launcher)
    return render_audio_looping (clip, *bounds);

  // The timeline places every pass of the clip where the tempo map puts
  // it. One pass covers the whole span when the span holds no loop pass or
  // when the tempo stretches the passes of the span differently.
  const bool loop_pass_in_span =
    bounds->first_pass_length () < bounds->clip_length;
  if (
    loop_pass_in_span
    && is_uniform_scale (plan_audio_render (clip, bounds->clip_length).warp))
    return render_audio_looping (clip, *bounds);
  return render_audio_unrolled (clip, *bounds);
}

bool
ClipRenderer::plays_the_source_once (const AudioClip &clip)
{
  if (clip.get_children_view ().empty ())
    return false;

  const auto bounds = get_loop_bounds (clip);
  if (!bounds.has_value ())
    return false;

  const auto plan = plan_audio_render (clip, clip.length ()->asTick ());
  return plays_the_source_once (clip, *bounds, plan);
}

bool
ClipRenderer::plays_the_source_once (
  const AudioClip       &clip,
  const LoopParameters  &bounds,
  const AudioRenderPlan &plan)
{
  // Transform entries change the samples of the clip, and the stretch
  // changes which source frame a position of the clip plays. The loop end
  // of the bounds lies at most at the end of the clip, so a first pass that
  // covers the clip puts the clip start at the first frame of the source.
  return clip.transform_entries ().empty ()
         && bounds.first_pass_length () >= bounds.clip_length
         && !plan.needs_stretch;
}

std::expected<std::shared_ptr<const dsp::RenderedAudioClip>, ClipRenderError>
ClipRenderer::extend_audio_render (
  const AudioClip              &clip,
  const dsp::RenderedAudioClip &rendered)
{
  return render_audio_keeping_stream_start (
    clip, rendered, units::samples (rendered.samples.getNumSamples ()));
}

std::expected<std::shared_ptr<const dsp::RenderedAudioClip>, ClipRenderError>
ClipRenderer::render_audio_from_source_frame (
  const AudioClip              &clip,
  const dsp::RenderedAudioClip &rendered,
  units::sample_t               first_new_frame)
{
  return render_audio_keeping_stream_start (clip, rendered, first_new_frame);
}

std::expected<std::shared_ptr<const dsp::RenderedAudioClip>, ClipRenderError>
ClipRenderer::render_audio_keeping_stream_start (
  const AudioClip              &clip,
  const dsp::RenderedAudioClip &rendered,
  units::sample_t               keep_from)
{
  assert (keep_from >= units::samples (0));
  if (clip.get_children_view ().empty ())
    return std::unexpected (ClipRenderError::SourceUnreadable);

  const auto bounds = get_loop_bounds (clip);
  if (!bounds.has_value ())
    return std::unexpected (ClipRenderError::InvalidLoopMarkers);

  const auto plan = plan_audio_render (clip, clip.length ()->asTick ());
  if (!plays_the_source_once (clip, *bounds, plan))
    return render_audio (clip, ClipRenderMode::Timeline);

  // The kept samples end at the first frame to read again, at the end of
  // the earlier render or at the end of the clip, whichever comes first.
  const auto keep = min (
    keep_from,
    min (
      units::samples (rendered.samples.getNumSamples ()), plan.timeline_length));
  auto tail =
    read_native_looped_buffer (clip, *bounds, keep, plan.native_length, false);
  if (!tail.has_value ())
    return std::unexpected (ClipRenderError::SourceUnreadable);
  apply_gain_pass (clip, tail->buffer);

  utils::audio::AudioBuffer content (
    2, plan.timeline_length.in<int> (units::samples));
  content.clear ();
  const int kept_frames = keep.in<int> (units::samples);
  const int tail_frames = std::min (
    tail->buffer.getNumSamples (), content.getNumSamples () - kept_frames);
  for (const auto channel : std::views::iota (0, 2))
    {
      content.copyFrom (channel, 0, rendered.samples, channel, 0, kept_frames);
      content.copyFrom (
        channel, kept_frames, tail->buffer, channel, 0, tail_frames);
    }
  return make_rendered_clip (
    std::move (content), plan.timeline_length, units::samples (0));
}

std::expected<std::shared_ptr<const dsp::RenderedAudioClip>, ClipRenderError>
ClipRenderer::render_audio_looping (
  const AudioClip      &clip,
  const LoopParameters &bounds)
{
  // Stretch the first pass and two loop passes, so that the loop pass has
  // the audio of the following pass as context at its end, then cut it
  // after the first loop pass. The plan covers one tick more, so that the
  // native lengths of the passes round cleanly.
  const auto context_end = bounds.passes_length () + bounds.loop_length;
  const auto plan = plan_audio_render (
    clip, context_end + dsp::ContentTick{ units::ticks (1.0) });

  auto native = read_native_looped_buffer (
    clip, bounds, units::samples (0), plan.native_length, true);
  if (!native.has_value ())
    return std::unexpected (ClipRenderError::SourceUnreadable);
  const auto first_pass_native = native->layout.first_pass_length ();
  const auto loop_native = native->layout.loop_length ();
  auto stretched = stretch_native_audio (clip, std::move (native->buffer), plan);
  apply_gain_pass (clip, stretched);

  const auto intro_length = output_frame_at (plan.warp, first_pass_native);
  // The loop pass is at least one sample long.
  const auto loop_length = max (
    units::samples (1),
    output_frame_at (plan.warp, first_pass_native + loop_native) - intro_length);
  return make_rendered_clip (std::move (stretched), intro_length, loop_length);
}

std::expected<std::shared_ptr<const dsp::RenderedAudioClip>, ClipRenderError>
ClipRenderer::render_audio_unrolled (
  const AudioClip      &clip,
  const LoopParameters &bounds)
{
  const auto plan = plan_audio_render (clip, clip.length ()->asTick ());
  auto       native = read_native_looped_buffer (
    clip, bounds, units::samples (0), plan.native_length, false);
  if (!native.has_value ())
    return std::unexpected (ClipRenderError::SourceUnreadable);
  auto content = stretch_native_audio (clip, std::move (native->buffer), plan);
  apply_gain_pass (clip, content);

  return make_rendered_clip (
    std::move (content), plan.timeline_length, units::samples (0));
}

/**
 * Applies gain to the entire audio buffer as a separate pass.
 */
void
ClipRenderer::apply_gain_pass (
  const AudioClip         &clip,
  juce::AudioSampleBuffer &buffer)
{
  const auto current_gain = clip.gain ();

  if constexpr (CLIP_SERIALIZER_DEBUG)
    {
      z_debug ("apply_gain_pass: gain={}", current_gain);
    }

  if (!utils::math::floats_equal (current_gain, 1.f))
    {
      buffer.applyGain (current_gain);

      if constexpr (CLIP_SERIALIZER_DEBUG)
        {
          z_debug (
            "Applied gain {}: first sample L={}, R={}", current_gain,
            buffer.getSample (0, 0), buffer.getSample (1, 0));
        }
    }
  else
    {
      if constexpr (CLIP_SERIALIZER_DEBUG)
        {
          z_debug ("Gain is 1.0, skipping gain pass");
        }
    }
}

} // namespace zrythm::structure::arrangement
