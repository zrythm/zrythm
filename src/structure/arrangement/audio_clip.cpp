// SPDX-FileCopyrightText: © 2018-2022, 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <utility>
#include <vector>

#include "dsp/file_audio_source.h"
#include "structure/arrangement/arranger_object_all.h"
#include "structure/arrangement/audio_function.h"
#include "utils/logger.h"
#include "utils/serialization.h"
#include "utils/units.h"

#include <au/math.hh>
#include <fmt/format.h>

namespace zrythm::structure::arrangement
{

namespace
{

/**
 * @brief Adds the built-in fade-in and fade-out of @p clip to @p fades.
 *
 * The fades lie at samples counted from the clip start. A clip without a
 * length has no built-in fades.
 */
void
add_builtin_fades (const AudioClip &clip, AudioClipFades &fades)
{
  const auto &tempo_map = clip.get_tempo_map ();
  const auto  clip_start_sample =
    tempo_map.tick_to_samples_rounded (clip.position ()->asTick ());
  const auto clip_length =
    clip.get_end_position_samples (true) - clip_start_sample;
  const auto builtin_fade_length =
    units::samples (AudioClip::BUILTIN_FADE_FRAMES);
  if (clip_length <= units::samples (0))
    return;
  fades.at_start.push_back (
    dsp::AudioFade{
      .start = units::samples (0),
      .end = min (clip_length, builtin_fade_length),
      .curve = dsp::CurveOptions{},
      .start_higher = false,
    });
  fades.at_end.push_back (
    dsp::AudioFade{
      .start = max (units::samples (0), clip_length - builtin_fade_length),
      .end = clip_length,
      .curve = dsp::CurveOptions{},
      .start_higher = true,
    });
}

/**
 * @brief Adds the fade-in and fade-out of the fade range of @p clip to @p
 * fades.
 *
 * The fades lie at samples counted from the clip start.
 */
void
add_user_fades (const AudioClip &clip, AudioClipFades &fades)
{
  auto * fade_range = clip.fadeRange ();
  if (fade_range == nullptr)
    return;
  const auto &tempo_map = clip.get_tempo_map ();
  const auto  clip_start_tick = clip.position ()->asTick ();
  const auto  clip_start_sample =
    tempo_map.tick_to_samples_rounded (clip_start_tick);
  const auto clip_end_sample = clip.get_end_position_samples (true);
  const auto clip_length = clip_end_sample - clip_start_sample;

  const auto fade_in_end =
    tempo_map.tick_to_samples_rounded (
      clip_start_tick
      + dsp::TimelineTick{ units::ticks (fade_range->fadeInLength ()->ticks ()) })
    - clip_start_sample;
  if (fade_in_end > units::samples (0))
    {
      fades.at_start.push_back (
        dsp::AudioFade{
          .start = units::samples (0),
          .end = fade_in_end,
          .curve =
            dsp::CurveOptions{
                              fade_range->fadeInCurveOpts ()->curviness (),
                              fade_range->fadeInCurveOpts ()->algorithm (),
                              },
          .start_higher = false,
      });
    }
  const auto fade_out_ticks =
    dsp::TimelineTick{ units::ticks (fade_range->fadeOutLength ()->ticks ()) };
  const auto clip_end_tick =
    clip.contentWarp ()->contentToTimeline (clip.length ()->asTick ());
  const auto fade_out_start_tick = clip_end_tick - fade_out_ticks;
  // The fade-out has the length of its ticks at the clip end. A fade-out that
  // starts before the timeline start has the sample length of its ticks from
  // the timeline start.
  const auto fade_out_length =
    fade_out_start_tick >= dsp::TimelineTick{ units::ticks (0.0) }
      ? clip_end_sample - tempo_map.tick_to_samples_rounded (fade_out_start_tick)
      : tempo_map.tick_to_samples_rounded (fade_out_ticks);
  if (fade_out_length > units::samples (0))
    {
      fades.at_end.push_back (
        dsp::AudioFade{
          .start = clip_length - fade_out_length,
          .end = clip_length,
          .curve =
            dsp::CurveOptions{
                              fade_range->fadeOutCurveOpts ()->curviness (),
                              fade_range->fadeOutCurveOpts ()->algorithm (),
                              },
          .start_higher = true,
      });
    }
}

} // namespace

AudioClip::AudioClip (
  const dsp::TempoMapWrapper &tempo_map_wrapper,
  utils::IObjectRegistry     &object_registry,
  QObject *                   parent) noexcept
    : Clip (Type::AudioClip, tempo_map_wrapper, parent),
      ArrangerObjectOwner (object_registry, *this)
{
  fade_range_ = utils::make_qobject_unique<ArrangerObjectFadeRange> (
    *position (), tempo_map_wrapper, this);
  QObject::connect (
    fadeRange (), &ArrangerObjectFadeRange::fadePropertiesChanged, this,
    &ArrangerObject::propertiesChanged);
  QObject::connect (
    this, &AudioClip::stretchAlgorithmChanged, this,
    &ArrangerObject::propertiesChanged);

  QObject::connect (
    ArrangerObjectOwner<AudioSourceObject>::get_model (),
    &ArrangerObjectListModel::contentChanged, this, [this] () {
      connect_source_signals ();
      Q_EMIT contentChanged ();
      emit_source_length_ticks_if_changed ();
    });
  QObject::connect (this, &AudioClip::renderedAudioChanged, this, [this] () {
    connect_source_signals ();
    emit_source_length_ticks_if_changed ();
  });
  QObject::connect (position (), &dsp::Position::positionChanged, this, [this] () {
    if (sourceBpm () <= 0.0)
      emit_source_length_ticks_if_changed ();
  });
  QObject::connect (
    &get_tempo_map_wrapper (), &dsp::TempoMapWrapper::tempoEventsChanged, this,
    [this] () {
      if (sourceBpm () <= 0.0)
        emit_source_length_ticks_if_changed ();
    });
  QObject::connect (
    &get_tempo_map_wrapper (), &dsp::TempoMapWrapper::sampleRateChanged, this,
    &AudioClip::emit_source_length_ticks_if_changed);
  QObject::connect (
    this, &AudioClip::sourceLengthTicksChanged, this,
    &AudioClip::sourceTimelineLengthTicksChanged);
  QObject::connect (
    contentWarp (), &dsp::ContentTimeWarp::mapChanged, this,
    &AudioClip::sourceTimelineLengthTicksChanged);

  // Reconfigure warp whenever the effective timebase changes.
  QObject::connect (
    timebaseProvider (), &dsp::TimebaseProvider::effectiveTimebaseChanged, this,
    [this] () { update_warp_configuration (); });
}

void
AudioClip::set_source (const ArrangerObjectUuidReference &source)
{
  clear_objects ();
  add_object (source);
  init_length_from_clip ();
  update_warp_configuration ();
}

std::span<const AudioFunction::Entry>
AudioClip::transform_entries () const
{
  return transform_entries_;
}

QList<AudioFunction::Entry>
AudioClip::audioTransformEntries () const
{
  QList<AudioFunction::Entry> entries;
  entries.reserve (static_cast<qsizetype> (transform_entries_.size ()));
  for (const auto &entry : transform_entries_)
    {
      entries.append (entry);
    }
  return entries;
}

void
AudioClip::set_transform_entries (std::vector<AudioFunction::Entry> entries)
{
  if (entries == transform_entries_)
    return;
  transform_entries_ = std::move (entries);
  Q_EMIT renderedAudioChanged ();
  Q_EMIT propertiesChanged ();
}

void
AudioClip::setStretchAlgorithm (dsp::StretchOptions::Algorithm a)
{
  if (algorithm_ != a)
    {
      algorithm_ = a;
      Q_EMIT stretchAlgorithmChanged (a);
    }
}

void
AudioClip::update_warp_configuration ()
{
  auto * warp = contentWarp ();
  if (warp == nullptr)
    return;

  units::bpm_t bpm{};
  const auto  &children = get_children_view ();
  if (!children.empty ())
    bpm = children.front ()->file_audio_source ().source_bpm ();

  // Musical timebase OR no source BPM: identity warp (clip follows project).
  // Absolute timebase with known BPM: source-anchored warp.
  if (
    timebaseProvider ()->effectiveTimebase () == dsp::Timebase::Musical
    || bpm <= units::bpm (0.))
    warp->configure_as_project (bpm);
  else
    warp->configure_as_source (bpm);
}

double
AudioClip::sourceBpm () const
{
  const auto &children = get_children_view ();
  if (children.empty ())
    return 0.;
  const auto * file_source =
    children.front ()->audio_source_ref ().get_object_as<dsp::FileAudioSource> ();
  return file_source != nullptr ? file_source->source_bpm ().in (units::bpm) : 0.;
}

units::bpm_t
effective_source_bpm (const AudioClip &clip, const dsp::FileAudioSource &source)
{
  const auto source_bpm = source.source_bpm ();
  return source_bpm > units::bpm (0.0)
           ? source_bpm
           : clip.get_tempo_map ().tempo_at_tick (
               units::ticks (static_cast<int64_t> (clip.position ()->ticks ())));
}

dsp::ContentTick
AudioClip::source_length_ticks () const
{
  const auto &children = get_children_view ();
  if (children.empty ())
    return dsp::ContentTick{ units::ticks (0.0) };
  const auto * file_source =
    children.front ()->audio_source_ref ().get_object_as<dsp::FileAudioSource> ();
  if (file_source == nullptr)
    return dsp::ContentTick{ units::ticks (0.0) };
  const auto num_frames = file_source->get_num_frames ();
  if (num_frames <= units::samples (0))
    return dsp::ContentTick{ units::ticks (0.0) };
  const auto sr = get_tempo_map ().get_sample_rate ();
  const auto bpm = effective_source_bpm (*this, *file_source);
  return dsp::ContentTick{
    ((units::precise_sample_t{ num_frames } / sr) * bpm).as (units::ticks)
  };
}

dsp::TimelineTick
AudioClip::source_timeline_length_ticks () const
{
  const auto content_ticks = source_length_ticks ();
  if (content_ticks <= dsp::ContentTick{})
    return dsp::TimelineTick{ units::ticks (0.0) };
  return contentWarp ()->contentToTimelineTicksRelative (content_ticks);
}

void
AudioClip::emit_source_length_ticks_if_changed ()
{
  const double current = source_length_ticks ().asDouble ();
  if (qFuzzyCompare (last_source_length_ticks_, current))
    return;
  last_source_length_ticks_ = current;
  Q_EMIT sourceLengthTicksChanged ();
}

void
AudioClip::connect_source_signals ()
{
  QObject::disconnect (source_samples_connection_);
  QObject::disconnect (source_appended_connection_);
  const auto children = get_children_view ();
  if (children.empty ())
    return;
  if (
    auto * file_source =
      children.front ()->audio_source_ref ().get_object_as<dsp::FileAudioSource> ())
    {
      source_samples_connection_ = QObject::connect (
        file_source, &dsp::FileAudioSource::samplesChanged, this,
        &AudioClip::emit_source_length_ticks_if_changed);
      source_appended_connection_ = QObject::connect (
        file_source, &dsp::FileAudioSource::framesAppended, this,
        [this] (units::sample_t) { emit_source_length_ticks_if_changed (); });
    }
}

void
AudioClip::init_length_from_clip ()
{
  z_return_if_fail (!get_children_view ().empty ());
  length ()->setTicks (source_length_ticks ().asDouble ());
}

void
init_from (
  AudioClip             &obj,
  const AudioClip       &other,
  utils::ObjectCloneType clone_type)
{
  obj.gain_.store (other.gain_.load ());
  obj.algorithm_ = other.algorithm_;
  obj.transform_entries_ = other.transform_entries_;
  init_from (
    static_cast<Clip &> (obj), static_cast<const Clip &> (other), clone_type);
  init_from (
    static_cast<ArrangerObjectOwner<AudioSourceObject> &> (obj),
    static_cast<const ArrangerObjectOwner<AudioSourceObject> &> (other),
    clone_type);
  if (obj.fade_range_ && other.fade_range_)
    init_from (*obj.fade_range_, *other.fade_range_, clone_type);
  obj.update_warp_configuration ();
}

void
to_json (nlohmann::json &j, const AudioClip &clip)
{
  to_json (j, static_cast<const Clip &> (clip));
  to_json (
    j, static_cast<const ArrangerObjectOwner<AudioSourceObject> &> (clip));
  j[AudioClip::kGainKey] = clip.gain_.load ();
  j[AudioClip::kAlgorithmKey] = clip.algorithm_;
  if (clip.fade_range_)
    to_json (j, *clip.fade_range_);
  if (!clip.transform_entries_.empty ())
    {
      auto entries_json = nlohmann::json::array ();
      for (const auto &entry : clip.transform_entries_)
        {
          nlohmann::json entry_json;
          AudioFunction::entry_to_json (entry_json, entry);
          entries_json.push_back (std::move (entry_json));
        }
      j[AudioClip::kTransformEntriesKey] = std::move (entries_json);
    }
}

void
from_json (const nlohmann::json &j, AudioClip &clip)
{
  from_json (j, static_cast<Clip &> (clip));
  from_json (j, static_cast<ArrangerObjectOwner<AudioSourceObject> &> (clip));
  float gain{};
  j.at (AudioClip::kGainKey).get_to (gain);
  clip.gain_.store (gain);
  if (j.contains (AudioClip::kAlgorithmKey))
    {
      j.at (AudioClip::kAlgorithmKey).get_to (clip.algorithm_);
    }
  if (j.contains (AudioClip::kTransformEntriesKey))
    {
      clip.transform_entries_.clear ();
      for (const auto &entry_json : j.at (AudioClip::kTransformEntriesKey))
        {
          AudioFunction::Entry entry;
          AudioFunction::entry_from_json (entry_json, entry);
          clip.transform_entries_.push_back (std::move (entry));
        }
    }
  if (clip.fade_range_)
    from_json (j, *clip.fade_range_);
  clip.update_warp_configuration ();
}

void
AudioClip::shift_all_children (dsp::ContentTick delta)
{
  ArrangerObjectOwner<AudioSourceObject>::add_ticks_to_children (delta);
}

std::optional<dsp::ContentTick>
AudioClip::first_child_position () const
{
  const auto &children =
    ArrangerObjectOwner<AudioSourceObject>::get_children_vector ();
  if (!children.empty ())
    return children.front ()
      .get_object_as<AudioSourceObject> ()
      ->position ()
      ->asTick ();
  return std::nullopt;
}

AudioClipFades
get_clip_fades (const AudioClip &clip, units::sample_t start_sample)
{
  AudioClipFades fades;
  add_builtin_fades (clip, fades);
  add_user_fades (clip, fades);

  // The fades move to the position the clip plays from.
  for (auto * const fades_at_one_end : { &fades.at_start, &fades.at_end })
    {
      for (auto &fade : *fades_at_one_end)
        {
          fade.start += start_sample;
          fade.end += start_sample;
        }
    }
  return fades;
}

std::vector<dsp::AudioFade>
get_user_fades (const AudioClip &clip)
{
  AudioClipFades fades;
  add_user_fades (clip, fades);
  auto user_fades = std::move (fades.at_start);
  user_fades.append_range (fades.at_end);
  return user_fades;
}

} // namespace zrythm::structure::arrangement
