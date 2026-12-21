// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "dsp/midi_port.h"
#include "dsp/port.h"
#include "frontends/gui/qquick/track_event_activity_provider.h"
#include "structure/tracks/channel.h"

namespace zrythm::frontends::gui::qquick
{

TrackEventActivityProvider::TrackEventActivityProvider (QObject * parent)
    : QObject (parent),
      note_provider_ (utils::make_qobject_unique<dsp::MidiActivityProvider> (this))
{
  QObject::connect (
    note_provider_.get (), &dsp::MidiActivityProvider::midiEventsReceived, this,
    [this] (dsp::MidiActivityProvider::MidiEventKinds kinds) {
      if (
        kinds
        & (dsp::MidiActivityProvider::MidiEventKind::NoteOn | dsp::MidiActivityProvider::MidiEventKind::NoteOff | dsp::MidiActivityProvider::MidiEventKind::AllNotesOff))
        {
          Q_EMIT eventReceived ();
        }
    });
}

TrackEventActivityProvider::~TrackEventActivityProvider () = default;

structure::tracks::Track *
TrackEventActivityProvider::track () const
{
  return track_;
}

void
TrackEventActivityProvider::setTrack (structure::tracks::Track * track)
{
  if (track_ == track)
    return;

  if (track_ != nullptr)
    {
      QObject::disconnect (track_, nullptr, this, nullptr);
    }

  track_ = track;

  if (track_ != nullptr)
    {
      QObject::connect (track_, &QObject::destroyed, this, [this] () {
        track_ = nullptr;
        rebind_sources ();
        Q_EMIT trackChanged ();
      });
    }

  rebind_sources ();
  Q_EMIT trackChanged ();
}

dsp::PortObservationManager *
TrackEventActivityProvider::portObservationManager () const
{
  return manager_;
}

void
TrackEventActivityProvider::setPortObservationManager (
  dsp::PortObservationManager * manager)
{
  if (manager_ == manager)
    return;

  if (manager_ != nullptr)
    {
      QObject::disconnect (manager_, nullptr, this, nullptr);
    }

  manager_ = manager;
  if (manager_ != nullptr)
    {
      QObject::connect (manager_, &QObject::destroyed, this, [this] () {
        manager_.clear ();
        rebind_sources ();
        Q_EMIT portObservationManagerChanged ();
      });
    }

  rebind_sources ();
  Q_EMIT portObservationManagerChanged ();
}

bool
TrackEventActivityProvider::hasEventSource () const
{
  return has_event_source_;
}

dsp::MidiActivityProvider *
TrackEventActivityProvider::midiActivityProvider () const
{
  return note_provider_.get ();
}

bool
TrackEventActivityProvider::active () const
{
  return active_;
}

void
TrackEventActivityProvider::setActive (bool active)
{
  if (active_ == active)
    return;
  active_ = active;
  note_provider_->setActive (active_);
  Q_EMIT activeChanged ();
}

void
TrackEventActivityProvider::rebind_sources ()
{
  // The post-MIDI-FX stream changes when the MIDI FX list changes
  auto * midi_fx_group =
    track_ != nullptr && track_->channel () != nullptr
      ? track_->channel ()->midiFx ()
      : nullptr;
  if (midi_fx_group_.data () != midi_fx_group)
    {
      if (midi_fx_group_ != nullptr)
        {
          QObject::disconnect (midi_fx_group_, nullptr, this, nullptr);
        }
      midi_fx_group_ = midi_fx_group;
      if (midi_fx_group_ != nullptr)
        {
          const auto rebind = [this] () { rebind_sources (); };
          QObject::connect (
            midi_fx_group_, &QAbstractItemModel::rowsInserted, this, rebind);
          QObject::connect (
            midi_fx_group_, &QAbstractItemModel::rowsRemoved, this, rebind);
          QObject::connect (
            midi_fx_group_, &QAbstractItemModel::modelReset, this, rebind);
        }
    }

  dsp::MidiPort * note_port = post_midi_fx_port ();
  note_provider_->setPort (note_port);
  note_provider_->setPortObservationManager (manager_);

  const bool has_source = note_port != nullptr;
  if (has_source != has_event_source_)
    {
      has_event_source_ = has_source;
      Q_EMIT hasEventSourceChanged ();
    }
}

dsp::MidiPort *
TrackEventActivityProvider::post_midi_fx_port () const
{
  if (track_ == nullptr)
    return nullptr;
  if (
    auto * channel = track_->channel ();
    channel != nullptr && channel->has_midi_input ())
    {
      const auto &midi_fx = channel->midiFx ()->get_plugins ();
      if (!midi_fx.empty ())
        {
          auto * plugin = midi_fx.back ().get ();
          for (const auto &ref : plugin->get_attached_output_ports ())
            {
              if (auto * port = qobject_cast<dsp::MidiPort *> (ref.get ()))
                return port;
            }
          return nullptr;
        }
    }
  return track_->trackProcessorMidiOut ();
}

} // namespace zrythm::frontends::gui::qquick
