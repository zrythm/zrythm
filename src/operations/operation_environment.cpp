// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <ranges>
#include <utility>

#include "dsp/port.h"
#include "structure/project/chord_pad_bank.h"
#include "structure/project/port_connections_manager.h"
#include "structure/tracks/channel_send.h"
#include "structure/tracks/channel_send_routing.h"
#include "structure/tracks/track.h"
#include "structure/tracks/track_collection.h"
#include "structure/tracks/track_factory.h"
#include "structure/tracks/track_routing.h"
#include "structure/tracks/tracklist.h"
#include "undo/undo_stack.h"
#include "utils/composite_object_registry.h"
#include "utils/enum_utils.h"
#include "utils/object_registry.h"
#include "utils/utf8_string.h"

#include "operations/operation_environment.h"
#include "operations/transaction_tracker.h"
#include <fmt/format.h>

namespace zrythm::operations
{

std::string_view
to_string (SelectionScope scope)
{
  switch (scope)
    {
    case SelectionScope::Timeline:
      return "timeline";
    case SelectionScope::MidiEditor:
      return "midi_editor";
    case SelectionScope::AutomationEditor:
      return "automation_editor";
    case SelectionScope::ChordEditor:
      return "chord_editor";
    case SelectionScope::AudioEditor:
      return "audio_editor";
    case SelectionScope::Track:
      return "track";
    case SelectionScope::Plugin:
      return "plugin";
    }
  std::unreachable ();
}

std::optional<SelectionScope>
selection_scope_from_string (std::string_view name)
{
  const auto scope =
    std::ranges::find (kSelectionScopes, name, [] (SelectionScope candidate) {
      return to_string (candidate);
    });
  if (scope == kSelectionScopes.end ())
    {
      return std::nullopt;
    }
  return *scope;
}

// A table indexed by the value of a scope needs every scope, at its
// own value
static_assert (
  kSelectionScopes.size () == magic_enum::enum_count<SelectionScope> ()
    && std::ranges::equal (
      kSelectionScopes,
      std::views::iota (std::size_t{ 0 }, kSelectionScopes.size ()),
      [] (SelectionScope scope, std::size_t index) {
        return static_cast<std::size_t> (scope) == index;
      }),
  "kSelectionScopes must hold every SelectionScope value, in the order of "
  "the values");

OperationEnvironment::OperationEnvironment (
  utils::CompositeObjectRegistry                &object_registry,
  utils::IObjectRegistry                        &project_object_registry,
  undo::UndoStack                               &undo_stack,
  structure::tracks::TrackCollection            &track_collection,
  structure::tracks::TrackFactory               &track_factory,
  structure::tracks::TrackRouting               &track_routing,
  structure::tracks::ChannelSendRouting         &channel_send_routing,
  structure::tracks::SingletonTracks            &singleton_tracks,
  structure::project::PortConnectionsManager    &port_connections_manager,
  structure::arrangement::ArrangerObjectFactory &arranger_object_factory,
  structure::arrangement::TempoObjectManager    &tempo_object_manager,
  dsp::TempoMapWrapper                          &tempo_map,
  structure::scenes::SceneList                  &scenes,
  dsp::Transport *                               transport,
  SessionHooks                                   hooks,
  ClipboardSupport                               clipboard,
  PluginSupport                                  plugins,
  structure::project::ChordPadBank *             chord_pad_bank)
    : object_registry_ (object_registry),
      project_object_registry_ (project_object_registry),
      undo_stack_ (undo_stack), track_collection_ (track_collection),
      track_factory_ (track_factory), track_routing_ (track_routing),
      channel_send_routing_ (channel_send_routing),
      singleton_tracks_ (singleton_tracks),
      port_connections_manager_ (port_connections_manager),
      arranger_object_factory_ (arranger_object_factory),
      tempo_object_manager_ (tempo_object_manager), tempo_map_ (tempo_map),
      scenes_ (scenes), transport_ (transport), hooks_ (std::move (hooks)),
      clipboard_ (std::move (clipboard)), plugins_ (std::move (plugins)),
      chord_pad_bank_ (chord_pad_bank),
      transactions_ (utils::make_qobject_unique<TransactionTracker> (undo_stack)),
      jobs_ (utils::make_qobject_unique<JobTracker> ())
{
  // A job that started in a reverted group drops its completion, so
  // its commands do not land after the revert
  QObject::connect (
    transactions_.get (), &TransactionTracker::reverted, jobs_.get (),
    [jobs = jobs_.get ()] (const QString &id) {
      jobs->drop_completions_of (utils::Utf8String::from_qstring (id).view ());
    });
}

utils::CompositeObjectRegistry &
OperationEnvironment::object_registry () const
{
  return object_registry_;
}

utils::IObjectRegistry &
OperationEnvironment::project_object_registry () const
{
  return project_object_registry_;
}

structure::arrangement::ArrangerObjectFactory &
OperationEnvironment::arranger_object_factory () const
{
  return arranger_object_factory_;
}

structure::arrangement::TempoObjectManager &
OperationEnvironment::tempo_object_manager () const
{
  return tempo_object_manager_;
}

dsp::TempoMapWrapper &
OperationEnvironment::tempo_map () const
{
  return tempo_map_;
}

structure::scenes::SceneList &
OperationEnvironment::scenes () const
{
  return scenes_;
}

undo::UndoStack &
OperationEnvironment::undo_stack () const
{
  return undo_stack_;
}

structure::tracks::TrackCollection &
OperationEnvironment::track_collection () const
{
  return track_collection_;
}

structure::tracks::TrackFactory &
OperationEnvironment::track_factory () const
{
  return track_factory_;
}

structure::tracks::TrackRouting &
OperationEnvironment::track_routing () const
{
  return track_routing_;
}

structure::tracks::ChannelSendRouting &
OperationEnvironment::channel_send_routing () const
{
  return channel_send_routing_;
}

structure::tracks::SingletonTracks &
OperationEnvironment::singleton_tracks () const
{
  return singleton_tracks_;
}

structure::project::PortConnectionsManager &
OperationEnvironment::port_connections_manager () const
{
  return port_connections_manager_;
}

JobTracker &
OperationEnvironment::jobs () const
{
  return *jobs_;
}

TransactionTracker &
OperationEnvironment::transactions () const
{
  return *transactions_;
}

dsp::Transport *
OperationEnvironment::transport () const
{
  return transport_;
}

services::Clipboard *
OperationEnvironment::clipboard () const
{
  return clipboard_.clipboard ();
}

structure::project::ProjectRegistry *
OperationEnvironment::project_registry () const
{
  return clipboard_.project_registry ();
}

const PluginSupport &
OperationEnvironment::plugins () const
{
  return plugins_;
}

structure::project::ChordPadBank *
OperationEnvironment::chord_pad_bank () const
{
  return chord_pad_bank_;
}

QString
OperationEnvironment::project_id () const
{
  return clipboard_.project_id_provider ()
           ? clipboard_.project_id_provider () ()
           : QString{};
}

std::expected<std::vector<ObjectRef>, utils::RefusalReason>
OperationEnvironment::selected_items (SelectionScope scope) const
{
  const auto &provider = hooks_.selection_provider;
  if (!provider)
    {
      return std::unexpected (
        utils::RefusalReason{
          utils::RefusalKind::Unavailable,
          utils::Utf8String::from_utf8_encoded_string (
            fmt::format (
              "this session has no views, so it holds no '{}' selection",
              to_string (scope))) });
    }
  return provider (scope);
}

const StatusMessageSink &
OperationEnvironment::status_message_sink () const
{
  return hooks_.status_message_sink;
}

const QuitRequest &
OperationEnvironment::quit_request () const
{
  return hooks_.quit_request;
}

const SaveRequest &
OperationEnvironment::save_request () const
{
  return hooks_.save_request;
}

const SaveAsRequest &
OperationEnvironment::save_as_request () const
{
  return hooks_.save_as_request;
}

const LoadRequest &
OperationEnvironment::load_request () const
{
  return hooks_.load_request;
}

const ScriptRunRequest &
OperationEnvironment::script_run_request () const
{
  return hooks_.script_run_request;
}

const ScriptCheckRequest &
OperationEnvironment::script_check_request () const
{
  return hooks_.script_check_request;
}

std::optional<utils::RefusalReason>
OperationEnvironment::send_destination_refusal_reason (
  const structure::tracks::ChannelSend &send,
  const dsp::Port                      &destination) const
{
  if (!hooks_.send_connectivity_query)
    {
      return std::nullopt;
    }
  return hooks_.send_connectivity_query (send, destination);
}

std::optional<utils::RefusalReason>
OperationEnvironment::port_wiring_refusal_reason (
  const dsp::Port &src,
  const dsp::Port &dest) const
{
  if (!hooks_.port_connectivity_query)
    {
      return std::nullopt;
    }
  return hooks_.port_connectivity_query (src, dest);
}

structure::tracks::Track *
OperationEnvironment::find_track (const QUuid &uuid) const
{
  const auto track_id = structure::tracks::Track::Uuid (uuid);
  if (!track_collection_.contains (track_id))
    {
      return nullptr;
    }
  return track_collection_.track_ref_at_id (track_id).get ();
}

} // namespace zrythm::operations
