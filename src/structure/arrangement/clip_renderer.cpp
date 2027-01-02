// SPDX-FileCopyrightText: © 2025-2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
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
#include "dsp/content_time_warp.h"
#include "dsp/curve.h"
#include "dsp/midi_event.h"
#include "dsp/rendered_clip.h"
#include "dsp/tempo_warp_map.h"
#include "dsp/tick_types.h"
#include "dsp/time_warp_map.h"
#include "dsp/timestretch_engine.h"
#include "structure/arrangement/audio_clip.h"
#include "structure/arrangement/audio_function.h"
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
  // The clip must be at least one tick long.
  const dsp::ContentTick one_tick{ units::ticks (1.0) };
  if (bounds.clip_length < one_tick)
    return std::nullopt;

  // The loop end is limited to the end of the clip for a loop that starts
  // before the end of the clip.
  const auto clip_end = bounds.clip_start + bounds.clip_length;
  if (bounds.loop_start < clip_end)
    {
      bounds.loop_end = (std::min) (bounds.loop_end, clip_end);
    }
  bounds.loop_start = std::min (bounds.loop_start, bounds.loop_end);
  // The loop is empty.
  if (bounds.loop_end <= bounds.loop_start)
    return std::nullopt;
  // A loop shorter than a tick is lengthened to a tick.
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

/** Result of evaluating the automation curve at a virtual tick position. */
struct EvalResult
{
  float                   value;
  const AutomationPoint * driving_ap; // nullptr if before first AP
  const AutomationPoint * next_ap;    // nullptr if at/after last AP
};

/**
 * Evaluates the automation value at a virtual (content) tick position and
 * returns the value, the AutomationPoint whose curve drives the segment, and
 * the next AP that defines the end of the curve domain.
 */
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

ClipRenderer::NativeLoopLayout
ClipRenderer::make_native_layout (
  const LoopParameters        &bounds,
  dsp::ContentTick             position,
  units::bpm_t                 bpm,
  units::precise_sample_rate_t sample_rate,
  bool                         loop)
{
  // Converts a position in the content of the clip to a frame of the source.
  const auto native_offset = [&] (dsp::ContentTick ticks) -> units::sample_t {
    return au::round_as<int64_t> (
      units::samples, ((ticks - position).asQuantity () / bpm * sample_rate));
  };

  const units::sample_t one_sample{ units::samples (1) };
  NativeLoopLayout      layout;
  // The pass lengths follow the content positions of the clip. A source that
  // starts after a pass starts is silent until its position, and a source
  // that ends before a pass ends is silent for the rest of the pass.
  layout.clip_start = native_offset (bounds.clip_start);
  layout.loop_start = native_offset (bounds.loop_start);
  layout.loop_end =
    max (native_offset (bounds.loop_end), layout.loop_start + one_sample);
  layout.loop = loop;
  return layout;
}

std::optional<ClipRenderer::NativeLoopRead>
ClipRenderer::read_native_looped_buffer (
  const AudioClip         &clip,
  const AudioSourceObject &source,
  const LoopParameters    &bounds,
  units::sample_t          out_start,
  units::sample_t          out_end,
  bool                     force_loop,
  units::sample_t          readable_frames)
{
  auto     &fs = source.file_audio_source ();
  const int channels = fs.get_num_channels ();

  // Transform entries are already folded into the content window (in
  // source sample space, before loop expansion), so ranged entries
  // repeat in every loop iteration.
  const bool                has_entries = !clip.transform_entries ().empty ();
  utils::audio::AudioBuffer entry_window;
  // The first source frame that holds no audio.
  const auto readable_end = min (fs.get_num_frames (), readable_frames);
  if (has_entries)
    {
      // The window holds the frames of the source before readable_end,
      // with the transform entries applied.
      auto content_window = AudioFunction::audio_clip_content_window (
        clip, source, readable_frames);
      if (!content_window.has_value ())
        {
          z_warning (
            "Cannot read the audio source of clip {}: {}", clip.get_uuid (),
            content_window.error ());
          return std::nullopt;
        }
      entry_window = std::move (*content_window);
    }

  const auto sr = clip.get_tempo_map ().get_sample_rate ();
  // The stream repeats the loop region when the render holds loop passes
  // or when a loop pass lies over the span of the clip.
  const auto layout = make_native_layout (
    bounds, source.position ()->asTick (), effective_source_bpm (clip, fs), sr,
    force_loop || bounds.first_pass_length () < clip.length ()->asTick ());

  const auto out0 = max (units::samples (0), out_start);
  const auto out1 = max (out0, out_end);
  const auto out_len = out1 - out0;

  const units::sample_t no_samples{ units::samples (0) };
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
      // The frames of this part of the stream that lie in the source.
      const auto part_start = max (read_pos, no_samples);
      const auto copy_len =
        max (no_samples, min (this_end, readable_end) - part_start);
      if (copy_len > no_samples)
        {
          parts.push_back (
            { .stream = write_pos + (part_start - read_pos),
              .source = part_start,
              .length = copy_len });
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
      const auto read = fs.read_span (window_start, window_length, raw_window);
      if (!read.has_value ())
        {
          z_warning (
            "Cannot read the audio source of clip {}: {}", clip.get_uuid (),
            read.error ());
          return std::nullopt;
        }
    }
  const auto &read_buffer = has_entries ? entry_window : raw_window;

  // The stream from its first sample that holds audio to its last one.
  const auto stream_start =
    out0 + (parts.empty () ? no_samples : parts.front ().stream);
  const auto stream_end =
    out0
    + (parts.empty () ? no_samples : parts.back ().stream + parts.back ().length);

  utils::audio::AudioBuffer b1 (
    channels, (stream_end - stream_start).in<int> (units::samples));
  b1.clear ();
  for (const auto &part : parts)
    {
      for (const auto c : std::views::iota (0, channels))
        b1.copyFrom (
          c, (out0 + part.stream - stream_start).in<int> (units::samples),
          read_buffer, c, (part.source - window_start).in<int> (units::samples),
          part.length.in<int> (units::samples));
    }
  return NativeLoopRead{
    .buffer = std::move (b1), .stream_start = stream_start
  };
}

namespace
{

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

/** Stretches @p native through @p warp, or returns it unchanged. */
utils::audio::AudioBuffer
stretch_native_audio (
  utils::audio::AudioBuffer    native,
  const dsp::TimeWarpMap      &warp,
  bool                         needs_stretch,
  const dsp::StretchOptions   &stretch_opts,
  units::precise_sample_rate_t sample_rate)
{
  if (!needs_stretch)
    return native;
  auto engine = dsp::create_default_timestretch_engine (
    stretch_opts, au::round_as<int> (units::sample_rate, sample_rate));
  return engine->stretch (native, warp, stretch_opts);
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

/**
 * Applies gain to the entire audio buffer as a separate pass.
 */
void
apply_gain (juce::AudioSampleBuffer &buffer, float gain)
{
  if constexpr (CLIP_SERIALIZER_DEBUG)
    {
      z_debug ("apply_gain: gain={}", gain);
    }

  if (!utils::math::floats_equal (gain, 1.f))
    {
      buffer.applyGain (gain);
    }
  else
    {
      if constexpr (CLIP_SERIALIZER_DEBUG)
        {
          z_debug ("Gain is 1.0, skipping gain pass");
        }
    }
}

} // anonymous namespace

/**
 * Plans the audio render of a clip up to the playback position @p render_end.
 */
ClipRenderer::AudioRenderPlan
ClipRenderer::plan_source_render (
  const AudioClip &clip,
  dsp::ContentTick render_end)
{
  return plan_source_render (
    clip, clip.get_children_view ().front ()->file_audio_source (), render_end);
}

ClipRenderer::AudioRenderPlan
ClipRenderer::plan_source_render (
  const AudioClip            &clip,
  const dsp::FileAudioSource &source,
  dsp::ContentTick            render_end)
{
  const auto &tempo_map = clip.get_tempo_map ();
  const auto  clip_start_tick = clip.position ()->asTick ();
  const auto  source_bpm = source.source_bpm ();
  const auto  effective_bpm = effective_source_bpm (clip, source);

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
  auto inputs = plan_audio_render (clip, mode);
  if (!inputs.has_value ())
    return std::unexpected (inputs.error ());
  auto prepared = prepare_audio_render (clip, *inputs);
  if (!prepared.has_value ())
    return std::unexpected (prepared.error ());
  return finish_audio_render (std::move (*prepared));
}

std::expected<AudioRenderInputs, ClipRenderError>
ClipRenderer::plan_audio_render (const AudioClip &clip, ClipRenderMode mode)
{
  if (clip.get_children_view ().empty ())
    return std::unexpected (ClipRenderError::SourceUnreadable);

  const auto bounds = get_loop_bounds (clip);
  if (!bounds.has_value ())
    return std::unexpected (ClipRenderError::InvalidLoopMarkers);

  // The timeline places every pass of the clip where the tempo map puts
  // it. One pass covers the whole span when the span holds no loop pass or
  // when the tempo stretches the passes of the span differently.
  const bool loop_pass_in_span =
    bounds->first_pass_length () < bounds->clip_length;
  const bool looping =
    mode == ClipRenderMode::Launcher
    || (loop_pass_in_span
        && is_uniform_scale (
          plan_source_render (clip, bounds->clip_length).warp));

  // The first source sets the speed of the content of the clip, and with
  // it the lengths of the render.
  const auto &reference =
    clip.get_children_view ().front ()->file_audio_source ();
  AudioRenderInputs inputs;
  inputs.looping = looping;
  inputs.clip_start = bounds->clip_start;
  inputs.loop_start = bounds->loop_start;
  inputs.loop_end = bounds->loop_end;
  inputs.algorithm = clip.effectiveStretchAlgorithm ();
  inputs.window =
    mode == ClipRenderMode::Launcher
      ? dsp::StretchOptions::Window::Short
      : dsp::StretchOptions::Window::Standard;
  inputs.sample_rate = clip.get_tempo_map ().get_sample_rate ();
  inputs.gain = clip.gain ();
  inputs.transform_entries =
    clip.transform_entries () | std::ranges::to<std::vector> ();

  if (looping)
    {
      // Stretch the first pass and two loop passes, so that the loop pass
      // has the audio of the following pass as context at its end, then cut
      // it after the first loop pass. The plan covers one tick more, so that
      // the native lengths of the passes round cleanly.
      inputs.render_end =
        bounds->passes_length () + bounds->loop_length
        + dsp::ContentTick{ units::ticks (1.0) };
      const auto plan = plan_source_render (clip, inputs.render_end);
      const auto layout = make_native_layout (
        *bounds, dsp::ContentTick{}, effective_source_bpm (clip, reference),
        inputs.sample_rate, true);
      inputs.intro_length =
        dsp::get_output_frame_at (plan.warp, layout.first_pass_length ());
      // The loop pass is at least one sample long.
      inputs.loop_length = max (
        units::samples (1),
        dsp::get_output_frame_at (
          plan.warp, layout.first_pass_length () + layout.loop_length ())
          - inputs.intro_length);
      inputs.length = inputs.intro_length + inputs.loop_length;
    }
  else
    {
      inputs.render_end = clip.length ()->asTick ();
      const auto plan = plan_source_render (clip, inputs.render_end);
      inputs.intro_length = plan.timeline_length;
      inputs.loop_length = units::samples (0);
      inputs.length = plan.timeline_length;
    }

  for (const auto * source : clip.get_children_view ())
    {
      auto      &fs = source->file_audio_source ();
      const auto plan = plan_source_render (clip, fs, inputs.render_end);
      inputs.sources.push_back (
        AudioRenderInputs::Source{
          .source_id = source->audio_source_ref ().id (),
          .frames = fs.get_num_frames (),
          .content_version = fs.content_version (),
          .position = source->position ()->asTick (),
          .native_length = plan.native_length,
          .warp = plan.warp,
          .needs_stretch = plan.needs_stretch });
    }
  return inputs;
}

std::expected<PreparedAudioRender, ClipRenderError>
ClipRenderer::prepare_audio_render (
  const AudioClip         &clip,
  const AudioRenderInputs &inputs)
{
  LoopParameters bounds;
  bounds.clip_start = inputs.clip_start;
  bounds.loop_start = inputs.loop_start;
  bounds.loop_end = inputs.loop_end;

  PreparedAudioRender prepared;
  prepared.algorithm = inputs.algorithm;
  prepared.window = inputs.window;
  prepared.sample_rate = inputs.sample_rate;
  prepared.gain = inputs.gain;
  prepared.length = inputs.length;
  prepared.intro_length = inputs.intro_length;
  prepared.loop_length = inputs.loop_length;

  assert (clip.get_children_view ().size () == inputs.sources.size ());
  assert (
    std::ranges::equal (clip.transform_entries (), inputs.transform_entries));
  for (
    const auto &[source, plan] :
    std::views::zip (clip.get_children_view (), inputs.sources))
    {
      assert (source->audio_source_ref ().id () == plan.source_id);
      assert (source->position ()->asTick () == plan.position);
      auto native = read_native_looped_buffer (
        clip, *source, bounds, units::samples (0), plan.native_length,
        inputs.looping, plan.frames);
      if (!native.has_value ())
        return std::unexpected (ClipRenderError::SourceUnreadable);
      const auto frames = units::samples (native->buffer.getNumSamples ());
      // A source without frames in the render is silent.
      if (frames <= units::samples (0))
        continue;

      PreparedAudioRender::Source prepared_source;
      prepared_source.native = std::move (native->buffer);
      prepared_source.stream_start = native->stream_start;
      prepared_source.needs_stretch = plan.needs_stretch;
      prepared_source.timeline_offset =
        dsp::get_output_frame_at (plan.warp, native->stream_start);
      if (!plan.warp.anchors.empty ())
        {
          prepared_source.warp =
            dsp::slice_time_warp_map (plan.warp, native->stream_start, frames);
          // A source that takes less than one sample on the timeline is
          // silent.
          if (prepared_source.warp.output_length <= units::samples (0))
            continue;
        }
      prepared.sources.push_back (std::move (prepared_source));
    }
  return prepared;
}

std::shared_ptr<const dsp::RenderedAudioClip>
ClipRenderer::finish_audio_render (PreparedAudioRender &&prepared)
{
  utils::audio::AudioBuffer mix (2, prepared.length.in<int> (units::samples));
  mix.clear ();
  dsp::StretchOptions stretch_opts;
  stretch_opts.algorithm = prepared.algorithm;
  stretch_opts.window = prepared.window;
  const auto mix_frames = units::samples (mix.getNumSamples ());
  for (auto &source : prepared.sources)
    {
      auto stretched = stretch_native_audio (
        std::move (source.native), source.warp, source.needs_stretch,
        stretch_opts, prepared.sample_rate);
      apply_gain (stretched, prepared.gain);
      const auto offset =
        min (max (source.timeline_offset, units::samples (0)), mix_frames);
      const auto count = max (
        units::samples (0),
        min (units::samples (stretched.getNumSamples ()), mix_frames - offset));
      const int channels =
        (std::min) (mix.getNumChannels (), stretched.getNumChannels ());
      for (const auto channel : std::views::iota (0, channels))
        {
          mix.addFrom (
            channel, offset.in<int> (units::samples), stretched, channel, 0,
            count.in<int> (units::samples));
        }
    }
  return make_rendered_clip (
    std::move (mix), prepared.intro_length, prepared.loop_length);
}

std::optional<ClipRenderer::StretchSource>
ClipRenderer::make_stretch_source (
  const AudioClip           &clip,
  const AudioRenderInputs   &inputs,
  const PreparedAudioRender &prepared)
{
  if (
    !inputs.looping
    || clip.contentWarp ()->mode () != dsp::ContentTimeWarp::Mode::Project
    || inputs.sources.empty ()
    || inputs.algorithm == dsp::StretchOptions::Algorithm::Repitch)
    return std::nullopt;

  const auto sources = clip.get_children_view ();
  assert (sources.size () == inputs.sources.size ());
  if (sources.empty ())
    return std::nullopt;
  const auto bpm = sources.front ()->file_audio_source ().source_bpm ();
  if (bpm <= units::bpm (0.0))
    return std::nullopt;
  const auto same_bpm =
    std::ranges::all_of (sources, [&] (const AudioSourceObject * source) {
      return source->file_audio_source ().source_bpm () == bpm;
    });
  if (!same_bpm)
    return std::nullopt;

  LoopParameters bounds;
  bounds.clip_start = inputs.clip_start;
  bounds.loop_start = inputs.loop_start;
  bounds.loop_end = inputs.loop_end;
  const auto layout = make_native_layout (
    bounds, dsp::ContentTick{}, bpm, inputs.sample_rate, true);
  const auto first_pass = layout.first_pass_length ();
  const auto loop_length = layout.loop_length ();
  const auto frames = first_pass + loop_length;
  if (
    first_pass <= units::samples (0)
    || frames > units::samples (
         static_cast<int64_t> ((std::numeric_limits<int32_t>::max) ())))
    return std::nullopt;

  utils::audio::AudioBuffer samples (2, frames.in<int> (units::samples));
  samples.clear ();
  const auto total_frames = frames.in<int64_t> (units::samples);
  for (const auto &source : prepared.sources)
    {
      const auto source_start = source.stream_start.in<int64_t> (units::samples);
      const auto source_frames =
        static_cast<int64_t> (source.native.getNumSamples ());
      const auto begin = (std::max) (int64_t{ 0 }, -source_start);
      const auto end = (std::min) (source_frames, total_frames - source_start);
      if (begin >= end)
        continue;
      const auto channels = (std::min) (2, source.native.getNumChannels ());
      const auto count = static_cast<int> (end - begin);
      for (const auto channel : std::views::iota (0, channels))
        {
          samples.addFrom (
            channel, static_cast<int> (source_start + begin), source.native,
            channel, static_cast<int> (begin), count);
        }
    }
  apply_gain (samples, prepared.gain);

  return StretchSource{
    .samples = std::move (samples),
    .layout = layout,
    .bpm = bpm,
    .render_warp = inputs.sources.front ().warp,
  };
}

bool
ClipRenderer::plays_the_source_once (const AudioClip &clip)
{
  // The render of a clip with several sources sums their streams.
  const auto sources = clip.get_children_view ();
  if (sources.empty () || std::ranges::next (sources.begin ()) != sources.end ())
    return false;
  // A source that starts inside the content of the clip leaves the
  // samples before its position silent.
  if (sources.front ()->position ()->asTick () != dsp::ContentTick{})
    {
      return false;
    }

  const auto bounds = get_loop_bounds (clip);
  if (!bounds.has_value ())
    return false;

  const auto plan = plan_source_render (clip, clip.length ()->asTick ());
  return plays_the_source_once (clip, *bounds, plan);
}

bool
ClipRenderer::plays_the_source_once (
  const AudioClip       &clip,
  const LoopParameters  &bounds,
  const AudioRenderPlan &plan)
{
  // Transform entries change the samples of the clip, the stretch changes
  // which source frame a position of the clip plays, and the render of a
  // clip that starts inside its source leaves out the first frames of the
  // source. A first pass that covers the clip leaves no loop pass over its
  // span.
  return bounds.clip_start == dsp::ContentTick{}
         && clip.transform_entries ().empty ()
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

  const auto plan = plan_source_render (clip, clip.length ()->asTick ());
  if (!plays_the_source_once (clip))
    return render_audio (clip, ClipRenderMode::Timeline);

  // The kept samples end at the first frame to read again, at the end of
  // the earlier render or at the end of the clip, whichever comes first.
  const auto keep = min (
    keep_from,
    min (
      units::samples (rendered.samples.getNumSamples ()), plan.timeline_length));
  const auto &source = *clip.get_children_view ().front ();
  auto        tail = read_native_looped_buffer (
    clip, source, *bounds, keep, plan.native_length, false,
    source.file_audio_source ().get_num_frames ());
  if (!tail.has_value ())
    return std::unexpected (ClipRenderError::SourceUnreadable);
  apply_gain (tail->buffer, clip.gain ());

  utils::audio::AudioBuffer content (
    2, plan.timeline_length.in<int> (units::samples));
  content.clear ();
  // The stream of a clip that is not stretched lies on the timeline sample
  // by sample, so the tail starts on the timeline where it starts on the
  // stream.
  const auto tail_start = min (
    max (tail->stream_start, keep), units::samples (content.getNumSamples ()));
  const int kept_frames = keep.in<int> (units::samples);
  const int tail_frames = std::min (
    tail->buffer.getNumSamples (),
    content.getNumSamples () - tail_start.in<int> (units::samples));
  for (const auto channel : std::views::iota (0, 2))
    {
      content.copyFrom (channel, 0, rendered.samples, channel, 0, kept_frames);
      content.copyFrom (
        channel, tail_start.in<int> (units::samples), tail->buffer, channel, 0,
        tail_frames);
    }
  return make_rendered_clip (
    std::move (content), plan.timeline_length, units::samples (0));
}

} // namespace zrythm::structure::arrangement
