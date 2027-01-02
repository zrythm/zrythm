// SPDX-FileCopyrightText: © 2025-2027 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <variant>
#include <vector>

#include "dsp/midi_event.h"
#include "dsp/realtime_stretch_engine.h"
#include "dsp/rendered_clip.h"
#include "dsp/rendered_clip_reader.h"
#include "dsp/tempo_map.h"
#include "dsp/tick_types.h"
#include "structure/arrangement/arranger_object.h"
#include "structure/arrangement/audio_clip.h"
#include "structure/arrangement/clip_renderer.h"
#include "structure/tracks/clip_playback_data_provider.h"
#include "structure/tracks/clip_quantization.h"
#include "structure/tracks/stretch_player.h"
#include "utils/logger.h"
#include "utils/midi.h"
#include "utils/units.h"
#include "utils/utf8_string.h"
#include "utils/views.h"

#include <au/math.hh>
#include <au/quantity.hh>
#include <farbot/RealtimeObject.hpp>
#include <juce_audio_basics/juce_audio_basics.h>

namespace zrythm::structure::tracks
{

namespace
{

/**
 * @brief Number of request slots. One slot holds the clip that plays and the
 * other slots hold requests that wait for their boundary. A request is
 * refused when every slot holds a request that waits or plays.
 */
constexpr std::size_t kNumRequestSlots = 16;

/** Blocks of extra stretch input that the provider lets all its players
 * feed in one block. */
constexpr std::size_t kBridgeBudgetInBlocks = 8;

/**
 * @brief Length of the fades of the clip launcher at a start, a stop, a
 * switch and a jump.
 */
constexpr units::precise_second_t kAudioFadeLength = units::seconds (0.002);

const units::sample_t kNoSamples{ units::samples (0) };
const units::sample_t kOneSample{ units::samples (1) };

/** Rendered data of a launched audio clip. */
struct AudioClipData
{
  std::shared_ptr<const dsp::RenderedAudioClip> clip;
  /** Fades at the clip start, relative to the clip start. */
  std::vector<dsp::AudioFade> fades;
  /** Plays the clip and follows the live tempo map, or nullptr when the
   * clip keeps its launch render. */
  std::unique_ptr<StretchPlayer> player;
};

/** Rendered data of a launched clip. */
using ClipData =
  std::variant<std::shared_ptr<const dsp::RenderedMidiClip>, AudioClipData>;

/** A clip that the realtime thread has started. */
struct ActiveClip
{
  std::uint64_t serial{};
  /** Slot of the request table that holds the clip data. */
  std::size_t slot_index{};
  /** Timeline position of the start of the clip. */
  units::sample_t anchor_sample{};
  /** Timeline tick of the start of the clip. */
  dsp::TimelineTick anchor_tick;
};

/** Timeline samples over which the audio of a clip fades out. */
struct FadeRange
{
  units::sample_t start;
  units::sample_t end;
};

/** A clip whose audio fades out after a stop or a switch. */
struct FadingClip
{
  ActiveClip      clip;
  units::sample_t fade_start;
  units::sample_t fade_end;
  /** Timeline position where the fade-in of the clip ends. */
  units::sample_t fade_in_end;
};

/** Returns the name of @p clip. */
utils::Utf8String
get_clip_name (const arrangement::ArrangerObject &clip)
{
  return clip.name () != nullptr ? clip.name ()->get_name () : utils::Utf8String{};
}

/**
 * @brief Writes the MIDI events of the playing clip into the buffer of a
 * cycle. MIDI events have no fades, so the fade members do nothing.
 */
struct MidiRenderer
{
  dsp::MidiEventBuffer &out;
  const dsp::TempoMap  &tempo_map;
  dsp::ReadBlock        block;
  /** Whether note-ons of the clips may still sound. */
  bool &notes_may_be_on;

  static units::sample_t get_fade_length (const dsp::TempoMap &) noexcept
  {
    return units::samples (0);
  }

  static constexpr bool kFadesOut = false;

  static bool starts_inside_clip (const ActiveClip &, units::sample_t) noexcept
  {
    return false;
  }

  static void begin_fade_in (units::sample_t) noexcept { }

  static void end_fade_in (units::sample_t) noexcept { }

  /** Releases the notes at the timeline position @p at. */
  void release_notes (units::sample_t at) noexcept
  {
    if (!notes_may_be_on)
      return;
    const auto timestamp = block.get_timestamp_at (at);
    for (const auto channel : std::views::iota (0, 16))
      {
        const auto event = dsp::midi_event::make_all_notes_off (
          static_cast<midi_byte_t> (channel), timestamp);
        out.push_back (event.time_, event.data ());
      }
    notes_may_be_on = false;
  }

  void on_timeline_jump (bool, units::sample_t at) noexcept
  {
    release_notes (at);
  }

  /**
   * @brief Adds the events of @p clip that fall between @p from and @p to.
   */
  void render_range (
    units::sample_t   from,
    units::sample_t   to,
    const ActiveClip &clip,
    const ClipData   &data,
    std::optional<FadeRange> /* fade_out */) noexcept
  {
    const auto * midi =
      std::get_if<std::shared_ptr<const dsp::RenderedMidiClip>> (&data);
    if (midi == nullptr || *midi == nullptr)
      return;

    const auto emitted_note_on = dsp::read_midi_range (
      **midi, clip.anchor_tick, tempo_map,
      dsp::ReadRange{ .from = from, .to = to, .end = std::nullopt }, block, out);
    notes_may_be_on = notes_may_be_on || emitted_note_on;
  }
};

/** Adds the audio of the playing clip to the stereo output of a cycle. */
struct AudioRenderer
{
  std::span<float> left;
  std::span<float> right;
  dsp::ReadBlock   block;
  units::sample_t  fade_length;
  /** Timeline position where the fade-in of the rendered clip ends. */
  units::sample_t      fade_in_end{};
  const dsp::TempoMap &tempo_map;
  /** Frames of extra stretch engine input that all players of the provider
   * may feed in this block. */
  std::size_t bridge_budget{};

  static units::sample_t
  get_fade_length (const dsp::TempoMap &tempo_map) noexcept
  {
    return max (
      kOneSample,
      au::round_as<int64_t> (
        units::samples, kAudioFadeLength * tempo_map.get_sample_rate ()));
  }

  /** A fade-out of the audio can last longer than a block. */
  static constexpr bool kFadesOut = true;

  /** Returns whether @p at is after the start of @p clip. */
  static bool
  starts_inside_clip (const ActiveClip &clip, units::sample_t at) noexcept
  {
    return at > clip.anchor_sample;
  }

  /** Starts a fade-in at the timeline position @p at. */
  void begin_fade_in (units::sample_t at) noexcept
  {
    fade_in_end = at + fade_length;
  }

  /**
   * @brief Ends the fade-in at the timeline position @p at, so that the clip
   * plays at full gain from there.
   */
  void end_fade_in (units::sample_t at) noexcept { fade_in_end = at; }

  /** Starts a fade-in at @p at when a clip plays. */
  void on_timeline_jump (bool clip_is_active, units::sample_t at) noexcept
  {
    if (clip_is_active)
      begin_fade_in (at);
  }

  /** Audio has no notes. */
  static void release_notes (units::sample_t) noexcept { }

  /**
   * @brief Adds the audio of @p clip between @p from and @p to.
   *
   * The audio fades out over @p fade_out when it has a value.
   */
  void render_range (
    units::sample_t          from,
    units::sample_t          to,
    const ActiveClip        &clip,
    const ClipData          &data,
    std::optional<FadeRange> fade_out) noexcept
  {
    const auto * audio = std::get_if<AudioClipData> (&data);
    if (audio == nullptr || audio->clip == nullptr)
      return;
    assert (audio->fades.size () <= 2);

    // The fades of the whole range: the fade-in of a start inside the
    // content and the fade-out of a stop or switch.
    std::array<dsp::AudioFade, 2> range_fades;
    std::size_t                   fade_count = 0;
    range_fades[fade_count++] = dsp::AudioFade{
      .start = fade_in_end - fade_length,
      .end = fade_in_end,
      .curve = dsp::CurveOptions{},
      .start_higher = false,
    };
    if (fade_out.has_value () && fade_out->end > fade_out->start)
      {
        range_fades[fade_count++] = dsp::AudioFade{
          .start = fade_out->start,
          .end = fade_out->end,
          .curve = dsp::CurveOptions{},
          .start_higher = true,
        };
      }
    // The fades from the clip start on: the fades at the start of the clip,
    // moved to where the clip starts, and the fades of the range. There are
    // at most two of each.
    std::array<dsp::AudioFade, 4> start_fades;
    std::size_t                   start_fade_count = 0;
    for (const auto &fade : audio->fades)
      {
        start_fades[start_fade_count++] = dsp::AudioFade{
          .start = fade.start + clip.anchor_sample,
          .end = fade.end + clip.anchor_sample,
          .curve = fade.curve,
          .start_higher = fade.start_higher,
        };
      }
    for (const auto i : std::views::iota (std::size_t{ 0 }, fade_count))
      {
        start_fades[start_fade_count++] = range_fades[i];
      }

    const auto output = dsp::StereoOutput{ .left = left, .right = right };
    // A fade-in ramps up from gain 0, so a fade-in at the clip start also
    // silences the samples before the clip start. The range is read in two
    // parts, and only the part from the clip start on gets the fades at the
    // clip start.
    const auto clip_start = max (from, clip.anchor_sample);
    const auto pre_end = min (clip_start, to);
    if (audio->player != nullptr)
      {
        if (pre_end > from)
          {
            audio->player->render_range (
              from, pre_end, clip.anchor_sample, clip.anchor_tick, tempo_map,
              block,
              std::span<const dsp::AudioFade>{ range_fades.data (), fade_count },
              bridge_budget, output);
          }
        if (clip_start < to)
          {
            audio->player->render_range (
              clip_start, to, clip.anchor_sample, clip.anchor_tick, tempo_map,
              block,
              std::span<const dsp::AudioFade>{
                start_fades.data (), start_fade_count },
              bridge_budget, output);
          }
        return;
      }
    if (pre_end > from)
      {
        dsp::read_audio_range (
          *audio->clip, clip.anchor_sample,
          dsp::ReadRange{ .from = from, .to = pre_end, .end = std::nullopt },
          block,
          std::span<const dsp::AudioFade>{ range_fades.data (), fade_count },
          output);
      }
    if (clip_start < to)
      {
        dsp::read_audio_range (
          *audio->clip, clip.anchor_sample,
          dsp::ReadRange{ .from = clip_start, .to = to, .end = std::nullopt },
          block,
          std::span<const dsp::AudioFade>{
            start_fades.data (), start_fade_count },
          output);
      }
  }
};

}

struct ClipPlaybackDataProvider::Impl
{
  enum class RequestKind : std::uint8_t
  {
    Launch,
    Stop
  };

  /**
   * @brief One slot of the request table. A serial of 0 marks an unused slot.
   */
  struct RequestSlot
  {
    std::uint64_t                   serial{};
    RequestKind                     kind{};
    ClipQuantizeOption              quantize{};
    std::optional<units::sample_t>  aligned_timeline_start{};
    std::shared_ptr<const ClipData> data;
  };

  using RequestTable = std::array<RequestSlot, kNumRequestSlots>;

  /** A request that waits for its quantization boundary. */
  struct WaitingRequest
  {
    std::uint64_t      serial{};
    ClipQuantizeOption quantize{};
    /** Slot of the request table, for a launch. */
    std::size_t                    slot_index{};
    std::optional<units::sample_t> aligned_timeline_start{};
    /** Whether the boundary and the fade-out were computed. */
    bool            evaluated{};
    units::sample_t boundary{};
    /** Start of the fade-out of the audio that plays until the boundary. */
    units::sample_t fade_start{};
    /** End of that fade-out. */
    units::sample_t fade_end{};
  };

  explicit Impl (dsp::PortType signal_type)
      : is_audio (signal_type == dsp::PortType::Audio)
  {
  }

  /**
   * @brief Creates a stretch engine for a clip with @p algorithm.
   */
  [[nodiscard]] std::unique_ptr<dsp::IRealtimeStretchEngine>
  create_stretch_engine (
    dsp::StretchOptions::Algorithm algorithm,
    units::precise_sample_rate_t   sample_rate) const
  {
    dsp::StretchOptions options;
    options.algorithm = algorithm;
    options.window = dsp::StretchOptions::Window::Short;
    return engine_factory_ (
      options, au::round_as<int> (units::sample_rate, sample_rate), 2,
      max_block_length_);
  }

  const bool is_audio;

  // --- Written by the non-realtime thread only ---

  /** Creates the stretch engine of a launched audio clip. */
  ClipPlaybackDataProvider::StretchEngineFactory engine_factory_{
    dsp::create_realtime_stretch_engine
  };
  /** Largest block that a stretch player processes. */
  std::size_t max_block_length_{ 1024 };

  // --- Shared between the threads ---

  /** The requests, and the clip data of the clip that plays. */
  farbot::RealtimeObject<
    RequestTable,
    farbot::RealtimeObjectOptions::nonRealtimeMutatable>
    requests_;
  /** Serial of the newest request. */
  std::atomic<std::uint64_t> posted_serial_{ 0 };
  /**
   * @brief Serial of the newest request whose clip data the realtime thread
   * no longer needs, unless the request is the clip that plays or that fades
   * out.
   */
  std::atomic<std::uint64_t> consumed_serial_{ 0 };
  std::atomic<std::uint64_t> active_launch_id_{ 0 };
  /** Launch id of the clip that fades out, or 0. */
  std::atomic<std::uint64_t> fading_launch_id_{ 0 };
  std::atomic<double>        playback_progress_{ 0.0 };
  static_assert (decltype (posted_serial_)::is_always_lock_free);
  static_assert (decltype (consumed_serial_)::is_always_lock_free);
  static_assert (decltype (active_launch_id_)::is_always_lock_free);
  static_assert (decltype (fading_launch_id_)::is_always_lock_free);
  static_assert (decltype (playback_progress_)::is_always_lock_free);

  /** Written only while the request table is acquired. */
  std::uint64_t next_serial_{};

  // --- Realtime thread only ---

  /** Serial of the newest request taken from the table. */
  std::uint64_t                 accepted_serial_{};
  std::optional<ActiveClip>     active_;
  std::optional<FadingClip>     fading_out_;
  std::optional<WaitingRequest> waiting_launch_;
  std::optional<WaitingRequest> waiting_stop_;
  units::sample_t               next_expected_position_{};
  bool                          has_expected_position_{};
  bool                          midi_notes_may_be_on_{};
  units::sample_t               fade_in_end_{};

  /**
   * @brief @see ClipPlaybackDataProvider::is_idle().
   *
   * The state is read in the order posted, consumed, active, fading. Each
   * read is at least as new as the one before it, so a reader that sees
   * every request taken also sees the clips that the block which took the
   * last request started or faded out.
   */
  [[nodiscard]] bool is_idle () const noexcept
  {
    const auto posted = posted_serial_.load ();
    const auto consumed = consumed_serial_.load ();
    const auto active = active_launch_id_.load ();
    const auto fading = fading_launch_id_.load ();
    return active == 0 && fading == 0 && posted == consumed;
  }

  /**
   * @brief Returns the slot that receives a new request.
   *
   * @p consumed, @p active and @p fading are read in that order from the
   * atomics of the same names before the table is accessed, so they can lag
   * behind the realtime thread by one processing cycle. The realtime thread
   * stores @p fading and @p active before @p consumed, so the realtime
   * thread has handled every request with a serial up to @p consumed: @p
   * active and @p fading name the ones that still play or fade out, and
   * each other one was superseded or ended. A request with a serial above
   * @p consumed can still start to play, so its slot is kept.
   *
   * A stop supersedes every waiting request. When @p supersedes_waiting is
   * true and no slot is free, the oldest request that neither plays nor
   * fades out loses its slot. A launch that the realtime thread started in
   * the current cycle is not named by @p active yet, so a stop posted in
   * that cycle can take its slot. That needs a newer request in every other
   * slot, apart from the at most two slots of the clips that play and fade
   * out. The clip that started from the taken slot has no clip data from
   * the next cycle on.
   *
   * @return The slot, or nullptr when every slot holds a request that the
   * realtime thread did not take yet, or that plays or fades out.
   */
  [[nodiscard]] static RequestSlot * choose_slot (
    RequestTable &table,
    std::uint64_t consumed,
    std::uint64_t active,
    std::uint64_t fading,
    bool          supersedes_waiting)
  {
    // A launch id of 0 means that no clip plays or fades out.
    const auto keeps_data = [active, fading] (const RequestSlot &slot) {
      return (active != 0 && slot.serial == active)
             || (fading != 0 && slot.serial == fading);
    };
    const auto free = std::ranges::find_if (
      table, [consumed, &keeps_data] (const RequestSlot &slot) {
        return slot.serial <= consumed && !keeps_data (slot);
      });
    if (free != table.end ())
      return &*free;
    if (!supersedes_waiting)
      return nullptr;
    auto replaceable =
      table | std::views::filter ([&keeps_data] (const RequestSlot &slot) {
        return !keeps_data (slot);
      });
    if (std::ranges::empty (replaceable))
      return nullptr;
    return &*std::ranges::min_element (replaceable, {}, &RequestSlot::serial);
  }

  /**
   * @brief Puts a request into the table.
   *
   * @return The serial of the request, or 0 when every slot holds a request
   * that plays or fades out and the request is a launch.
   */
  std::uint64_t post_request (
    RequestKind                           kind,
    ClipQuantizeOption                    quantize,
    const std::optional<units::sample_t> &aligned_timeline_start,
    std::shared_ptr<const ClipData>       data)
  {
    const auto    consumed = consumed_serial_.load ();
    const auto    active = active_launch_id_.load ();
    const auto    fading = fading_launch_id_.load ();
    std::uint64_t serial = 0;
    {
      decltype (requests_)::ScopedAccess<farbot::ThreadType::nonRealtime> table{
        requests_
      };
      RequestSlot * slot = choose_slot (
        *table, consumed, active, fading, kind == RequestKind::Stop);
      if (slot != nullptr)
        {
          serial = next_serial_ + 1;
          *slot = RequestSlot{
            .serial = serial,
            .kind = kind,
            .quantize = quantize,
            .aligned_timeline_start = aligned_timeline_start,
            .data = std::move (data)
          };
          next_serial_ = serial;
          // The serial is stored before the table is released, so is_idle()
          // already counts the request when this function returns.
          posted_serial_.store (serial);
        }
    }
    if (serial == 0)
      {
        z_warning (
          "The clip launch is refused: every slot of the request table holds "
          "a request");
        return 0;
      }
    return serial;
  }

  /** Takes the newest request of the table. */
  void accept_newest_request (const RequestTable &requests) noexcept
  {
    auto unaccepted =
      utils::views::enumerate (requests)
      | std::views::filter ([this] (const auto &indexed) {
          return std::get<1> (indexed).serial > accepted_serial_;
        });
    const auto newest =
      std::ranges::max_element (unaccepted, {}, [] (const auto &indexed) {
        return std::get<1> (indexed).serial;
      });
    if (newest == unaccepted.end ())
      return;

    const auto  newest_index = std::get<0> (*newest);
    const auto &newest_slot = std::get<1> (*newest);
    accepted_serial_ = newest_slot.serial;
    if (newest_slot.kind == RequestKind::Stop)
      {
        waiting_launch_.reset ();
        waiting_stop_.reset ();
        if (active_.has_value ())
          {
            waiting_stop_ = WaitingRequest{
              .serial = newest_slot.serial, .quantize = newest_slot.quantize
            };
          }
      }
    else
      {
        waiting_stop_.reset ();
        waiting_launch_ = WaitingRequest{
          .serial = newest_slot.serial,
          .quantize = newest_slot.quantize,
          .slot_index = newest_index,
          .aligned_timeline_start = newest_slot.aligned_timeline_start
        };
      }
  }

  /**
   * @brief Returns the clip data of @p clip.
   *
   * @return nullptr when the slot of the clip no longer holds it.
   */
  [[nodiscard]] static const ClipData *
  get_clip_data (const RequestTable &requests, const ActiveClip &clip) noexcept
  {
    const auto &slot = requests[clip.slot_index];
    assert (slot.serial == clip.serial);
    return slot.serial == clip.serial ? slot.data.get () : nullptr;
  }

  /**
   * @brief Returns how far the active clip is through its pass at the
   * timeline sample @p at.
   *
   * @return 0.0 at the start of the pass and 1.0 at its end. 0.0 when no
   * clip plays or when @p at lies outside every pass of the clip.
   */
  [[nodiscard]] double get_pass_progress (
    const RequestTable  &requests,
    units::sample_t      at,
    const dsp::TempoMap &tempo_map) const noexcept
  {
    if (!active_.has_value ())
      return 0.0;
    const ClipData * data = get_clip_data (requests, *active_);
    if (data == nullptr)
      return 0.0;

    if (
      const auto * midi =
        std::get_if<std::shared_ptr<const dsp::RenderedMidiClip>> (data);
      midi != nullptr)
      {
        if (*midi == nullptr)
          return 0.0;
        const auto position =
          tempo_map.samples_to_tick (static_cast<units::precise_sample_t> (at))
          - active_->anchor_tick;
        const auto pass = (*midi)->pass_at (position);
        if (!pass.has_value ())
          return 0.0;
        const auto pass_length = pass->end - pass->start;
        return pass_length > dsp::TimelineTick{}
                 ? (std::min (position, pass->end) - pass->start) / pass_length
                 : 0.0;
      }

    const auto * audio = std::get_if<AudioClipData> (data);
    if (audio == nullptr || audio->clip == nullptr)
      return 0.0;
    const auto position = at - active_->anchor_sample;
    const auto pass = audio->clip->pass_at (position);
    if (!pass.has_value ())
      return 0.0;
    const auto pass_length = pass->end - pass->start;
    return pass_length > units::samples (0)
             ? au::as_raw_number (
                 static_cast<units::precise_sample_t> (
                   min (position, pass->end) - pass->start)
                 / pass_length)
             : 0.0;
  }

  /**
   * @brief Computes the boundary of @p waiting and the fade-out that ends at
   * the boundary.
   *
   * The fade-out is 2 milliseconds long and ends at the boundary when the
   * block leaves that much room before the boundary. It is shorter when the
   * boundary lies closer to the start of the block. A boundary at the start
   * of the block starts the fade-out there, so the audio fades out during
   * the 2 milliseconds after the boundary.
   */
  static void evaluate_boundary (
    WaitingRequest      &waiting,
    const dsp::TempoMap &tempo_map,
    units::sample_t      block_start,
    units::sample_t      fade_length,
    bool                 continues) noexcept
  {
    if (waiting.evaluated && continues)
      return;
    waiting.boundary =
      get_next_quantize_boundary (tempo_map, waiting.quantize, block_start)
        .sample;
    const auto room = waiting.boundary - block_start;
    if (room >= fade_length)
      {
        waiting.fade_start = waiting.boundary - fade_length;
        waiting.fade_end = waiting.boundary;
      }
    else if (room > kNoSamples)
      {
        waiting.fade_start = block_start;
        waiting.fade_end = waiting.boundary;
      }
    else
      {
        waiting.fade_start = block_start;
        waiting.fade_end = block_start + fade_length;
      }
    waiting.evaluated = true;
  }

  /** The waiting request whose boundary falls inside the block. */
  struct ResolvedRequest
  {
    WaitingRequest * request{};
    bool             resolves_stop{};
  };

  /**
   * @brief Finds the request whose boundary falls inside this block. A
   * launch needs the timeline to move to reach its boundary.
   */
  ResolvedRequest resolve_waiting_request (
    const dsp::TempoMap &tempo_map,
    units::sample_t      block_start,
    units::sample_t      block_end,
    bool                 rolling,
    bool                 continues,
    units::sample_t      fade_length) noexcept
  {
    if (waiting_launch_.has_value () && rolling)
      {
        evaluate_boundary (
          *waiting_launch_, tempo_map, block_start, fade_length, continues);
        if (waiting_launch_->boundary < block_end)
          return ResolvedRequest{ .request = &*waiting_launch_ };
      }
    else if (waiting_stop_.has_value ())
      {
        if (rolling)
          {
            evaluate_boundary (
              *waiting_stop_, tempo_map, block_start, fade_length, continues);
          }
        else
          {
            // A stop applies at once while the transport does not roll. It
            // needs no fade there.
            waiting_stop_->boundary = block_start;
          }
        if (waiting_stop_->boundary < block_end)
          {
            return ResolvedRequest{
              .request = &*waiting_stop_, .resolves_stop = true
            };
          }
      }
    return ResolvedRequest{};
  }

  /** Plays the clip that fades out of an earlier block. */
  template <typename Renderer>
  void play_fading_clip (
    Renderer           &renderer,
    const RequestTable &requests,
    units::sample_t     block_start,
    units::sample_t     block_end,
    bool                continues) noexcept
  {
    if constexpr (Renderer::kFadesOut)
      {
        // A timeline jump ends the fade-out.
        if (!continues)
          fading_out_.reset ();
        if (fading_out_.has_value ())
          {
            const auto &fading = *fading_out_;
            const ClipData * fading_data = get_clip_data (requests, fading.clip);
            renderer.fade_in_end = fading.fade_in_end;
            if (fading_data != nullptr && fading.fade_end > block_start)
              {
                renderer.render_range (
                  block_start, min (block_end, fading.fade_end), fading.clip,
                  *fading_data,
                  FadeRange{
                    .start = fading.fade_start, .end = fading.fade_end });
              }
            if (fading.fade_end <= block_end)
              fading_out_.reset ();
          }
      }
  }

  /**
   * @brief Plays the active clip up to the boundary of @p resolved and
   * starts the clip of a launch at its boundary.
   */
  template <typename Renderer>
  void play_active_clip (
    Renderer              &renderer,
    const RequestTable    &requests,
    const ResolvedRequest &resolved,
    const dsp::TempoMap   &tempo_map,
    units::sample_t        block_start,
    units::sample_t        block_end,
    bool                   continues) noexcept
  {
    if constexpr (Renderer::kFadesOut)
      renderer.fade_in_end = fade_in_end_;
    const ClipData * active_data = nullptr;
    if (active_.has_value ())
      active_data = get_clip_data (requests, *active_);
    if (!continues)
      {
        renderer.on_timeline_jump (active_.has_value (), block_start);
        if (active_data != nullptr)
          {
            if (
              const auto * audio = std::get_if<AudioClipData> (active_data);
              audio != nullptr && audio->player != nullptr)
              audio->player->reset ();
          }
      }

    if (active_.has_value ())
      {
        if (active_data != nullptr)
          {
            std::optional<FadeRange> fade_out;
            units::sample_t          play_until = block_end;
            if (resolved.request != nullptr)
              {
                fade_out = FadeRange{
                  .start = resolved.request->fade_start,
                  .end = resolved.request->fade_end
                };
                play_until = min (block_end, resolved.request->fade_end);
              }
            else
              {
                // A boundary at the start of the next block already fades
                // out the end of this block.
                const WaitingRequest * waiting =
                  waiting_launch_.has_value ()
                    ? &*waiting_launch_
                    : (waiting_stop_.has_value () ? &*waiting_stop_ : nullptr);
                if (
                  waiting != nullptr && waiting->evaluated
                  && waiting->fade_start < block_end)
                  {
                    fade_out = FadeRange{
                      .start = waiting->fade_start, .end = waiting->fade_end
                    };
                  }
              }
            // The fade-out continues in the next blocks.
            if constexpr (Renderer::kFadesOut)
              {
                if (
                  resolved.request != nullptr
                  && resolved.request->fade_end > block_end)
                  {
                    fading_out_ = FadingClip{
                      .clip = *active_,
                      .fade_start = resolved.request->fade_start,
                      .fade_end = resolved.request->fade_end,
                      .fade_in_end = renderer.fade_in_end
                    };
                  }
              }
            renderer.render_range (
              block_start, play_until, *active_, *active_data, fade_out);
          }
        if (resolved.request != nullptr)
          renderer.release_notes (resolved.request->boundary);
      }

    // Start the clip of a launch at its boundary.
    if (resolved.request != nullptr && !resolved.resolves_stop)
      {
        const auto &launch = *resolved.request;
        const auto &slot = requests[launch.slot_index];
        assert (slot.serial == launch.serial);
        const auto anchor_sample =
          launch.aligned_timeline_start.value_or (launch.boundary);
        ActiveClip started{
          .serial = slot.serial,
          .slot_index = launch.slot_index,
          .anchor_sample = anchor_sample,
          .anchor_tick = tempo_map.samples_to_tick (
            static_cast<units::precise_sample_t> (anchor_sample))
        };
        if (slot.data != nullptr)
          {
            active_ = started;
            if (renderer.starts_inside_clip (started, launch.boundary))
              renderer.begin_fade_in (launch.boundary);
            else
              renderer.end_fade_in (launch.boundary);
            renderer.render_range (
              launch.boundary, block_end, started, *slot.data, std::nullopt);
          }
        waiting_launch_.reset ();
      }
    if constexpr (Renderer::kFadesOut)
      fade_in_end_ = renderer.fade_in_end;
  }

  /**
   * @brief Runs one processing cycle: takes the newest request, applies the
   * boundary that falls inside the block, and plays the clip.
   */
  template <typename Renderer>
  void process_block (
    const dsp::graph::ProcessBlockInfo &time_nfo,
    const dsp::TempoMap                &tempo_map,
    dsp::ITransport::PlayState          play_state,
    Renderer                           &renderer) noexcept
  {
    const auto block_start =
      static_cast<units::sample_t> (time_nfo.transport_position_);
    const auto block_end =
      block_start + static_cast<units::sample_t> (time_nfo.nframes_);
    const bool rolling = play_state == dsp::ITransport::PlayState::Rolling;
    const bool continues =
      has_expected_position_ && block_start == next_expected_position_;
    const auto fade_length = Renderer::get_fade_length (tempo_map);

    decltype (requests_)::ScopedAccess<farbot::ThreadType::realtime> table{
      requests_
    };
    const RequestTable &requests = *table;

    accept_newest_request (requests);

    const auto resolved = resolve_waiting_request (
      tempo_map, block_start, block_end, rolling, continues, fade_length);

    if (!rolling)
      {
        renderer.release_notes (block_start);
        // No audio plays while the transport does not roll, so a fade-out in
        // progress ends here.
        if constexpr (Renderer::kFadesOut)
          fading_out_.reset ();
      }
    else
      {
        play_fading_clip (renderer, requests, block_start, block_end, continues);
        play_active_clip (
          renderer, requests, resolved, tempo_map, block_start, block_end,
          continues);
      }

    if (resolved.resolves_stop)
      {
        active_.reset ();
        waiting_stop_.reset ();
      }

    has_expected_position_ = true;
    next_expected_position_ = block_end;

    // The fading and the active launch ids are stored before the consumed
    // serial, and the posting thread reads them in the reverse order.
    playback_progress_.store (
      active_.has_value ()
        ? get_pass_progress (requests, block_end, tempo_map)
        : 0.0);
    fading_launch_id_.store (
      fading_out_.has_value () ? fading_out_->clip.serial : 0);
    active_launch_id_.store (active_.has_value () ? active_->serial : 0);
    consumed_serial_.store (
      waiting_launch_.has_value ()
        ? waiting_launch_->serial - 1
        : accepted_serial_);
  }
};

ClipPlaybackDataProvider::ClipPlaybackDataProvider (dsp::PortType signal_type)
    : impl_ (std::make_unique<Impl> (signal_type))
{
}

ClipPlaybackDataProvider::~ClipPlaybackDataProvider () = default;

std::uint64_t
ClipPlaybackDataProvider::launch_midi_clip (
  const arrangement::MidiClip &clip,
  const LaunchOptions         &options)
{
  if (impl_->is_audio)
    {
      z_warning (
        "The MIDI clip \"{}\" cannot be launched on an audio track",
        get_clip_name (clip));
      return 0;
    }

  try
    {
      auto rendered = arrangement::ClipRenderer::render_midi (
        clip, arrangement::ClipRenderMode::Launcher);
      if (!rendered.has_value ())
        {
          z_warning (
            "The MIDI clip \"{}\" cannot be launched: {}", get_clip_name (clip),
            to_string (rendered.error ()));
          return 0;
        }

      return impl_->post_request (
        Impl::RequestKind::Launch, options.quantize,
        options.aligned_timeline_start,
        std::make_shared<const ClipData> (ClipData{ std::shared_ptr<
          const dsp::RenderedMidiClip>{ std::move (*rendered) } }));
    }
  catch (const std::exception &error)
    {
      z_warning (
        "The MIDI clip \"{}\" cannot be launched: {}", get_clip_name (clip),
        error.what ());
      return 0;
    }
}

std::uint64_t
ClipPlaybackDataProvider::launch_audio_clip (
  const arrangement::AudioClip &clip,
  const LaunchOptions          &options)
{
  if (!impl_->is_audio)
    {
      z_warning (
        "The audio clip \"{}\" cannot be launched on a MIDI track",
        get_clip_name (clip));
      return 0;
    }

  try
    {
      auto inputs = arrangement::ClipRenderer::plan_audio_render (
        clip, arrangement::ClipRenderMode::Launcher);
      if (!inputs.has_value ())
        {
          z_warning (
            "The audio clip \"{}\" cannot be launched: {}",
            get_clip_name (clip), arrangement::to_string (inputs.error ()));
          return 0;
        }
      auto prepared =
        arrangement::ClipRenderer::prepare_audio_render (clip, *inputs);
      if (!prepared.has_value ())
        {
          z_warning (
            "The audio clip \"{}\" cannot be launched: {}",
            get_clip_name (clip), arrangement::to_string (prepared.error ()));
          return 0;
        }
      auto stretch_source = arrangement::ClipRenderer::make_stretch_source (
        clip, *inputs, *prepared);
      auto rendered =
        arrangement::ClipRenderer::finish_audio_render (std::move (*prepared));
      if (rendered->samples.getNumSamples () == 0)
        {
          z_warning (
            "The audio clip \"{}\" cannot be launched: it has no audio",
            get_clip_name (clip));
          return 0;
        }
      std::unique_ptr<StretchPlayer> player;
      if (stretch_source.has_value ())
        {
          auto engine = impl_->create_stretch_engine (
            clip.effectiveStretchAlgorithm (), inputs->sample_rate);
          player = std::make_unique<StretchPlayer> (
            rendered,
            std::make_shared<const arrangement::ClipRenderer::StretchSource> (
              std::move (*stretch_source)),
            std::move (engine), inputs->sample_rate);
        }
      auto fades = arrangement::get_clip_fades (clip, units::samples (0));
      return impl_->post_request (
        Impl::RequestKind::Launch, options.quantize,
        options.aligned_timeline_start,
        std::make_shared<const ClipData> (ClipData{
          AudioClipData{
                        .clip = std::move (rendered),
                        .fades = std::move (fades.at_start),
                        .player = std::move (player) }
      }));
    }
  catch (const std::exception &error)
    {
      z_warning (
        "The audio clip \"{}\" cannot be launched: {}", get_clip_name (clip),
        error.what ());
      return 0;
    }
}

void
ClipPlaybackDataProvider::set_max_block_length (
  units::sample_u32_t max_block_length)
{
  const auto frames = max_block_length.in (units::samples);
  assert (frames > 0u);
  impl_->max_block_length_ = static_cast<std::size_t> (frames);
}

void
ClipPlaybackDataProvider::set_stretch_engine_factory (
  StretchEngineFactory factory)
{
  assert (factory != nullptr);
  impl_->engine_factory_ = std::move (factory);
}

void
ClipPlaybackDataProvider::queue_stop_playback (ClipQuantizeOption quantize)
{
  if (impl_->is_idle ())
    return;
  impl_->post_request (Impl::RequestKind::Stop, quantize, std::nullopt, nullptr);
}

void
ClipPlaybackDataProvider::process_midi_events (
  const dsp::graph::ProcessBlockInfo &time_nfo,
  const dsp::TempoMap                &tempo_map,
  dsp::ITransport::PlayState          play_state,
  dsp::MidiEventBuffer               &output_buffer) noexcept
{
  assert (!impl_->is_audio);
  if (impl_->is_audio)
    return;

  MidiRenderer renderer{
    .out = output_buffer,
    .tempo_map = tempo_map,
    .block = dsp::ReadBlock::from (time_nfo),
    .notes_may_be_on = impl_->midi_notes_may_be_on_
  };
  impl_->process_block (time_nfo, tempo_map, play_state, renderer);
}

void
ClipPlaybackDataProvider::process_audio_events (
  const dsp::graph::ProcessBlockInfo &time_nfo,
  const dsp::TempoMap                &tempo_map,
  dsp::ITransport::PlayState          play_state,
  std::span<float>                    left_buffer,
  std::span<float>                    right_buffer) noexcept
{
  assert (impl_->is_audio);
  if (!impl_->is_audio)
    return;

  AudioRenderer renderer{
    .left = left_buffer,
    .right = right_buffer,
    .block = dsp::ReadBlock::from (time_nfo),
    .fade_length = AudioRenderer::get_fade_length (tempo_map),
    .fade_in_end = impl_->fade_in_end_,
    .tempo_map = tempo_map,
    .bridge_budget =
      static_cast<std::size_t> (time_nfo.nframes_.in (units::samples))
      * kBridgeBudgetInBlocks
  };
  impl_->process_block (time_nfo, tempo_map, play_state, renderer);
}

std::uint64_t
ClipPlaybackDataProvider::active_launch_id () const noexcept
{
  return impl_->active_launch_id_.load ();
}

double
ClipPlaybackDataProvider::playback_progress () const noexcept
{
  return impl_->playback_progress_.load ();
}

bool
ClipPlaybackDataProvider::has_active_clip () const noexcept
{
  return impl_->active_launch_id_.load () != 0;
}

bool
ClipPlaybackDataProvider::is_idle () const noexcept
{
  return impl_->is_idle ();
}

}
