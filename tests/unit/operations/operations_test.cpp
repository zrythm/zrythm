// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "commands/add_track_command.h"
#include "commands/rename_track_command.h"
#include "dsp/audio_pool.h"
#include "dsp/content_time_warp.h"
#include "dsp/curve.h"
#include "dsp/cv_port.h"
#include "dsp/fader.h"
#include "dsp/midi_port.h"
#include "dsp/parameter.h"
#include "dsp/tempo_map_qml_adapter.h"
#include "dsp/tick_types.h"
#include "dsp/timebase.h"
#include "dsp/transport.h"
#include "plugins/plugin.h"
#include "plugins/plugin_catalog.h"
#include "plugins/plugin_descriptor.h"
#include "plugins/plugin_factory.h"
#include "plugins/plugin_group.h"
#include "plugins/plugin_protocol.h"
#include "structure/project/port_connections_manager.h"
#include "structure/project/project_directory.h"
#include "structure/project/project_path_provider.h"
#include "structure/scenes/scene.h"
#include "structure/tracks/audio_group_track.h"
#include "structure/tracks/audio_track.h"
#include "structure/tracks/automation_tracklist.h"
#include "structure/tracks/channel.h"
#include "structure/tracks/channel_send_routing.h"
#include "structure/tracks/chord_track.h"
#include "structure/tracks/folder_track.h"
#include "structure/tracks/marker_track.h"
#include "structure/tracks/midi_group_track.h"
#include "structure/tracks/midi_track.h"
#include "structure/tracks/track.h"
#include "structure/tracks/track_collection.h"
#include "structure/tracks/track_factory.h"
#include "structure/tracks/track_lane.h"
#include "structure/tracks/track_routing.h"
#include "structure/tracks/tracklist.h"
#include "undo/undo_stack.h"
#include "utils/audio.h"
#include "utils/composite_object_registry.h"
#include "utils/io_utils.h"
#include "utils/logger.h"
#include "utils/main_thread_dispatcher.h"
#include "utils/object_registry.h"
#include "utils/registry_utils.h"
#include "utils/units.h"
#include "utils/utf8_string.h"
#include "utils/uuid_reference.h"

#include <QByteArray>
#include <QDir>
#include <QPromise>
#include <QString>
#include <QTemporaryDir>
#include <QTest>

#include "helpers/arranger_object_parts.h"
#include "helpers/job_helpers.h"
#include "helpers/mock_plugin_host_window.h"
#include "helpers/ramp_audio_source.h"
#include "helpers/scoped_qcoreapplication.h"
#include "helpers/scoped_working_directory.h"
#include "helpers/sidechain_test_plugin.h"
#include "helpers/test_plugin_factory.h"

#include "operations/app_operations.h"
#include "operations/arranger_object_operations.h"
#include "operations/arranger_object_queries.h"
#include "operations/arranger_operations.h"
#include "operations/builtin_operations.h"
#include "operations/job.h"
#include "operations/job_operations.h"
#include "operations/operation.h"
#include "operations/operation_dispatcher.h"
#include "operations/operation_environment.h"
#include "operations/operation_registry.h"
#include "operations/operation_report_json.h"
#include "operations/pagination.h"
#include "operations/port_connection_operations.h"
#include "operations/project_operations.h"
#include "operations/track_operations.h"
#include "operations/transaction_operations.h"
#include "operations/transaction_tracker.h"
#include "operations_test_helpers.h"
#include <gtest/gtest.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <nlohmann/json.hpp>

namespace zrythm::operations
{

namespace
{

/**
 * A temporary directory, with an empty project file in it unless a
 * test asks for none.
 */
struct ProjectDirectory
{
  explicit ProjectDirectory (bool with_project_file = true)
      : dir (utils::io::make_tmp_dir ()),
        path (utils::Utf8String::from_qstring (dir->path ()).to_path ())
  {
    if (with_project_file)
      {
        std::ofstream file (project_file ());
      }
  }

  /** The path of the project file of the directory. */
  [[nodiscard]] std::filesystem::path project_file () const
  {
    return path
           / structure::project::ProjectPathProvider::get_path (
             structure::project::ProjectPathProvider::ProjectPath::ProjectFile);
  }

  std::unique_ptr<QTemporaryDir> dir;
  std::filesystem::path          path;
};

} // namespace

class OperationsTest
    : public ::testing::Test,
      public test_helpers::ScopedQCoreApplication
{
protected:
  void SetUp () override
  {
    save_promise_.start ();
    singleton_tracks_ = std::make_unique<structure::tracks::SingletonTracks> ();
    track_collection_ =
      std::make_unique<structure::tracks::TrackCollection> (registry_);
    track_routing_ =
      std::make_unique<structure::tracks::TrackRouting> (registry_);
    channel_send_routing_ = std::make_unique<
      structure::tracks::ChannelSendRouting> (*track_collection_);

    structure::tracks::FinalTrackDependencies factory_deps{
      tempo_map_wrapper_,
      registry_,
      {},
      registry_,
    };
    track_factory_ = std::make_unique<structure::tracks::TrackFactory> (
      [factory_deps] () -> structure::tracks::FinalTrackDependencies {
        return factory_deps;
      });

    undo_stack_ =
      std::make_unique<undo::UndoStack> ([this] (auto callback, auto) {
        ++engine_request_count_;
        if (
          drop_push_requests_from_ == 0
          || engine_request_count_ < drop_push_requests_from_)
          {
            callback ();
          }
      });

    for (
      const auto type :
      { structure::tracks::Track::Type::Master,
        structure::tracks::Track::Type::Chord,
        structure::tracks::Track::Type::Marker })
      {
        auto ref = track_factory_->create_empty_track (type);
        switch (type)
          {
          case structure::tracks::Track::Type::Master:
            singleton_tracks_->setMasterTrack (
              ref.get_object_as<structure::tracks::MasterTrack> ());
            break;
          case structure::tracks::Track::Type::Chord:
            singleton_tracks_->setChordTrack (
              ref.get_object_as<structure::tracks::ChordTrack> ());
            break;
          case structure::tracks::Track::Type::Marker:
            singleton_tracks_->setMarkerTrack (
              ref.get_object_as<structure::tracks::MarkerTrack> ());
            break;
          default:
            break;
          }
        track_collection_->add_track (ref);
      }

    transport_config_ = {
      .return_to_cue_on_pause_ = [this] { return return_to_cue_on_pause_; },
      .metronome_countin_bars_ = [this] { return metronome_countin_bars_; },
      .recording_preroll_bars_ = [this] { return recording_preroll_bars_; },
    };
    transport_ =
      std::make_unique<dsp::Transport> (tempo_map_wrapper_, transport_config_);

    port_connections_manager_ =
      std::make_unique<structure::project::PortConnectionsManager> ();
    arranger_parts_ = std::make_unique<test_helpers::ArrangerObjectParts> (
      tempo_map_wrapper_, registry_, *track_collection_);
    plugin_catalog_ =
      utils::make_qobject_unique<plugins::discovery::PluginCatalog> ();
    environment_ = make_environment (
      transport_.get (),
      SessionHooks{
        .selection_provider =
          [this] (SelectionScope scope) { return selected (scope); },
        .status_message_sink =
          [this] (const utils::Utf8String &message) {
            notified_messages_.push_back (message);
          },
        .quit_request = [this] { ++quit_request_count_; },
        .save_request =
          [this] () -> std::expected<SaveStart, utils::RefusalReason> {
          ++save_request_count_;
          if (save_refusal_)
            {
              return std::unexpected (*save_refusal_);
            }
          return SaveStart{
            .directory = "/projects/saved", .end = save_promise_.future ()
          };
        },
        .save_as_request =
          [this] (
            const std::filesystem::path &directory, bool overwrite_existing_project)
          -> std::expected<SaveStart, utils::RefusalReason> {
          ++save_as_request_count_;
          save_as_directory_ = directory;
          overwrite_existing_ = overwrite_existing_project;
          if (save_as_refusal_)
            {
              return std::unexpected (*save_as_refusal_);
            }
          return SaveStart{
            .directory = directory, .end = save_promise_.future ()
          };
        },
        .load_request =
          [this] (
            const std::filesystem::path &project_dir, bool discard_unsaved_changes)
          -> std::expected<void, utils::RefusalReason> {
          ++load_request_count_;
          loaded_dir_ = project_dir;
          discard_unsaved_changes_ = discard_unsaved_changes;
          if (load_refusal_)
            {
              return std::unexpected (*load_refusal_);
            }
          return {};
        },
      });

    register_builtin_operations (operation_registry_);
  }

  /** Adds a track directly through the factory and returns it. */
  structure::tracks::Track * add_audio_track_directly ()
  {
    auto ref =
      track_factory_->create_empty_track<structure::tracks::AudioTrack> ();
    auto * track = ref.get ();
    track_collection_->add_track (ref);
    return track;
  }

  /**
   * Adds a scene to the clip launcher and returns the clip slot the
   * scene holds for @p track.
   */
  structure::scenes::ClipSlot *
  add_clip_slot_for (structure::tracks::Track &track)
  {
    auto * scene = arranger_parts_->clip_launcher ().addScene ();
    return scene->clipSlots ()->clipSlotForTrack (&track);
  }

  /** Registers a standalone CV port owned by the fixture registry. */
  dsp::CVPort * add_cv_port (utils::Utf8String label, dsp::PortFlow flow)
  {
    auto ref =
      utils::create_object<dsp::CVPort> (registry_, std::move (label), flow);
    // the fixture holds the registry reference so the port outlives the
    // test body
    port_refs_.push_back (ref.as_untyped ());
    return ref.get ();
  }

  /** Registers a processor parameter owned by the fixture registry. */
  dsp::ProcessorParameter * add_parameter (const char8_t * unique_id)
  {
    auto ref = utils::create_object<dsp::ProcessorParameter> (
      registry_, registry_, dsp::ProcessorParameter::UniqueId (unique_id),
      dsp::ParameterRange (
        dsp::ParameterRange::Type::Linear, 0.f, 1.f, 0.f, 0.5f),
      utils::Utf8String{ unique_id });
    parameter_refs_.push_back (ref.as_untyped ());
    return ref.get ();
  }

  /** Adds a marker of @p type to the marker track and returns it. */
  structure::arrangement::Marker *
  add_marker_of_type (structure::arrangement::Marker::MarkerType type)
  {
    auto ref = utils::create_object<structure::arrangement::Marker> (
      registry_, tempo_map_wrapper_, type);
    singleton_tracks_->markerTrack ()->structure::arrangement::
      ArrangerObjectOwner<structure::arrangement::Marker>::add_object (ref);
    marker_refs_.push_back (std::move (ref));
    return marker_refs_.back ().get_object_as<structure::arrangement::Marker> ();
  }

  static std::string uuid_of (const structure::tracks::Track &track)
  {
    return std::string (
      utils::Utf8String::from_qstring (
        type_safe::get (track.get_uuid ()).toString (QUuid::WithoutBraces))
        .view ());
  }

  static std::string uuid_of (const dsp::Port &port)
  {
    return std::string (
      utils::Utf8String::from_qstring (
        port.raw_uuid ().toString (QUuid::WithoutBraces))
        .view ());
  }

  static std::string uuid_of (const dsp::ProcessorParameter &parameter)
  {
    return std::string (
      utils::Utf8String::from_qstring (
        type_safe::get (parameter.get_uuid ()).toString (QUuid::WithoutBraces))
        .view ());
  }

  /**
   * The selection of @p scope as the session's views report it. A test
   * fills it.
   */
  std::vector<ObjectRef> &selected (SelectionScope scope)
  {
    return selection_[static_cast<std::size_t> (scope)];
  }

  /**
   * Replaces the environment with one that has no views and no way to
   * show messages.
   */
  void use_environment_without_session_hooks ()
  {
    environment_ = make_environment (transport_.get ());
  }

  /**
   * Replaces the environment with one without a transport.
   */
  void use_environment_without_transport ()
  {
    environment_ = make_environment ();
  }

  /**
   * An environment over the parts of this fixture, with @p transport
   * and @p hooks. Its singleton tracks are @p singletons, or those of
   * this fixture when @p singletons is null. The environment reaches
   * the plugin catalog of the fixture when @p with_plugin_catalog is
   * true.
   */
  std::unique_ptr<OperationEnvironment> make_environment (
    dsp::Transport *                     transport = nullptr,
    SessionHooks                         hooks = {},
    structure::tracks::SingletonTracks * singletons = nullptr,
    bool                                 with_plugin_catalog = true)
  {
    return make_environment_with (
      transport, std::move (hooks), singletons,
      with_plugin_catalog ? PluginSupport{ *plugin_catalog_ } : PluginSupport{});
  }

  /** An environment over the parts of this fixture with @p plugins as
   * its plugin support. */
  std::unique_ptr<OperationEnvironment> make_environment_with (
    dsp::Transport *                     transport,
    SessionHooks                         hooks,
    structure::tracks::SingletonTracks * singletons,
    PluginSupport                        plugins)
  {
    return std::make_unique<OperationEnvironment> (
      composite_registry_, registry_, *undo_stack_, *track_collection_,
      *track_factory_, *track_routing_, *channel_send_routing_,
      singletons != nullptr ? *singletons : *singleton_tracks_,
      *port_connections_manager_, arranger_parts_->arranger_object_factory (),
      arranger_parts_->tempo_object_manager (), tempo_map_wrapper_,
      arranger_parts_->scenes (), transport, std::move (hooks),
      ClipboardSupport{}, std::move (plugins));
  }

  /**
   * Replaces the environment with one that instantiates plugins: it
   * reaches a plugin factory and the rack of the modulators that belong
   * to no track. The factory keeps the creation of a plugin that a JUCE
   * format hosts pending until the test ends it.
   */
  void use_plugin_factory ()
  {
    global_modulators_ = std::make_unique<plugins::PluginGroup> (
      registry_, registry_, plugins::PluginGroup::DeviceGroupType::CV,
      plugins::PluginGroup::ProcessingTypeHint::Custom);
    plugin_factory_ = std::make_unique<test_helpers::TestPluginFactory> (
      registry_, *plugin_catalog_, main_dispatcher_,
      test_helpers::make_mock_plugin_host_window_factory (
        std::make_shared<test_helpers::MockPluginHostWindowState> ()));
    environment_ = make_environment_with (
      nullptr, SessionHooks{}, nullptr,
      PluginSupport{ *plugin_catalog_, *plugin_factory_, *global_modulators_ });
  }

  /** Adds an audio bus through track.add and returns its UUID string. */
  std::string add_audio_bus ()
  {
    const auto report = dispatch (
      {
        "track", "add"
    },
      { { "type", "AudioBus" } });
    EXPECT_TRUE (report.applied ()) << report.message;
    return report.result.at ("track").get<std::string> ();
  }

  /**
   * Adds the bundled plugin with the identifier @p unique_id through
   * plugin.add, to the track with the UUID string @p track_uuid or to
   * no track when it is empty, and returns the UUID string of the
   * plugin.
   */
  std::string add_plugin (std::string unique_id, std::string track_uuid = {})
  {
    nlohmann::json args{
      { "descriptor",
       { { "protocol", "Internal" }, { "unique_id", std::move (unique_id) } } }
    };
    if (!track_uuid.empty ())
      {
        args["track"] = std::move (track_uuid);
      }
    const auto report = dispatch ({ "plugin", "add" }, std::move (args));
    EXPECT_TRUE (report.applied ()) << report.message;
    return report.result.at ("plugin").get<std::string> ();
  }

  /**
   * Dispatches @p id. An operation that requires an expected revision
   * gets the current one when @p options carries none.
   */
  OperationReport dispatch (
    OperationId            id,
    nlohmann::json         args = nlohmann::json::object (),
    const DispatchOptions &options = {})
  {
    const auto * op = operation_registry_.find (id);
    if (
      !options.expected_revision.has_value () && op != nullptr
      && op->requires_expected_revision ())
      {
        auto with_revision = options;
        with_revision.expected_revision = undo_stack_->revision ();
        return operation_registry_.dispatch (
          id, args, *environment_, with_revision);
      }
    return operation_registry_.dispatch (id, args, *environment_, options);
  }

  /**
   * Begins a transaction named @p label as @p caller and returns its
   * id, or an empty id when the begin was refused.
   */
  std::string begin_transaction_as (
    const CallerId  &caller,
    std::string_view label = "Batch rename")
  {
    const auto report = dispatch (
      kTransactionBeginId,
      {
        { "label", std::string (label) }
    },
      DispatchOptions{ .caller = caller });
    EXPECT_TRUE (report.applied ()) << report.message;
    return report.applied () ? report.result.at ("id").get<std::string> () : "";
  }

  /** Renames @p track to @p name as @p caller, with the current
   * revision. */
  OperationReport rename_as (
    const structure::tracks::Track &track,
    std::string_view                name,
    const std::optional<CallerId>  &caller = std::nullopt)
  {
    return dispatch (
      OperationId{
        "track", "set_name"
    },
      { { "track", uuid_of (track) }, { "new_name", std::string (name) } },
      DispatchOptions{ .caller = caller });
  }

  dsp::TempoMap         tempo_map_{ units::sample_rate (44100.0) };
  dsp::TempoMapWrapper  tempo_map_wrapper_{ tempo_map_ };
  utils::ObjectRegistry registry_;
  utils::ObjectRegistry app_registry_;
  utils::CompositeObjectRegistry composite_registry_{ registry_, app_registry_ };

  std::unique_ptr<structure::tracks::SingletonTracks>    singleton_tracks_;
  std::unique_ptr<structure::tracks::TrackCollection>    track_collection_;
  std::unique_ptr<structure::tracks::TrackRouting>       track_routing_;
  std::unique_ptr<structure::tracks::ChannelSendRouting> channel_send_routing_;
  std::unique_ptr<structure::tracks::TrackFactory>       track_factory_;
  std::unique_ptr<structure::project::PortConnectionsManager>
                                   port_connections_manager_;
  std::unique_ptr<undo::UndoStack> undo_stack_;

  /** The plugins installed in the session of the fixture; a test adds
   * the ones it needs. */
  utils::QObjectUniquePtr<plugins::discovery::PluginCatalog> plugin_catalog_;

  QObject                            dispatcher_context_;
  utils::MainThreadClosureDispatcher main_dispatcher_{
    dispatcher_context_, std::chrono::milliseconds{ 10 }
  };
  /** The rack of the modulators that belong to no track. */
  std::unique_ptr<plugins::PluginGroup> global_modulators_;
  /** The factory of the environment use_plugin_factory() makes. */
  std::unique_ptr<test_helpers::TestPluginFactory> plugin_factory_;

  /** The transport settings of the fixture; a test sets them before a call. */
  int  metronome_countin_bars_ = 0;
  int  recording_preroll_bars_ = 0;
  bool return_to_cue_on_pause_ = false;

  dsp::Transport::ConfigProvider                     transport_config_;
  std::unique_ptr<dsp::Transport>                    transport_;
  std::unique_ptr<test_helpers::ArrangerObjectParts> arranger_parts_;
  std::unique_ptr<OperationEnvironment>              environment_;
  OperationRegistry                                  operation_registry_;
  std::vector<utils::UuidReference>                  port_refs_;
  std::vector<utils::UuidReference>                  parameter_refs_;
  std::vector<structure::arrangement::ArrangerObjectUuidReference> marker_refs_;
  std::array<std::vector<ObjectRef>, kSelectionScopes.size ()>     selection_;
  std::vector<utils::Utf8String> notified_messages_;

  /** Number of times the fixture's host was asked to quit. */
  int quit_request_count_ = 0;

  /** Number of times the fixture's session was asked to save. */
  int save_request_count_ = 0;

  /** The refusal the save request answers, when a test sets it. */
  std::optional<utils::RefusalReason> save_refusal_;

  /**
   * The work of the saves the fixture starts: it runs until a test
   * ends it.
   */
  QPromise<QString> save_promise_;

  /** Number of times the fixture's session was asked to save to
   * another directory. */
  int save_as_request_count_ = 0;

  /** The directory and the flag of the last Save As request. */
  std::filesystem::path save_as_directory_;
  bool                  overwrite_existing_ = false;

  /** The refusal the Save As request answers, when a test sets it. */
  std::optional<utils::RefusalReason> save_as_refusal_;

  /** Number of times the fixture's session was asked to load. */
  int load_request_count_ = 0;

  /** The directory and the flag of the last load request. */
  std::filesystem::path loaded_dir_;
  bool                  discard_unsaved_changes_ = false;

  /** The refusal the load request answers, when a test sets it. */
  std::optional<utils::RefusalReason> load_refusal_;

  /**
   * The fixture's undo stack drops engine requests from this request
   * number onward (1 drops every request); 0 accepts every request.
   */
  int drop_push_requests_from_ = 0;

  /** Number of engine requests the fixture's undo stack has received. */
  int engine_request_count_ = 0;
};

// ============================================================================
// Registry shape
// ============================================================================

TEST_F (OperationsTest, BuiltinOperationsAreRegistered)
{
  const auto expected = std::vector<OperationId>{
    { "track",       "set_name"                  },
    { "track",       "set_color"                 },
    { "track",       "unset_color"               },
    { "track",       "set_comment"               },
    { "track",       "set_timebase"              },
    { "track",       "route"                     },
    { "track",       "unroute"                   },
    { "track",       "move"                      },
    { "track",       "remove"                    },
    { "track",       "remove_lane"               },
    { "track",       "unsolo_all"                },
    { "track",       "unmute_all"                },
    { "track",       "unlisten_all"              },
    { "track",       "copy"                      },
    { "track",       "cut"                       },
    { "track",       "paste"                     },
    { "track",       "duplicate"                 },
    { "track",       "add_send"                  },
    { "track",       "remove_send"               },
    { "track",       "set_send_prefader"         },
    { "track",       "set_send_target_track"     },
    { "track",       "set_send_target_port"      },
    { "track",       "clear_send_target"         },
    { "track",       "add"                       },
    { "track",       "list"                      },
    { "track",       "get"                       },
    { "marker",      "add"                       },
    { "marker",      "list"                      },
    { "tempo",       "add"                       },
    { "tempo",       "add_time_signature"        },
    { "tempo",       "set_base_bpm"              },
    { "tempo",       "set_base_time_signature"   },
    { "tempo",       "set_tempo"                 },
    { "tempo",       "set_curve"                 },
    { "tempo",       "set_time_signature"        },
    { "tempo",       "list"                      },
    { "clip",        "add_midi"                  },
    { "clip",        "add_audio"                 },
    { "clip",        "add_chord"                 },
    { "clip",        "add_automation"            },
    { "clip",        "split_contents"            },
    { "clip",        "paste_contents"            },
    { "clip",        "set_fade_curve"            },
    { "clip",        "get"                       },
    { "scale",       "add"                       },
    { "scale",       "list"                      },
    { "scale",       "set"                       },
    { "note",        "add"                       },
    { "automation",  "add_point"                 },
    { "automation",  "set_curve"                 },
    { "chord",       "add"                       },
    { "chord",       "set_descriptor"            },
    { "midi",        "add_control_event"         },
    { "arranger",    "remove"                    },
    { "arranger",    "split"                     },
    { "arranger",    "split_timeline"            },
    { "arranger",    "duplicate"                 },
    { "arranger",    "copy"                      },
    { "arranger",    "cut"                       },
    { "arranger",    "paste"                     },
    { "clipboard",   "get"                       },
    { "transport",   "play"                      },
    { "transport",   "pause"                     },
    { "transport",   "set_playhead_position"     },
    { "port",        "connect"                   },
    { "port",        "disconnect"                },
    { "port",        "set_connection_multiplier" },
    { "port",        "set_connection_enabled"    },
    { "parameter",   "set_value"                 },
    { "parameter",   "set_value_live"            },
    { "plugin",      "list"                      },
    { "plugin",      "get"                       },
    { "plugin",      "add"                       },
    { "plugin",      "remove"                    },
    { "plugin",      "move"                      },
    { "plugin",      "copy"                      },
    { "plugin",      "cut"                       },
    { "plugin",      "paste"                     },
    { "plugin",      "duplicate"                 },
    { "plugin",      "replace"                   },
    { "modulator",   "list"                      },
    { "history",     "undo"                      },
    { "history",     "redo"                      },
    { "transaction", "begin"                     },
    { "transaction", "commit"                    },
    { "transaction", "abort"                     },
    { "app",         "log"                       },
    { "app",         "notify"                    },
    { "app",         "check_script"              },
    { "app",         "run_script"                },
    { "app",         "quit"                      },
    { "selection",   "get"                       },
    { "project",     "save"                      },
    { "project",     "save_as"                   },
    { "project",     "load"                      },
    { "job",         "get"                       },
    { "job",         "list"                      },
  };
  for (const auto &id : expected)
    {
      EXPECT_NE (operation_registry_.find (id), nullptr)
        << "missing operation " << id.to_string ();
    }
}

TEST_F (OperationsTest, OperationIdsFollowTheNamingRules)
{
  ASSERT_FALSE (operation_registry_.operations ().empty ());
  for (const auto &op : operation_registry_.operations ())
    {
      const auto broken_rule = check_operation_id (op.id ());
      EXPECT_FALSE (broken_rule.has_value ())
        << op.id ().to_string () << ": " << broken_rule.value_or ("");
    }
}

TEST_F (OperationsTest, CheckOperationIdReportsTheBrokenRule)
{
  const auto valid = std::vector<OperationId>{
    { "track",     "set_name"       },
    { "parameter", "set_value_live" },
    { "midi2",     "go"             },
    { "track",     "list"           },
  };
  for (const auto &id : valid)
    {
      EXPECT_FALSE (check_operation_id (id).has_value ()) << id.to_string ();
    }

  const auto invalid = std::vector<OperationId>{
    { "",          "set_name"  },
    { "Track",     "set_name"  },
    { "track_set", "name"      },
    { "2track",    "set_name"  },
    { "track",     ""          },
    { "track",     "Set_name"  },
    { "track",     "set-name"  },
    { "track",     "set.name"  },
    { "track",     "set name"  },
    { "track",     "_set_name" },
    { "track",     "2set_name" },
  };
  for (const auto &id : invalid)
    {
      EXPECT_TRUE (check_operation_id (id).has_value ()) << id.to_string ();
    }
}

TEST_F (OperationsTest, CheckParameterNamesReportsTheBrokenRule)
{
  const auto valid = std::vector<std::vector<std::string_view>>{
    {},
    { "track" },
    { "track", "new_name" },
    { "revision", "expected" },
    { "is_prefader", "target_port" },
    { "a1" },
  };
  for (const auto &names : valid)
    {
      EXPECT_FALSE (check_parameter_names (names).has_value ())
        << testing::PrintToString (names);
    }

  const auto invalid = std::vector<std::vector<std::string_view>>{
    { "expected_revision" },
    { "track", "expected_revision" },
    { "expected_revision", "track" },
    { "track", "track" },
    { "track", "name", "track" },
    { "" },
    { "track", "" },
    { "New Name" },
    { "newName" },
    { "new-name" },
    { "_track" },
    { "1track" },
  };
  for (const auto &names : invalid)
    {
      EXPECT_TRUE (check_parameter_names (names).has_value ())
        << testing::PrintToString (names);
    }
}

TEST_F (OperationsTest, RegistrationIgnoresAnInvalidId)
{
  const auto        count_before = operation_registry_.operations ().size ();
  const OperationId invalid_id{ "track_set", "list" };
  operation_registry_.register_operation (Operation (TypedOperation (
    OperationKind::Query, invalid_id, "Lists tracks under a broken id",
    std::array<ParamSpec, 1>{ { { "name", "A name" } } }, "Returns nothing.",
    [] (OperationContext &ctx, StringParam<1, 128>) -> OperationReport {
      return ctx.applied ();
    })));

  EXPECT_EQ (operation_registry_.find (invalid_id), nullptr);
  EXPECT_EQ (operation_registry_.operations ().size (), count_before);
}

TEST_F (OperationsTest, DuplicateRegistrationKeepsTheFirstOperation)
{
  const auto * original = operation_registry_.find ({ "track", "set_name" });
  ASSERT_NE (original, nullptr);
  const auto count_before = operation_registry_.operations ().size ();

  operation_registry_.register_operation (*original);

  EXPECT_EQ (operation_registry_.find ({ "track", "set_name" }), original);
  EXPECT_EQ (operation_registry_.operations ().size (), count_before);
}

TEST_F (OperationsTest, RegistrationIgnoresAReservedParameterName)
{
  const auto count_before = operation_registry_.operations ().size ();
  const auto register_with_parameters =
    [&] (OperationKind kind, OperationId id, std::array<ParamSpec, 2> specs) {
      operation_registry_.register_operation (Operation (TypedOperation (
        kind, id, "An operation with two parameters", specs, "Returns nothing.",
        [] (OperationContext &ctx, StringParam<1, 128>, StringParam<1, 128>)
          -> OperationReport { return ctx.applied (); })));
    };
  const OperationId query_id{ "track", "revision_query" };
  const OperationId edit_id{ "track", "revision_edit" };
  const OperationId control_id{ "track", "revision_control" };

  register_with_parameters (
    OperationKind::Query, query_id,
    {
      { { "expected_revision", "A revision" }, { "track", "A track" } }
  });
  register_with_parameters (
    OperationKind::Edit, edit_id,
    {
      { { "track", "A track" }, { "expected_revision", "A revision" } }
  });
  register_with_parameters (
    OperationKind::Control, control_id,
    {
      { { "expected_revision", "A revision" }, { "track", "A track" } }
  });

  EXPECT_EQ (operation_registry_.find (query_id), nullptr);
  EXPECT_EQ (operation_registry_.find (edit_id), nullptr);
  EXPECT_EQ (operation_registry_.find (control_id), nullptr);
  EXPECT_EQ (operation_registry_.operations ().size (), count_before);

  register_with_parameters (
    OperationKind::Query, query_id,
    {
      { { "revision", "A revision" }, { "track", "A track" } }
  });
  EXPECT_NE (operation_registry_.find (query_id), nullptr);
}

TEST_F (OperationsTest, RegistrationIgnoresARepeatedParameterName)
{
  const auto        count_before = operation_registry_.operations ().size ();
  const OperationId id{ "track", "rename_twice" };
  operation_registry_.register_operation (Operation (TypedOperation (
    OperationKind::Edit, id, "An operation with two parameters",
    std::array<ParamSpec, 2>{
      { { "track", "A track" }, { "track", "A track" } }
  },
    "Returns nothing.",
    [] (OperationContext &ctx, StringParam<1, 128>, StringParam<1, 128>)
      -> OperationReport { return ctx.applied (); })));

  EXPECT_EQ (operation_registry_.find (id), nullptr);
  EXPECT_EQ (operation_registry_.operations ().size (), count_before);
}

TEST_F (OperationsTest, RegistrationIgnoresAParameterNameThatIsNotSnakeCase)
{
  const auto count_before = operation_registry_.operations ().size ();
  const auto register_with_parameter_name =
    [&] (OperationId id, std::string_view parameter_name) {
      operation_registry_.register_operation (Operation (TypedOperation (
        OperationKind::Query, id, "An operation with one parameter",
        std::array<ParamSpec, 1>{ { { parameter_name, "A parameter" } } },
        "Returns nothing.",
        [] (OperationContext &ctx, StringParam<1, 128>) -> OperationReport {
          return ctx.applied ();
        })));
    };
  const OperationId empty_id{ "track", "empty_name" };
  const OperationId camel_id{ "track", "camel_name" };
  register_with_parameter_name (empty_id, "");
  register_with_parameter_name (camel_id, "newName");

  EXPECT_EQ (operation_registry_.find (empty_id), nullptr);
  EXPECT_EQ (operation_registry_.find (camel_id), nullptr);
  EXPECT_EQ (operation_registry_.operations ().size (), count_before);
}

TEST_F (OperationsTest, OperationsExposeTheirParameterNames)
{
  const auto * set_name_op = operation_registry_.find ({ "track", "set_name" });
  ASSERT_NE (set_name_op, nullptr);
  auto set_name_names =
    set_name_op->parameter_names ()
    | std::ranges::to<std::vector<std::string_view>> ();
  EXPECT_EQ (
    set_name_names, (std::vector<std::string_view>{ "track", "new_name" }));

  // a tool definition describes each parameter under its name, and an
  // edit adds the expected revision
  for (const auto &op : operation_registry_.operations ())
    {
      const auto               def = op.tool_definition ("tool");
      std::vector<std::string> described;
      for (
        const auto &property : def.at ("inputSchema").at ("properties").items ())
        {
          described.emplace_back (property.key ());
        }
      auto names =
        op.parameter_names ()
        | std::views::transform ([] (std::string_view name) {
            return std::string (name);
          })
        | std::ranges::to<std::vector> ();
      if (op.requires_expected_revision ())
        {
          names.push_back ("expected_revision");
        }
      std::ranges::sort (names);
      std::ranges::sort (described);
      EXPECT_EQ (described, names) << op.id ().to_string ();
    }
}

TEST_F (OperationsTest, ToolDefinitionsDescribeTheirInput)
{
  for (const auto &op : operation_registry_.operations ())
    {
      const auto &def = op.tool_definition ("published_name");
      EXPECT_EQ (def.at ("name").get<std::string> (), "published_name");
      EXPECT_TRUE (def.contains ("description"));
      const auto &schema = def.at ("inputSchema");
      EXPECT_EQ (schema.at ("type").get<std::string> (), "object");
      EXPECT_TRUE (schema.contains ("properties"));
      EXPECT_TRUE (schema.contains ("required"));
      EXPECT_FALSE (schema.at ("additionalProperties").get<bool> ())
        << op.id ().to_string ();
    }

  const auto * set_name_op = operation_registry_.find ({ "track", "set_name" });
  ASSERT_NE (set_name_op, nullptr);
  const auto set_name = set_name_op->tool_definition ("track_set_name");
  EXPECT_EQ (set_name.at ("name").get<std::string> (), "track_set_name");
  const auto &props = set_name.at ("inputSchema").at ("properties");
  ASSERT_TRUE (props.contains ("track"));
  ASSERT_TRUE (props.contains ("new_name"));
  EXPECT_EQ (props.at ("new_name").at ("minLength").get<int> (), 1);
  EXPECT_EQ (props.at ("new_name").at ("maxLength").get<int> (), 128);
  auto required =
    set_name.at ("inputSchema").at ("required").get<std::vector<std::string>> ();
  std::ranges::sort (required);
  EXPECT_EQ (
    required,
    (std::vector<std::string>{ "expected_revision", "new_name", "track" }));

  const auto list =
    operation_registry_.find ({ "track", "list" })
      ->tool_definition ("track_list");
  EXPECT_TRUE (
    list.at ("inputSchema").at ("properties").at ("limit").contains ("default"));
  EXPECT_TRUE (list.at ("inputSchema").at ("required").empty ());
}

TEST_F (OperationsTest, ToolDefinitionsMatchTheirOperationKind)
{
  for (const auto &op : operation_registry_.operations ())
    {
      const auto def = op.tool_definition ("tool");
      const auto annotations = def.find ("annotations");
      const auto expected_revision =
        def.at ("inputSchema").at ("properties").find ("expected_revision");
      if (op.kind () == OperationKind::Query)
        {
          ASSERT_NE (annotations, def.end ()) << op.id ().to_string ();
          EXPECT_EQ (
            *annotations,
            (nlohmann::json{
              { "readOnlyHint",    true  },
              { "destructiveHint", false },
              { "idempotentHint",  true  }
          }))
            << op.id ().to_string ();
        }
      else
        {
          EXPECT_EQ (annotations, def.end ()) << op.id ().to_string ();
        }
      if (op.requires_expected_revision ())
        {
          ASSERT_NE (
            expected_revision, def.at ("inputSchema").at ("properties").end ())
            << op.id ().to_string ();
          EXPECT_EQ (
            expected_revision->at ("type").get<std::string> (), "integer")
            << op.id ().to_string ();
          EXPECT_EQ (expected_revision->at ("minimum").get<int> (), 0)
            << op.id ().to_string ();
          const auto &required = def.at ("inputSchema").at ("required");
          EXPECT_NE (
            std::ranges::find (required, "expected_revision"), required.end ())
            << op.id ().to_string ();
        }
      else
        {
          EXPECT_EQ (
            expected_revision, def.at ("inputSchema").at ("properties").end ())
            << op.id ().to_string ();
          const auto &required = def.at ("inputSchema").at ("required");
          EXPECT_EQ (
            std::ranges::find (required, "expected_revision"), required.end ())
            << op.id ().to_string ();
        }
    }
}

// ============================================================================
// track.set_name
// ============================================================================

TEST_F (OperationsTest, TrackSetNameAppliesAndUndoes)
{
  auto * track = add_audio_track_directly ();
  track->setName ("Original");

  auto report = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) }, { "new_name", "Intro" } });

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (track->name (), QString ("Intro"));
  ASSERT_EQ (report.command_texts.size (), 1);
  EXPECT_EQ (report.command_texts.front (), "Rename Track");
  ASSERT_EQ (report.affected_objects.size (), 1);
  EXPECT_EQ (report.affected_objects.front ().kind, "track");
  EXPECT_GT (report.revision_after, report.revision_before);

  undo_stack_->undo ();
  EXPECT_EQ (track->name (), QString ("Original"));
}

TEST_F (OperationsTest, TrackSetNameRefusesMissingParameter)
{
  auto * track = add_audio_track_directly ();
  track->setName ("Original");

  auto report = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) } });

  ASSERT_TRUE (report.refused ());
  EXPECT_NE (report.message.find ("new_name"), std::string::npos);
  EXPECT_EQ (track->name (), QString ("Original"));
  EXPECT_EQ (undo_stack_->count (), 0);
  EXPECT_EQ (report.revision_after, report.revision_before);
}

TEST_F (OperationsTest, TrackSetNameRefusesEmptyName)
{
  auto * track = add_audio_track_directly ();

  auto report = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) }, { "new_name", "" } });

  ASSERT_TRUE (report.refused ());
  EXPECT_NE (report.message.find ("new_name"), std::string::npos);
}

TEST_F (OperationsTest, TrackSetNameRefusesWrongValueType)
{
  auto * track = add_audio_track_directly ();

  auto report = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) }, { "new_name", 42 } });

  ASSERT_TRUE (report.refused ());
}

TEST_F (OperationsTest, TrackSetNameRefusesInvalidUtf8)
{
  auto * track = add_audio_track_directly ();
  track->setName ("Original");

  auto report = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) },
      { "new_name", std::string ("Bad\xC3\x28 name") } });

  ASSERT_TRUE (report.refused ());
  EXPECT_NE (report.message.find ("UTF-8"), std::string::npos);
  EXPECT_EQ (track->name (), QString ("Original"));
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (OperationsTest, TrackSetNameRefusesUnknownTrack)
{
  auto report = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", "123e4567-e89b-12d3-a456-426614174000" },
      { "new_name", "Intro" } });

  ASSERT_TRUE (report.refused ());
  EXPECT_NE (report.message.find ("no track with UUID"), std::string::npos);
}

TEST_F (OperationsTest, TrackSetNameRefusesNonUuidTrack)
{
  auto report = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", "not-a-uuid" }, { "new_name", "Intro" } });

  ASSERT_TRUE (report.refused ());
}

// ============================================================================
// track.set_color
// ============================================================================

TEST_F (OperationsTest, TrackSetColorAppliesAndUndoes)
{
  auto * track = add_audio_track_directly ();

  auto report = dispatch (
    OperationId{
      "track", "set_color"
  },
    { { "track", uuid_of (*track) }, { "color", "#00ff88" } });

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (track->useColor ());
  EXPECT_EQ (track->color (), QColor ("#00ff88"));

  undo_stack_->undo ();
  EXPECT_FALSE (track->useColor ());
}

TEST_F (OperationsTest, TrackSetColorIsIdempotentForSameColor)
{
  auto * track = add_audio_track_directly ();
  dispatch (
    OperationId{
      "track", "set_color"
  },
    { { "track", uuid_of (*track) }, { "color", "#00ff88" } });
  ASSERT_EQ (undo_stack_->count (), 1);

  auto report = dispatch (
    OperationId{
      "track", "set_color"
  },
    { { "track", uuid_of (*track) }, { "color", "#00ff88" } });

  ASSERT_TRUE (report.applied ());
  EXPECT_TRUE (report.command_texts.empty ());
  // no command was pushed, so the revision did not move
  EXPECT_EQ (report.revision_after, report.revision_before);
  EXPECT_EQ (undo_stack_->count (), 1);
}

TEST_F (OperationsTest, TrackSetColorRefusesInvalidColor)
{
  auto * track = add_audio_track_directly ();

  auto report = dispatch (
    OperationId{
      "track", "set_color"
  },
    { { "track", uuid_of (*track) }, { "color", "#00ff" } });

  ASSERT_TRUE (report.refused ());
  EXPECT_NE (report.message.find ("color"), std::string::npos);
  EXPECT_FALSE (track->useColor ());
}

// ============================================================================
// track.unset_color
// ============================================================================

TEST_F (OperationsTest, TrackUnsetColorAppliesAndUndoes)
{
  auto * track = add_audio_track_directly ();
  dispatch (
    OperationId{
      "track", "set_color"
  },
    { { "track", uuid_of (*track) }, { "color", "#00ff88" } });
  ASSERT_TRUE (track->useColor ());

  auto report = dispatch (
    OperationId{
      "track", "unset_color"
  },
    { { "track", uuid_of (*track) } });

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_FALSE (track->useColor ());

  undo_stack_->undo ();
  EXPECT_TRUE (track->useColor ());
  EXPECT_EQ (track->color (), QColor ("#00ff88"));
}

TEST_F (OperationsTest, TrackUnsetColorIsIdempotentForDefaultColor)
{
  auto * track = add_audio_track_directly ();
  ASSERT_FALSE (track->useColor ());

  auto report = dispatch (
    OperationId{
      "track", "unset_color"
  },
    { { "track", uuid_of (*track) } });

  ASSERT_TRUE (report.applied ());
  EXPECT_TRUE (report.command_texts.empty ());
  // no command was pushed, so the revision did not move
  EXPECT_EQ (report.revision_after, report.revision_before);
  EXPECT_EQ (undo_stack_->count (), 0);
}

// ============================================================================
// track.set_comment
// ============================================================================

TEST_F (OperationsTest, TrackSetCommentAppliesAndUndoes)
{
  auto * track = add_audio_track_directly ();

  auto report = dispatch (
    OperationId{
      "track", "set_comment"
  },
    { { "track", uuid_of (*track) }, { "comment", "hello world" } });

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (track->comment (), QString ("hello world"));

  undo_stack_->undo ();
  EXPECT_TRUE (track->comment ().isEmpty ());
}

TEST_F (OperationsTest, TrackSetCommentClearsWithEmptyString)
{
  auto * track = add_audio_track_directly ();
  dispatch (
    OperationId{
      "track", "set_comment"
  },
    { { "track", uuid_of (*track) }, { "comment", "hello world" } });
  ASSERT_EQ (track->comment (), QString ("hello world"));

  auto report = dispatch (
    OperationId{
      "track", "set_comment"
  },
    { { "track", uuid_of (*track) }, { "comment", "" } });

  ASSERT_TRUE (report.applied ());
  EXPECT_TRUE (track->comment ().isEmpty ());
}

// ============================================================================
// track.set_timebase
// ============================================================================

TEST_F (OperationsTest, TrackSetTimebaseAppliesAndUndoes)
{
  auto * track = add_audio_track_directly ();
  ASSERT_EQ (
    track->timebaseProvider ()->effectiveTimebase (), dsp::Timebase::Absolute);

  auto report = dispatch (
    OperationId{
      "track", "set_timebase"
  },
    { { "track", uuid_of (*track) }, { "timebase", "Musical" } });

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (
    track->timebaseProvider ()->effectiveTimebase (), dsp::Timebase::Musical);
  EXPECT_EQ (
    track->timebaseProvider ()->overrideValue (),
    std::optional{ dsp::Timebase::Musical });

  undo_stack_->undo ();
  EXPECT_EQ (
    track->timebaseProvider ()->effectiveTimebase (), dsp::Timebase::Absolute);
  EXPECT_EQ (
    track->timebaseProvider ()->overrideValue (),
    std::optional{ dsp::Timebase::Absolute });
}

// ============================================================================
// track.route / track.unroute
// ============================================================================

TEST_F (OperationsTest, TrackRouteAppliesAndUndoes)
{
  auto * track = add_audio_track_directly ();
  auto   group_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  track_collection_->add_track (group_ref);

  auto report = dispatch (
    OperationId{
      "track", "route"
  },
    { { "track", uuid_of (*track) }, { "target", uuid_of (*group_ref.get ()) } });

  ASSERT_TRUE (report.applied ()) << report.message;
  const auto output = track_routing_->get_output_track (track->get_uuid ());
  ASSERT_TRUE (output.has_value ());
  EXPECT_EQ (output->id (), group_ref.id ());
  EXPECT_EQ (undo_stack_->count (), 1);

  undo_stack_->undo ();
  EXPECT_FALSE (
    track_routing_->get_output_track (track->get_uuid ()).has_value ());
}

TEST_F (OperationsTest, TrackRouteRefusesCycleWithReason)
{
  auto * track = add_audio_track_directly ();
  auto   group1_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  auto group2_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  track_collection_->add_track (group1_ref);
  track_collection_->add_track (group2_ref);
  dispatch (
    OperationId{
      "track", "route"
  },
    { { "track", uuid_of (*track) },
      { "target", uuid_of (*group1_ref.get ()) } });
  dispatch (
    OperationId{
      "track", "route"
  },
    { { "track", uuid_of (*group1_ref.get ()) },
      { "target", uuid_of (*group2_ref.get ()) } });

  auto report = dispatch (
    OperationId{
      "track", "route"
  },
    { { "track", uuid_of (*group2_ref.get ()) },
      { "target", uuid_of (*group1_ref.get ()) } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::CyclicRoute);
  EXPECT_NE (report.message.find ("cycle"), std::string::npos);
  EXPECT_EQ (undo_stack_->count (), 2);
}

TEST_F (OperationsTest, TrackRouteRefusesSignalTypeMismatchWithReason)
{
  auto * track = add_audio_track_directly ();
  auto   midi_group_ref =
    track_factory_->create_empty_track<structure::tracks::MidiGroupTrack> ();
  track_collection_->add_track (midi_group_ref);

  auto report = dispatch (
    OperationId{
      "track", "route"
  },
    { { "track", uuid_of (*track) },
      { "target", uuid_of (*midi_group_ref.get ()) } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::TypeMismatch);
  EXPECT_NE (report.message.find ("outputs"), std::string::npos);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (OperationsTest, TrackRouteRefusesMasterSourceWithReason)
{
  auto * master = singleton_tracks_->masterTrack ();
  ASSERT_NE (master, nullptr);
  auto group_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  track_collection_->add_track (group_ref);

  auto report = dispatch (
    OperationId{
      "track", "route"
  },
    { { "track", uuid_of (*master) },
      { "target", uuid_of (*group_ref.get ()) } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  EXPECT_NE (report.message.find ("master"), std::string::npos);
}

TEST_F (OperationsTest, TrackUnrouteRemovesRouteAndUndoes)
{
  auto * track = add_audio_track_directly ();
  auto   group_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  track_collection_->add_track (group_ref);
  dispatch (
    OperationId{
      "track", "route"
  },
    { { "track", uuid_of (*track) }, { "target", uuid_of (*group_ref.get ()) } });
  ASSERT_TRUE (
    track_routing_->get_output_track (track->get_uuid ()).has_value ());

  auto report = dispatch (
    OperationId{
      "track", "unroute"
  },
    { { "track", uuid_of (*track) } });

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_FALSE (
    track_routing_->get_output_track (track->get_uuid ()).has_value ());

  undo_stack_->undo ();
  const auto output = track_routing_->get_output_track (track->get_uuid ());
  ASSERT_TRUE (output.has_value ());
  EXPECT_EQ (output->id (), group_ref.id ());
}

// ============================================================================
// track.add_send / track.remove_send / track.set_send_prefader
// ============================================================================

TEST_F (OperationsTest, TrackAddSendReturnsSendUuidAndUndoes)
{
  auto * track = add_audio_track_directly ();

  auto report = dispatch (
    OperationId{
      "track", "add_send"
  },
    { { "track", uuid_of (*track) }, { "is_prefader", false } });

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (track->channel ()->sends ()->get_sends ().size (), 1);
  EXPECT_FALSE (report.result.at ("send").get<std::string> ().empty ());

  undo_stack_->undo ();
  EXPECT_EQ (track->channel ()->sends ()->get_sends ().size (), 0);
}

TEST_F (OperationsTest, TrackAddSendRefusesTrackWithoutChannel)
{
  auto * marker = singleton_tracks_->markerTrack ();
  ASSERT_NE (marker, nullptr);

  auto report = dispatch (
    OperationId{
      "track", "add_send"
  },
    { { "track", uuid_of (*marker) }, { "is_prefader", false } });

  ASSERT_TRUE (report.refused ());
  EXPECT_NE (report.message.find ("channel"), std::string::npos);
}

TEST_F (OperationsTest, TrackSetSendPrefaderAppliesAndUndoes)
{
  auto * track = add_audio_track_directly ();
  dispatch (
    OperationId{
      "track", "add_send"
  },
    { { "track", uuid_of (*track) }, { "is_prefader", false } });
  const auto send_uuid = uuid_to_string (
    type_safe::get (track->channel ()->sends ()->get_sends ().front ().id ()));
  auto * send = track->channel ()->sends ()->get_sends ().front ().get ();
  ASSERT_FALSE (send->isPrefader ());

  auto report = dispatch (
    OperationId{
      "track", "set_send_prefader"
  },
    { { "send", send_uuid }, { "is_prefader", true } });

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (send->isPrefader ());

  undo_stack_->undo ();
  EXPECT_FALSE (send->isPrefader ());
}

TEST_F (OperationsTest, TrackSetSendPrefaderElidesSameTapPoint)
{
  auto * track = add_audio_track_directly ();
  dispatch (
    OperationId{
      "track", "add_send"
  },
    { { "track", uuid_of (*track) }, { "is_prefader", false } });
  ASSERT_EQ (undo_stack_->count (), 1);
  const auto send_uuid = uuid_to_string (
    type_safe::get (track->channel ()->sends ()->get_sends ().front ().id ()));

  auto report = dispatch (
    OperationId{
      "track", "set_send_prefader"
  },
    { { "send", send_uuid }, { "is_prefader", false } });

  ASSERT_TRUE (report.applied ());
  EXPECT_TRUE (report.command_texts.empty ());
  EXPECT_EQ (report.revision_after, report.revision_before);
}

TEST_F (OperationsTest, TrackRemoveSendRefusesForeignSend)
{
  auto * track_a = add_audio_track_directly ();
  auto * track_b = add_audio_track_directly ();
  dispatch (
    OperationId{
      "track", "add_send"
  },
    { { "track", uuid_of (*track_a) }, { "is_prefader", false } });
  const auto send_uuid = uuid_to_string (
    type_safe::get (track_a->channel ()->sends ()->get_sends ().front ().id ()));

  auto report = dispatch (
    OperationId{
      "track", "remove_send"
  },
    { { "track", uuid_of (*track_b) }, { "send", send_uuid } });

  ASSERT_TRUE (report.refused ());
  EXPECT_NE (report.message.find ("belong"), std::string::npos);
  EXPECT_EQ (track_a->channel ()->sends ()->get_sends ().size (), 1);
}

// ============================================================================
// track.set_send_target_track / track.set_send_target_port /
// track.clear_send_target
// ============================================================================

TEST_F (OperationsTest, TrackSetSendTargetTrackRoutesAndUndoes)
{
  auto * track = add_audio_track_directly ();
  auto   group_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  auto * group = group_ref.get ();
  track_collection_->add_track (group_ref);
  dispatch (
    OperationId{
      "track", "add_send"
  },
    { { "track", uuid_of (*track) }, { "is_prefader", false } });
  const auto send_uuid = uuid_to_string (
    type_safe::get (track->channel ()->sends ()->get_sends ().front ().id ()));
  auto * send = track->channel ()->sends ()->get_sends ().front ().get ();

  auto report = dispatch (
    OperationId{
      "track", "set_send_target_track"
  },
    { { "track", uuid_of (*track) },
      { "send", send_uuid },
      { "target_track", uuid_of (*group) } });

  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (send->destination_port ().has_value ());
  EXPECT_EQ (
    send->destination_port ()->id (),
    group->get_track_processor ()->get_stereo_in_port ().get_uuid ());

  undo_stack_->undo ();
  EXPECT_FALSE (send->has_destination ());
}

TEST_F (OperationsTest, TrackSetSendTargetTrackRefusesSignalMismatch)
{
  auto * track = add_audio_track_directly ();
  auto   midi_group_ref =
    track_factory_->create_empty_track<structure::tracks::MidiGroupTrack> ();
  track_collection_->add_track (midi_group_ref);
  dispatch (
    OperationId{
      "track", "add_send"
  },
    { { "track", uuid_of (*track) }, { "is_prefader", false } });
  const auto send_uuid = uuid_to_string (
    type_safe::get (track->channel ()->sends ()->get_sends ().front ().id ()));

  auto report = dispatch (
    OperationId{
      "track", "set_send_target_track"
  },
    { { "track", uuid_of (*track) },
      { "send", send_uuid },
      { "target_track", uuid_of (*midi_group_ref.get ()) } });

  ASSERT_TRUE (report.refused ());
  EXPECT_NE (report.message.find ("outputs Audio but"), std::string::npos);
}

TEST_F (OperationsTest, TrackSetSendTargetTrackElidesSameDestination)
{
  auto * track = add_audio_track_directly ();
  auto   group_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  track_collection_->add_track (group_ref);
  dispatch (
    OperationId{
      "track", "add_send"
  },
    { { "track", uuid_of (*track) }, { "is_prefader", false } });
  const auto send_uuid = uuid_to_string (
    type_safe::get (track->channel ()->sends ()->get_sends ().front ().id ()));
  dispatch (
    OperationId{
      "track", "set_send_target_track"
  },
    { { "track", uuid_of (*track) },
      { "send", send_uuid },
      { "target_track", uuid_of (*group_ref.get ()) } });
  ASSERT_EQ (undo_stack_->count (), 2);

  auto report = dispatch (
    OperationId{
      "track", "set_send_target_track"
  },
    { { "track", uuid_of (*track) },
      { "send", send_uuid },
      { "target_track", uuid_of (*group_ref.get ()) } });

  ASSERT_TRUE (report.applied ());
  EXPECT_TRUE (report.command_texts.empty ());
  EXPECT_EQ (report.revision_after, report.revision_before);
}

TEST_F (OperationsTest, TrackSetSendTargetTrackRefusesForeignSend)
{
  auto * track_a = add_audio_track_directly ();
  auto * track_b = add_audio_track_directly ();
  auto   group_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  track_collection_->add_track (group_ref);
  dispatch (
    OperationId{
      "track", "add_send"
  },
    { { "track", uuid_of (*track_b) }, { "is_prefader", false } });
  const auto send_uuid = uuid_to_string (
    type_safe::get (track_b->channel ()->sends ()->get_sends ().front ().id ()));

  auto report = dispatch (
    OperationId{
      "track", "set_send_target_track"
  },
    { { "track", uuid_of (*track_a) },
      { "send", send_uuid },
      { "target_track", uuid_of (*group_ref.get ()) } });

  ASSERT_TRUE (report.refused ());
  EXPECT_NE (report.message.find ("belong"), std::string::npos);
}

// A connectivity query's reason reaches the caller verbatim
TEST_F (OperationsTest, TrackSetSendTargetTrackPassesQueryRefusalThrough)
{
  auto * track = add_audio_track_directly ();
  auto   group_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  track_collection_->add_track (group_ref);
  dispatch (
    OperationId{
      "track", "add_send"
  },
    { { "track", uuid_of (*track) }, { "is_prefader", false } });
  const auto send_uuid = uuid_to_string (
    type_safe::get (track->channel ()->sends ()->get_sends ().front ().id ()));

  environment_ = make_environment (
    transport_.get (),
    SessionHooks{
      .send_connectivity_query =
        [] (const structure::tracks::ChannelSend &, const dsp::Port &) {
          return std::optional<utils::RefusalReason>{
            utils::RefusalReason{
                                 utils::RefusalKind::CyclicRoute,
                                 utils::Utf8String::from_utf8_encoded_string (
                "the send cannot be wired to this destination") }
          };
        } });

  const auto undo_count_before = undo_stack_->count ();
  auto       report = dispatch (
    OperationId{
      "track", "set_send_target_track"
  },
    { { "track", uuid_of (*track) },
      { "send", send_uuid },
      { "target_track", uuid_of (*group_ref.get ()) } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::CyclicRoute);
  EXPECT_EQ (report.message, "the send cannot be wired to this destination");
  EXPECT_EQ (undo_stack_->count (), undo_count_before);
}

TEST_F (OperationsTest, TrackClearSendTargetClearsAndUndoes)
{
  auto * track = add_audio_track_directly ();
  auto   group_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  track_collection_->add_track (group_ref);
  dispatch (
    OperationId{
      "track", "add_send"
  },
    { { "track", uuid_of (*track) }, { "is_prefader", false } });
  const auto send_uuid = uuid_to_string (
    type_safe::get (track->channel ()->sends ()->get_sends ().front ().id ()));
  auto * send = track->channel ()->sends ()->get_sends ().front ().get ();
  dispatch (
    OperationId{
      "track", "set_send_target_track"
  },
    { { "track", uuid_of (*track) },
      { "send", send_uuid },
      { "target_track", uuid_of (*group_ref.get ()) } });
  ASSERT_TRUE (send->has_destination ());

  auto report = dispatch (
    OperationId{
      "track", "clear_send_target"
  },
    { { "track", uuid_of (*track) }, { "send", send_uuid } });

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_FALSE (send->has_destination ());

  // clearing a send with no destination elides
  report = dispatch (
    OperationId{
      "track", "clear_send_target"
  },
    { { "track", uuid_of (*track) }, { "send", send_uuid } });
  ASSERT_TRUE (report.applied ());
  EXPECT_TRUE (report.command_texts.empty ());
  EXPECT_EQ (report.revision_after, report.revision_before);

  undo_stack_->undo ();
  EXPECT_TRUE (send->has_destination ());
}

TEST_F (OperationsTest, TrackSetSendTargetPortRoutesSidechainAndUndoes)
{
  auto * source = add_audio_track_directly ();
  auto   group_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  auto * group = group_ref.get ();
  track_collection_->add_track (group_ref);
  auto plugin_ref =
    utils::create_object<plugins::SidechainTestPlugin> (registry_, registry_);
  group->channel ()->inserts ()->append_plugin (plugin_ref);
  auto * sidechain_in =
    plugin_ref->get_all_input_ports ().at (1).get_object_as<dsp::AudioPort> ();
  dispatch (
    OperationId{
      "track", "add_send"
  },
    { { "track", uuid_of (*source) }, { "is_prefader", false } });
  const auto send_uuid = uuid_to_string (
    type_safe::get (source->channel ()->sends ()->get_sends ().front ().id ()));
  auto * send = source->channel ()->sends ()->get_sends ().front ().get ();

  auto report = dispatch (
    OperationId{
      "track", "set_send_target_port"
  },
    { { "track", uuid_of (*source) },
      { "send", send_uuid },
      { "target_port",
        uuid_to_string (type_safe::get (sidechain_in->get_uuid ())) } });

  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (send->destination_port ().has_value ());
  EXPECT_EQ (send->destination_port ()->id (), sidechain_in->get_uuid ());

  undo_stack_->undo ();
  EXPECT_FALSE (send->has_destination ());
}

TEST_F (OperationsTest, TrackSetSendTargetPortRefusesNonSidechainPort)
{
  auto * source = add_audio_track_directly ();
  auto   group_ref =
    track_factory_->create_empty_track<structure::tracks::AudioGroupTrack> ();
  auto * group = group_ref.get ();
  track_collection_->add_track (group_ref);
  dispatch (
    OperationId{
      "track", "add_send"
  },
    { { "track", uuid_of (*source) }, { "is_prefader", false } });
  const auto send_uuid = uuid_to_string (
    type_safe::get (source->channel ()->sends ()->get_sends ().front ().id ()));

  // the group's own input is an audio input port, but not a sidechain
  auto report = dispatch (
    OperationId{
      "track", "set_send_target_port"
  },
    { { "track", uuid_of (*source) },
      { "send", send_uuid },
      { "target_port",
        uuid_to_string (
          type_safe::get (
            group->get_track_processor ()->get_stereo_in_port ().get_uuid ())) } });

  ASSERT_TRUE (report.refused ());
  EXPECT_NE (report.message.find ("not a sidechain input"), std::string::npos);
}

// ============================================================================
// track.add
// ============================================================================

TEST_F (OperationsTest, TrackAddCreatesAndRoutesAudioTrack)
{
  const auto count_before = track_collection_->track_count ();

  auto report = dispatch (
    OperationId{
      "track", "add"
  },
    { { "type", "Audio" } });

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (track_collection_->track_count (), count_before + 1);
  ASSERT_TRUE (report.result.contains ("track"));
  const auto new_uuid = report.result.at ("track").get<std::string> ();

  const auto &tracks = track_collection_->tracks ();
  const auto  new_ref = std::ranges::find_if (tracks, [&] (const auto &ref) {
    return std::string (
             utils::Utf8String::from_qstring (
               type_safe::get (ref.id ()).toString (QUuid::WithoutBraces))
               .view ())
           == new_uuid;
  });
  ASSERT_NE (new_ref, tracks.end ());
  auto * new_track = new_ref->get ();
  EXPECT_EQ (new_track->type (), structure::tracks::Track::Type::Audio);

  const auto route = track_routing_->get_output_track (new_ref->id ());
  ASSERT_TRUE (route.has_value ());
  EXPECT_EQ (route->id (), singleton_tracks_->masterTrack ()->get_uuid ());

  undo_stack_->undo ();
  EXPECT_EQ (track_collection_->track_count (), count_before);
}

TEST_F (OperationsTest, TrackAddRefusesSingletonType)
{
  auto report = dispatch (
    OperationId{
      "track", "add"
  },
    { { "type", "Master" } });

  ASSERT_TRUE (report.refused ());
  EXPECT_NE (report.message.find ("singleton"), std::string::npos);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (OperationsTest, TrackAddRefusesUnknownType)
{
  auto report = dispatch (
    OperationId{
      "track", "add"
  },
    { { "type", "audio" } });

  ASSERT_TRUE (report.refused ());
  EXPECT_NE (report.message.find ("'audio'"), std::string::npos);
}

TEST_F (OperationsTest, TrackAddRefusesNumericType)
{
  auto report = dispatch (
    OperationId{
      "track", "add"
  },
    { { "type", ENUM_VALUE_TO_INT (structure::tracks::Track::Type::Midi) } });

  ASSERT_TRUE (report.refused ());
  EXPECT_NE (report.message.find ("expected a name"), std::string::npos);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (OperationsTest, TrackAddRefusesWhenNoMasterTrack)
{
  // the singleton track pointers were never populated in this environment
  singleton_tracks_ = std::make_unique<structure::tracks::SingletonTracks> ();
  environment_ = make_environment (transport_.get ());

  const auto count_before = track_collection_->track_count ();
  auto       report = dispatch (
    OperationId{
      "track", "add"
  },
    { { "type", "Audio" } });

  ASSERT_TRUE (report.refused ());
  EXPECT_NE (report.message.find ("master track"), std::string::npos);
  EXPECT_EQ (track_collection_->track_count (), count_before);
  EXPECT_EQ (undo_stack_->count (), 0);
}

// ============================================================================
// track.list
// ============================================================================

TEST_F (OperationsTest, TrackListReturnsSummaries)
{
  add_audio_track_directly ()->setName ("Drums");

  auto report = dispatch ({ "track", "list" });

  ASSERT_TRUE (report.applied ());
  ASSERT_TRUE (report.result.contains ("items"));
  const auto &items = report.result.at ("items");
  ASSERT_EQ (items.size (), 4);
  EXPECT_EQ (items.at (3).at ("name").get<std::string> (), "Drums");
  // Enums serialize as their enumerator names
  EXPECT_EQ (
    items.at (3).at ("type").get<std::string> (),
    std::string (ENUM_NAME (structure::tracks::Track::Type::Audio)));
  EXPECT_EQ (report.result.at ("total_count").get<int> (), 4);
  // a page covering the whole list carries no cursor
  EXPECT_TRUE (report.result.at ("next_cursor").is_null ());
  EXPECT_FALSE (report.result.at ("revision_changed").get<bool> ());
  EXPECT_EQ (report.revision_after, report.revision_before);
}

TEST_F (OperationsTest, TrackListHonorsLimit)
{
  add_audio_track_directly ();

  auto report = dispatch (
    OperationId{
      "track", "list"
  },
    { { "limit", 2 } });

  ASSERT_TRUE (report.applied ());
  EXPECT_EQ (report.result.at ("items").size (), 2);
  EXPECT_EQ (report.result.at ("total_count").get<int> (), 4);
  // more tracks remain, so the response carries a cursor
  ASSERT_FALSE (report.result.at ("next_cursor").is_null ());
}

TEST_F (OperationsTest, TrackListRefusesBadLimit)
{
  auto report = dispatch (
    OperationId{
      "track", "list"
  },
    { { "limit", 0 } });

  ASSERT_TRUE (report.refused ());
}

// walking the cursor chain serves every track exactly once
TEST_F (OperationsTest, TrackListPaginatesThroughAllPages)
{
  for (const auto _ : std::views::iota (0, 3))
    {
      add_audio_track_directly ();
    }

  std::vector<std::string> uuids;
  auto                     report = dispatch (
    OperationId{
      "track", "list"
  },
    { { "limit", 2 } });
  for (int page = 0;; ++page)
    {
      ASSERT_LT (page, 8) << "pagination did not terminate";
      ASSERT_TRUE (report.applied ()) << report.message;
      for (const auto &item : report.result.at ("items"))
        {
          uuids.push_back (item.at ("uuid").get<std::string> ());
        }
      if (report.result.at ("next_cursor").is_null ())
        {
          break;
        }
      report = dispatch (
        OperationId{
          "track", "list"
      },
        { { "limit", 2 },
          { "cursor", report.result.at ("next_cursor").get<std::string> () } });
    }

  EXPECT_EQ (report.result.at ("total_count").get<int> (), 6);
  EXPECT_FALSE (report.result.at ("revision_changed").get<bool> ());
  ASSERT_EQ (uuids.size (), 6);
  const std::set<std::string> unique (uuids.begin (), uuids.end ());
  EXPECT_EQ (unique.size (), uuids.size ());
}

TEST_F (OperationsTest, TrackListCursorStatesRevisionChange)
{
  const auto first = dispatch (
    OperationId{
      "track", "list"
  },
    { { "limit", 1 } });
  ASSERT_TRUE (first.applied ());
  ASSERT_FALSE (first.result.at ("next_cursor").is_null ());

  // a rename pushes a history entry, moving the revision between pages
  auto * track = add_audio_track_directly ();
  ASSERT_TRUE (
    dispatch (
      OperationId{
        "track", "set_name"
  },
      { { "track", uuid_of (*track) }, { "new_name", "Renamed" } })
      .applied ());

  const auto second = dispatch (
    OperationId{
      "track", "list"
  },
    { { "limit", 1 },
      { "cursor", first.result.at ("next_cursor").get<std::string> () } });
  ASSERT_TRUE (second.applied ());
  EXPECT_TRUE (second.result.at ("revision_changed").get<bool> ());

  // the second page mints its cursor at the current revision
  const auto third = dispatch (
    OperationId{
      "track", "list"
  },
    { { "limit", 1 },
      { "cursor", second.result.at ("next_cursor").get<std::string> () } });
  ASSERT_TRUE (third.applied ());
  EXPECT_FALSE (third.result.at ("revision_changed").get<bool> ());
}

TEST_F (OperationsTest, TrackListRefusesMalformedCursor)
{
  // valid base64url, but the decoded bytes are not a cursor payload
  auto report = dispatch (
    OperationId{
      "track", "list"
  },
    { { "cursor", "aGVsbG8=" } });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  // characters outside the base64url alphabet
  report = dispatch (
    OperationId{
      "track", "list"
  },
    { { "cursor", "???" } });
  ASSERT_TRUE (report.refused ());
}

// an overlong cursor is refused even when its payload would pass
// schema validation
TEST_F (OperationsTest, TrackListRefusesOverlongCursor)
{
  const auto payload =
    nlohmann::json{
      { "v", 1 },
      { "k", 0 },
      { "u", std::string (400, 'x') },
      { "r", 0 }
  }
      .dump ();
  const auto encoded =
    QByteArray (payload.data (), static_cast<qsizetype> (payload.size ()))
      .toBase64 (QByteArray::Base64UrlEncoding);
  const std::string cursor (encoded.constData (), encoded.size ());
  ASSERT_GT (cursor.size (), CursorParam::maximum_length);

  auto report = dispatch (
    OperationId{
      "track", "list"
  },
    { { "cursor", cursor } });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
}

// ============================================================================
// transport.play / transport.pause
// ============================================================================

// A play request starts the count-in of the settings
TEST_F (OperationsTest, TransportPlayStartsTheCountIn)
{
  metronome_countin_bars_ = 1;

  auto report = dispatch (OperationId{ "transport", "play" });

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_GT (
    transport_->get_snapshot ().metronome_countin_frames_remaining ().in (
      units::samples),
    0);
}

// While recording is armed, a play request starts from the preroll position
TEST_F (
  OperationsTest,
  TransportPlayStartsFromThePrerollPositionWhileRecordingIsArmed)
{
  recording_preroll_bars_ = 1;
  transport_->setRecordEnabled (true);
  transport_->move_playhead (dsp::TimelineTick{ units::ticks (7680.0) }, false);
  const auto ticks_per_bar =
    tempo_map_.time_signature_at_tick (units::ticks (7680))
      .ticks_per_bar ()
      .in (units::ticks);

  auto report = dispatch (OperationId{ "transport", "play" });

  ASSERT_TRUE (report.applied ()) << report.message;
  // the playhead position is stored in samples, so it carries a sub-tick
  // error
  EXPECT_NEAR (
    transport_->playhead ()->ticks (),
    7680.0 - static_cast<double> (ticks_per_bar), 0.5);
  EXPECT_GT (
    transport_->get_snapshot ().recording_preroll_frames_remaining ().in (
      units::samples),
    0);
}

// With return-to-cue on, a pause request moves the playhead to the cue point
TEST_F (OperationsTest, TransportPauseReturnsToTheCuePointWhenTheSettingIsOn)
{
  return_to_cue_on_pause_ = true;
  transport_->move_playhead (dsp::TimelineTick{ units::ticks (1920.0) }, true);
  transport_->move_playhead (dsp::TimelineTick{ units::ticks (3840.0) }, false);

  auto report = dispatch (OperationId{ "transport", "pause" });

  ASSERT_TRUE (report.applied ()) << report.message;
  // the playhead position is stored in samples, so it carries a sub-tick
  // error
  EXPECT_NEAR (transport_->playhead ()->ticks (), 1920.0, 0.5);
}

TEST_F (OperationsTest, TransportPlayRequestsRollWithoutCommands)
{
  auto report = dispatch (OperationId{ "transport", "play" });

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (transport_->playState (), dsp::Transport::PlayState::RollRequested);
  EXPECT_TRUE (report.command_texts.empty ());
  EXPECT_EQ (undo_stack_->count (), 0);
  EXPECT_EQ (report.revision_after, report.revision_before);
}

// With return-to-cue off, a pause request leaves the playhead where it is
TEST_F (OperationsTest, TransportPauseRequestsPauseAndKeepsThePlayhead)
{
  transport_->move_playhead (dsp::TimelineTick{ units::ticks (1920.0) }, true);

  auto report = dispatch (OperationId{ "transport", "pause" });

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (
    transport_->playState (), dsp::Transport::PlayState::PauseRequested);
  // the playhead position is stored in samples, so it carries a sub-tick
  // error
  EXPECT_NEAR (transport_->playhead ()->ticks (), 1920.0, 0.5);
  EXPECT_TRUE (report.command_texts.empty ());
  EXPECT_EQ (undo_stack_->count (), 0);
  EXPECT_EQ (report.revision_after, report.revision_before);
}

TEST_F (OperationsTest, TransportPlayAndPauseRefuseInASessionWithoutATransport)
{
  use_environment_without_transport ();

  for (
    const OperationId id : {
      OperationId{ "transport", "play"  },
      OperationId{ "transport", "pause" }
  })
    {
      auto report = dispatch (id);

      ASSERT_TRUE (report.refused ());
      EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unavailable);
      EXPECT_EQ (report.message, "this session has no transport");
    }
}

// ============================================================================
// transport.set_playhead_position
// ============================================================================

TEST_F (OperationsTest, TransportSetPlayheadPositionMovesPlayheadAndCue)
{
  auto report = dispatch (
    OperationId{
      "transport", "set_playhead_position"
  },
    { { "ticks", 3840 }, { "set_cue_point", true } });

  ASSERT_TRUE (report.applied ()) << report.message;
  // the playhead position is stored in samples, so it carries a sub-tick
  // error
  EXPECT_NEAR (transport_->playhead ()->ticks (), 3840.0, 0.5);
  EXPECT_DOUBLE_EQ (transport_->cuePosition ()->ticks (), 3840.0);
  EXPECT_TRUE (report.command_texts.empty ());
  EXPECT_EQ (undo_stack_->count (), 0);
  EXPECT_EQ (report.revision_after, report.revision_before);
}

TEST_F (OperationsTest, TransportSetPlayheadPositionLeavesTheCuePointInPlace)
{
  auto report = dispatch (
    OperationId{
      "transport", "set_playhead_position"
  },
    { { "ticks", 1920 }, { "set_cue_point", false } });

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_NEAR (transport_->playhead ()->ticks (), 1920.0, 0.5);
  EXPECT_DOUBLE_EQ (transport_->cuePosition ()->ticks (), 0.0);
}

TEST_F (OperationsTest, TransportSetPlayheadPositionRefusesNegativeTicks)
{
  auto report = dispatch (
    OperationId{
      "transport", "set_playhead_position"
  },
    { { "ticks", -1 }, { "set_cue_point", true } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_DOUBLE_EQ (transport_->playhead ()->ticks (), 0.0);
}

TEST_F (OperationsTest, TransportSetPlayheadPositionRefusesAMissingParameter)
{
  auto report = dispatch (
    OperationId{
      "transport", "set_playhead_position"
  },
    { { "set_cue_point", true } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::MissingParameter);
  EXPECT_NE (report.message.find ("ticks"), std::string::npos);

  report = dispatch (
    OperationId{
      "transport", "set_playhead_position"
  },
    { { "ticks", 3840 } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::MissingParameter);
  EXPECT_NE (report.message.find ("set_cue_point"), std::string::npos);
  EXPECT_DOUBLE_EQ (transport_->playhead ()->ticks (), 0.0);
}

TEST_F (
  OperationsTest,
  TransportSetPlayheadPositionRefusesInASessionWithoutATransport)
{
  use_environment_without_transport ();

  auto report = dispatch (
    OperationId{
      "transport", "set_playhead_position"
  },
    { { "ticks", 3840 }, { "set_cue_point", true } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unavailable);
  EXPECT_EQ (report.message, "this session has no transport");
}

// A recording transport keeps its playhead where it is
TEST_F (OperationsTest, TransportSetPlayheadPositionRefusesWhileRecording)
{
  transport_->move_playhead (dsp::TimelineTick{ units::ticks (1920.0) }, false);
  transport_->setRecordEnabled (true);
  transport_->set_play_state (dsp::Transport::PlayState::Rolling);
  ASSERT_TRUE (transport_->isRecordingActive ());

  auto report = dispatch (
    OperationId{
      "transport", "set_playhead_position"
  },
    { { "ticks", 3840 }, { "set_cue_point", true } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
  EXPECT_EQ (report.message, "the transport is recording");
  EXPECT_NEAR (transport_->playhead ()->ticks (), 1920.0, 0.5);
  EXPECT_DOUBLE_EQ (transport_->cuePosition ()->ticks (), 0.0);
}

TEST_F (OperationsTest, TransportSetPlayheadPositionNeedsNoExpectedRevision)
{
  // an expected revision of 99 does not make the control refuse
  auto report = dispatch (
    OperationId{
      "transport", "set_playhead_position"
  },
    { { "ticks", 960 }, { "set_cue_point", false } },
    DispatchOptions{ .expected_revision = 99 });
  EXPECT_TRUE (report.applied ()) << report.message;

  // the control also applies without an expected revision
  report = operation_registry_.dispatch (
    OperationId{
      "transport", "set_playhead_position"
  },
    { { "ticks", 1920 }, { "set_cue_point", false } }, *environment_);
  EXPECT_TRUE (report.applied ()) << report.message;
  EXPECT_NEAR (transport_->playhead ()->ticks (), 1920.0, 0.5);
}

// ============================================================================
// Expected-revision guard
// ============================================================================

TEST_F (OperationsTest, EditRefusesStaleExpectedRevision)
{
  auto * track = add_audio_track_directly ();
  track->setName ("Original");

  auto first = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) }, { "new_name", "Intro" } });
  ASSERT_TRUE (first.applied ()) << first.message;
  ASSERT_GT (first.revision_after, first.revision_before);

  auto report = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) }, { "new_name", "Drums" } },
    DispatchOptions{ .expected_revision = first.revision_before });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::StaleRevision);
  EXPECT_NE (report.message.find ("expected revision"), std::string::npos);
  EXPECT_EQ (report.revision_before, first.revision_after);
  EXPECT_EQ (report.revision_after, report.revision_before);
  EXPECT_EQ (track->name (), QString ("Intro"));
  EXPECT_EQ (undo_stack_->count (), 1);

  // the stale revision is reported before the missing arguments
  report = dispatch (
    OperationId{ "track", "set_name" }, nlohmann::json::object (),
    DispatchOptions{ .expected_revision = first.revision_before });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::StaleRevision);

  // with the revision it was told about, the same edit applies
  auto retry = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) }, { "new_name", "Drums" } },
    DispatchOptions{ .expected_revision = first.revision_after });
  ASSERT_TRUE (retry.applied ()) << retry.message;
  EXPECT_GT (retry.revision_after, retry.revision_before);
  EXPECT_EQ (track->name (), QString ("Drums"));
}

TEST_F (OperationsTest, QueryAndControlIgnoreExpectedRevision)
{
  auto report = dispatch (
    { "track", "list" }, nlohmann::json::object (),
    DispatchOptions{ .expected_revision = 99 });
  EXPECT_TRUE (report.applied ());

  report = dispatch (
    OperationId{ "transport", "play" }, nlohmann::json::object (),
    DispatchOptions{ .expected_revision = 99 });
  EXPECT_TRUE (report.applied ());
}

TEST_F (OperationsTest, EditRefusesAMissingExpectedRevision)
{
  auto * track = add_audio_track_directly ();
  track->setName ("Original");

  auto first = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) }, { "new_name", "Intro" } });
  ASSERT_TRUE (first.applied ()) << first.message;

  auto report = operation_registry_.dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) }, { "new_name", "Drums" } }, *environment_);
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::MissingRevision);
  EXPECT_NE (report.message.find ("expected_revision"), std::string::npos);
  EXPECT_NE (report.message.find ("Re-read"), std::string::npos);
  EXPECT_EQ (report.revision_before, first.revision_after);
  EXPECT_EQ (report.revision_after, report.revision_before);
  EXPECT_EQ (track->name (), QString ("Intro"));
  EXPECT_EQ (undo_stack_->count (), 1);

  // the missing revision is reported before the missing arguments
  report = operation_registry_.dispatch (
    OperationId{ "track", "set_name" }, nlohmann::json::object (),
    *environment_);
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::MissingRevision);

  // with the current revision, the same edit applies
  auto retry = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) }, { "new_name", "Drums" } },
    DispatchOptions{ .expected_revision = first.revision_after });
  ASSERT_TRUE (retry.applied ()) << retry.message;
  EXPECT_EQ (track->name (), QString ("Drums"));
  EXPECT_EQ (undo_stack_->count (), 2);
}

TEST_F (OperationsTest, QueryAndControlNeedNoExpectedRevision)
{
  auto report = operation_registry_.dispatch (
    { "track", "list" }, nlohmann::json::object (), *environment_);
  EXPECT_TRUE (report.applied ());

  report = operation_registry_.dispatch (
    OperationId{ "transport", "play" }, nlohmann::json::object (),
    *environment_);
  EXPECT_TRUE (report.applied ());
}

TEST_F (OperationsTest, EditRefusesExpectedRevisionFromBeforeAnUndo)
{
  auto * track = add_audio_track_directly ();
  track->setName ("Original");

  auto edit = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) }, { "new_name", "Intro" } });
  ASSERT_TRUE (edit.applied ()) << edit.message;
  undo_stack_->undo ();
  ASSERT_EQ (track->name (), QString ("Original"));

  // the undo moved the revision, so the revision from before it is stale
  auto report = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) }, { "new_name", "Drums" } },
    DispatchOptions{ .expected_revision = edit.revision_after });
  ASSERT_TRUE (report.refused ());
  EXPECT_NE (report.message.find ("expected revision"), std::string::npos);
}

// ============================================================================
// history.undo / history.redo
// ============================================================================

TEST_F (OperationsTest, HistoryUndoAndRedoMoveTheHistory)
{
  auto * track = add_audio_track_directly ();
  track->setName ("Original");
  ASSERT_TRUE (
    dispatch (
      OperationId{
        "track", "set_name"
  },
      { { "track", uuid_of (*track) }, { "new_name", "Intro" } })
      .applied ());

  // the fixture's dispatch helper passes the current revision
  auto undone = dispatch ({ "history", "undo" });
  ASSERT_TRUE (undone.applied ()) << undone.message;
  EXPECT_EQ (track->name (), QString ("Original"));
  EXPECT_EQ (undo_stack_->index (), 0);
  EXPECT_EQ (undone.result.at ("undone").get<std::string> (), "Rename Track");
  EXPECT_GT (undone.revision_after, undone.revision_before);
  // the step pushes no command of its own
  EXPECT_TRUE (undone.command_texts.empty ());

  auto redone = dispatch ({ "history", "redo" });
  ASSERT_TRUE (redone.applied ()) << redone.message;
  EXPECT_EQ (track->name (), QString ("Intro"));
  EXPECT_EQ (redone.result.at ("redone").get<std::string> (), "Rename Track");
  EXPECT_GT (redone.revision_after, redone.revision_before);
  EXPECT_EQ (undo_stack_->index (), 1);
}

TEST_F (OperationsTest, HistoryStepsRefuseAnEmptyDirection)
{
  const auto nothing_to_undo = dispatch ({ "history", "undo" });
  ASSERT_TRUE (nothing_to_undo.refused ());
  EXPECT_EQ (nothing_to_undo.refusal_kind, utils::RefusalKind::InvalidState);

  ASSERT_TRUE (
    dispatch (
      OperationId{
        "track", "add"
  },
      { { "type", "Audio" } })
      .applied ());
  const auto nothing_to_redo = dispatch ({ "history", "redo" });
  ASSERT_TRUE (nothing_to_redo.refused ());
  EXPECT_EQ (nothing_to_redo.refusal_kind, utils::RefusalKind::InvalidState);
  EXPECT_EQ (undo_stack_->index (), 1);
}

// A caller that did not see the latest edits must not move the history
TEST_F (OperationsTest, HistoryStepsRequireTheExpectedRevision)
{
  auto * track = add_audio_track_directly ();
  track->setName ("Original");
  const auto edit = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) }, { "new_name", "Intro" } });
  ASSERT_TRUE (edit.applied ()) << edit.message;

  // without a revision the registry refuses before anything moves
  const auto missing = operation_registry_.dispatch (
    { "history", "undo" }, nlohmann::json::object (), *environment_);
  ASSERT_TRUE (missing.refused ());
  EXPECT_EQ (missing.refusal_kind, utils::RefusalKind::MissingRevision);

  // the revision from before the edit is stale
  const auto stale = dispatch (
    { "history", "undo" }, nlohmann::json::object (),
    DispatchOptions{ .expected_revision = edit.revision_before });
  ASSERT_TRUE (stale.refused ());
  EXPECT_EQ (stale.refusal_kind, utils::RefusalKind::StaleRevision);
  EXPECT_EQ (stale.revision_before, edit.revision_after);
  EXPECT_EQ (track->name (), QString ("Intro"));
  EXPECT_EQ (undo_stack_->index (), 1);
}

TEST_F (OperationsTest, HistoryStepsRefuseWhenTheEngineRefuses)
{
  const auto count_before = track_collection_->track_count ();
  ASSERT_TRUE (
    dispatch (
      OperationId{
        "track", "add"
  },
      { { "type", "Audio" } })
      .applied ());
  ASSERT_EQ (undo_stack_->index (), 1);

  // the stack drops the engine request of the undo
  drop_push_requests_from_ = engine_request_count_ + 1;
  const auto report = dispatch ({ "history", "undo" });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unavailable);
  EXPECT_NE (report.message.find ("engine refused"), std::string::npos);
  EXPECT_EQ (undo_stack_->index (), 1);
  EXPECT_EQ (track_collection_->track_count (), count_before + 1);
  EXPECT_EQ (report.revision_after, report.revision_before);

  // the same step runs once the engine cooperates again
  drop_push_requests_from_ = 0;
  EXPECT_TRUE (dispatch ({ "history", "undo" }).applied ());
  EXPECT_EQ (track_collection_->track_count (), count_before);
}

// A macro groups the pushes of one edit, so a step waits for it to close
TEST_F (OperationsTest, HistoryStepsRefuseWhileAMacroIsOpen)
{
  ASSERT_TRUE (
    dispatch (
      OperationId{
        "track", "add"
  },
      { { "type", "Audio" } })
      .applied ());
  ASSERT_EQ (undo_stack_->index (), 1);

  undo_stack_->beginMacro ("Open");
  const auto open_macro_report = dispatch ({ "history", "undo" });
  undo_stack_->endMacro ();
  ASSERT_TRUE (open_macro_report.refused ());
  EXPECT_EQ (open_macro_report.refusal_kind, utils::RefusalKind::InvalidState);
  EXPECT_NE (open_macro_report.message.find ("macro"), std::string::npos);
  EXPECT_EQ (undo_stack_->index (), 1);
  EXPECT_EQ (
    open_macro_report.revision_after, open_macro_report.revision_before);

  // the step runs once the macro closed
  EXPECT_TRUE (dispatch ({ "history", "undo" }).applied ());
  EXPECT_EQ (undo_stack_->index (), 0);
}

TEST_F (OperationsTest, ToolsOfOperationsThatRequireARevisionListIt)
{
  for (
    const OperationId id : {
      OperationId{ "history", "undo" },
      OperationId{ "history", "redo" }
  })
    {
      const auto * op = operation_registry_.find (id);
      ASSERT_NE (op, nullptr);
      // the steps push no command, and still need the revision
      EXPECT_EQ (op->kind (), OperationKind::Control);
      EXPECT_TRUE (op->requires_expected_revision ());
      const auto required =
        op->tool_definition ("tool")
          .at ("inputSchema")
          .at ("required")
          .get<std::vector<std::string>> ();
      EXPECT_NE (
        std::ranges::find (required, "expected_revision"), required.end ());
    }

  // an operation that leaves the history alone keeps the rule of its kind
  EXPECT_FALSE (
    operation_registry_.find ({ "transport", "play" })
      ->requires_expected_revision ());
}

// ============================================================================
// app.log / app.notify
// ============================================================================

TEST_F (OperationsTest, AppLogWritesTheMessageToTheLog)
{
  utils::init_test_logging ();

  const auto report = dispatch (
    OperationId{
      "app", "log"
  },
    { { "message", "Hello from a script" } });

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (report.command_texts.empty ());
  EXPECT_EQ (report.revision_after, report.revision_before);
  const auto entries = utils::get_last_log_entries (20);
  EXPECT_TRUE (
    std::ranges::any_of (
      entries,
      [] (const utils::Utf8String &entry) {
        return entry.view ().find ("[app.log] Hello from a script")
               != std::string_view::npos;
      }))
    << "the message is not in the last log entries";
}

// Every line of a message carries the prefix: a line without it would
// read as an entry of the application itself
TEST_F (OperationsTest, AppLogPrefixesEveryLineOfAMessage)
{
  utils::init_test_logging ();

  const auto report = dispatch (
    OperationId{
      "app", "log"
  },
    { { "message", "first line\nsecond line" } });
  ASSERT_TRUE (report.applied ()) << report.message;

  const auto entries = utils::get_last_log_entries (40);
  const auto mentioning_second_line =
    entries | std::views::filter ([] (const utils::Utf8String &entry) {
      return entry.view ().find ("second line") != std::string_view::npos;
    })
    | std::ranges::to<std::vector> ();
  ASSERT_FALSE (mentioning_second_line.empty ());
  for (const auto &entry : mentioning_second_line)
    {
      EXPECT_NE (
        entry.view ().find ("[app.log] second line"), std::string_view::npos);
    }
}

TEST_F (OperationsTest, AppNotifyShowsTheMessageToTheUser)
{
  const auto report = dispatch (
    OperationId{
      "app", "notify"
  },
    { { "message", "Track renamed" } });

  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_EQ (notified_messages_.size (), 1);
  EXPECT_EQ (notified_messages_.front ().view (), "Track renamed");
  EXPECT_EQ (report.revision_after, report.revision_before);
}

TEST_F (OperationsTest, AppMessagesRefuseAMissingOrOversizedMessage)
{
  for (
    const OperationId id : {
      OperationId{ "app", "log"    },
      OperationId{ "app", "notify" }
  })
    {
      const auto missing = dispatch (id);
      ASSERT_TRUE (missing.refused ());
      EXPECT_EQ (missing.refusal_kind, utils::RefusalKind::MissingParameter);

      const auto oversized = dispatch (
        id,
        {
          { "message", std::string (5000, 'x') }
      });
      ASSERT_TRUE (oversized.refused ());
      EXPECT_EQ (oversized.refusal_kind, utils::RefusalKind::OutOfRange);
    }
  EXPECT_TRUE (notified_messages_.empty ());
}

TEST_F (OperationsTest, AppNotifyRefusesInASessionThatCannotShowMessages)
{
  use_environment_without_session_hooks ();

  const auto report = dispatch (
    OperationId{
      "app", "notify"
  },
    { { "message", "Hello" } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unavailable);
}

TEST_F (OperationsTest, AppQuitAsksTheHostToQuit)
{
  const auto report = dispatch (OperationId{ "app", "quit" });

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (quit_request_count_, 1);
  EXPECT_EQ (report.revision_after, report.revision_before);
}

TEST_F (OperationsTest, AppQuitRefusesInASessionWhoseHostCannotQuit)
{
  use_environment_without_session_hooks ();

  const auto report = dispatch (OperationId{ "app", "quit" });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unavailable);
}

// app.run_script and app.check_script refuse with Unavailable in a
// session whose host gave no way to run or to check scripts
TEST_F (OperationsTest, AppScriptOperationsRefuseInASessionWithoutAHook)
{
  use_environment_without_session_hooks ();

  const auto run = dispatch (
    OperationId{
      "app", "run_script"
  },
    { { "source", "return 1;" } });
  ASSERT_TRUE (run.refused ());
  EXPECT_EQ (run.refusal_kind, utils::RefusalKind::Unavailable);

  const auto check = dispatch (
    OperationId{
      "app", "check_script"
  },
    { { "source", "return 1;" } });
  ASSERT_TRUE (check.refused ());
  EXPECT_EQ (check.refusal_kind, utils::RefusalKind::Unavailable);
}

// app.run_script and app.check_script take an empty source, a script
// that does nothing, and pass it to the way the session runs or checks
// scripts
TEST_F (OperationsTest, AppScriptOperationsTakeAnEmptySource)
{
  std::string checked_source = "not emptied";
  std::string run_source = "not emptied";
  environment_ = make_environment (
    transport_.get (),
    SessionHooks{
      .script_run_request =
        [&run_source] (std::string_view source, std::string_view)
        -> std::expected<ScriptRunStart, utils::RefusalReason> {
        run_source = source;
        return std::unexpected (
          utils::RefusalReason{
            .kind = utils::RefusalKind::InvalidState,
            .text = utils::Utf8String::from_utf8_encoded_string (
              "the test runs no script") });
      },
      .script_check_request = [&checked_source] (std::string_view source)
        -> std::optional<ScriptSyntaxError> {
        checked_source = source;
        return std::nullopt;
      } });

  const auto check = dispatch (
    OperationId{
      "app", "check_script"
  },
    { { "source", "" } });
  ASSERT_FALSE (check.refused ()) << check.message;
  EXPECT_TRUE (check.result.at ("errors").empty ());
  EXPECT_TRUE (checked_source.empty ());

  const auto run = dispatch (
    OperationId{
      "app", "run_script"
  },
    { { "source", "" } });
  ASSERT_TRUE (run.refused ()) << run.message;
  EXPECT_EQ (run.refusal_kind, utils::RefusalKind::InvalidState);
  EXPECT_TRUE (run_source.empty ());
}

// The job of app.run_script fails when the way to run scripts reports
// a value that is not JSON text
TEST_F (OperationsTest, AppRunScriptFailsTheJobWhenTheValueIsNotJsonText)
{
  QPromise<QString> promise;
  promise.start ();
  environment_ = make_environment (
    transport_.get (),
    SessionHooks{
      .script_run_request =
        [work = promise.future ()] (std::string_view, std::string_view)
        -> std::expected<ScriptRunStart, utils::RefusalReason> {
        return ScriptRunStart{ .end = work };
      } });

  const auto report = dispatch (
    OperationId{
      "app", "run_script"
  },
    { { "source", "return 1;" } });
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (report.job.has_value ());

  promise.addResult (QStringLiteral ("not JSON text"));
  promise.finish ();
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (environment_->jobs (), report.job->id));

  const auto ended = environment_->jobs ().report_of (report.job->id);
  ASSERT_TRUE (ended.has_value ());
  EXPECT_TRUE (ended->failed ());
  EXPECT_NE (ended->message.find ("not JSON text"), std::string::npos);
  EXPECT_EQ (ended->result, nullptr);
}

// ============================================================================
// project.save / project.save_as / project.load
// ============================================================================

TEST_F (OperationsTest, ProjectOperationsAreControlsThatNeedNoRevision)
{
  for (
    const OperationId id : {
      OperationId{ "project", "save"    },
      OperationId{ "project", "save_as" },
      OperationId{ "project", "load"    }
  })
    {
      const auto * op = operation_registry_.find (id);
      ASSERT_NE (op, nullptr);
      EXPECT_EQ (op->kind (), OperationKind::Control);
      EXPECT_FALSE (op->requires_expected_revision ());
    }
}

// project.save starts a save and reports the directory and the save
// as a running job
TEST_F (OperationsTest, ProjectSaveStartsASaveAndReportsTheDirectoryAndTheJob)
{
  const auto report = dispatch (OperationId{ "project", "save" });

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (save_request_count_, 1);
  EXPECT_EQ (report.result.at ("path").get<std::string> (), "/projects/saved");
  EXPECT_TRUE (report.command_texts.empty ());
  EXPECT_EQ (report.revision_after, report.revision_before);
  ASSERT_TRUE (report.job.has_value ());
  EXPECT_EQ (report.job->kind, "project.save");
  EXPECT_EQ (report.job->state, JobState::Running);
  EXPECT_EQ (report_to_json (report).at ("job"), job_to_json (*report.job));
}

// A session that cannot save refuses, and the refusal starts no job
TEST_F (OperationsTest, ProjectSaveRefusesInASessionThatCannotSave)
{
  use_environment_without_session_hooks ();

  const auto report = dispatch (OperationId{ "project", "save" });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unavailable);
  EXPECT_EQ (save_request_count_, 0);
  EXPECT_FALSE (report.job.has_value ());
  EXPECT_EQ (environment_->jobs ().job_count (), 0u);
}

// The refusal of the session passes through the report; the refused
// call starts no job
TEST_F (OperationsTest, ProjectSaveRefusesWithTheReasonOfTheSession)
{
  save_refusal_ = utils::RefusalReason{
    .kind = utils::RefusalKind::InvalidState,
    .text = utils::Utf8String::from_utf8_encoded_string (
      "a save of the project is already running")
  };

  const auto report = dispatch (OperationId{ "project", "save" });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
  EXPECT_EQ (report.message, "a save of the project is already running");
  EXPECT_FALSE (report.job.has_value ());
}

// project.save_as passes the directory of the copy and the flag to the
// session; the path may name the directory, the project file in it, or
// a path relative to the working directory
TEST_F (OperationsTest, ProjectSaveAsPassesTheDirectoryAndTheFlagToTheSession)
{
  const ProjectDirectory parent (false);
  const auto save_as = [&] (const std::filesystem::path &path, bool overwrite) {
    return dispatch (
      OperationId{
        "project", "save_as"
    },
      { { "path", utils::Utf8String::from_path (path).str () },
        { "overwrite", overwrite } });
  };
  const auto copy = parent.path / "Copy";

  const auto by_directory = save_as (copy, true);
  ASSERT_TRUE (by_directory.applied ()) << by_directory.message;
  EXPECT_EQ (save_as_request_count_, 1);
  EXPECT_EQ (save_as_directory_, copy);
  EXPECT_TRUE (overwrite_existing_);
  // The report names the directory, whatever the caller gave
  EXPECT_EQ (
    by_directory.result.at ("path").get<std::string> (),
    utils::Utf8String::from_path (copy).str ());
  EXPECT_EQ (by_directory.revision_after, by_directory.revision_before);
  EXPECT_TRUE (by_directory.command_texts.empty ());

  const auto with_separator = save_as (copy / "", false);
  ASSERT_TRUE (with_separator.applied ()) << with_separator.message;
  EXPECT_EQ (save_as_directory_, copy);

  const auto by_file = save_as (
    copy
      / structure::project::ProjectPathProvider::get_path (
        structure::project::ProjectPathProvider::ProjectPath::ProjectFile),
    false);
  ASSERT_TRUE (by_file.applied ()) << by_file.message;
  EXPECT_EQ (save_as_request_count_, 3);
  EXPECT_EQ (save_as_directory_, copy);
  EXPECT_FALSE (overwrite_existing_);
  ASSERT_TRUE (by_file.job.has_value ());
  EXPECT_EQ (by_file.job->kind, "project.save_as");

  // A relative path is taken from the working directory as the system
  // reports it
  const test_helpers::ScopedWorkingDirectory working_directory (parent.path);
  const auto relative = save_as ("Relative", false);
  ASSERT_TRUE (relative.applied ()) << relative.message;
  EXPECT_EQ (
    save_as_directory_,
    utils::Utf8String::from_qstring (QDir::currentPath ()).to_path ()
      / "Relative");
}

// project.save_as refuses a path that is an existing file with another
// name than a project file, before the session is asked
TEST_F (OperationsTest, ProjectSaveAsRefusesAFileWithAnotherName)
{
  const ProjectDirectory parent (false);
  const auto             file = parent.path / "notes.txt";
  {
    std::ofstream stream (file);
  }

  const auto report = dispatch (
    OperationId{
      "project", "save_as"
  },
    { { "path", utils::Utf8String::from_path (file).str () },
      { "overwrite", true } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_EQ (save_as_request_count_, 0);
}

TEST_F (OperationsTest, ProjectSaveAsRefusesAMissingOrOversizedParameter)
{
  const auto no_path = dispatch (
    OperationId{
      "project", "save_as"
  },
    { { "overwrite", true } });
  ASSERT_TRUE (no_path.refused ());
  EXPECT_EQ (no_path.refusal_kind, utils::RefusalKind::MissingParameter);

  const auto no_flag = dispatch (
    OperationId{
      "project", "save_as"
  },
    { { "path", "/projects/copy" } });
  ASSERT_TRUE (no_flag.refused ());
  EXPECT_EQ (no_flag.refusal_kind, utils::RefusalKind::MissingParameter);

  const auto oversized = dispatch (
    OperationId{
      "project", "save_as"
  },
    { { "path", std::string (kMaxProjectPathBytes + 1, 'a') },
      { "overwrite", true } });
  ASSERT_TRUE (oversized.refused ());
  EXPECT_EQ (oversized.refusal_kind, utils::RefusalKind::OutOfRange);

  EXPECT_EQ (save_as_request_count_, 0);
}

TEST_F (
  OperationsTest,
  ProjectSaveAsRefusesInASessionThatCannotSaveUnderAnotherDirectory)
{
  use_environment_without_session_hooks ();

  const auto report = dispatch (
    OperationId{
      "project", "save_as"
  },
    { { "path", "/projects/copy" }, { "overwrite", false } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unavailable);
  EXPECT_EQ (save_as_request_count_, 0);
}

// The refusal of the session passes through the report
TEST_F (OperationsTest, ProjectSaveAsRefusesWithTheReasonOfTheSession)
{
  save_as_refusal_ = utils::RefusalReason{
    .kind = utils::RefusalKind::AlreadyExists,
    .text = utils::Utf8String::from_utf8_encoded_string (
      "a project already exists at '/projects/copy'")
  };

  const auto report = dispatch (
    OperationId{
      "project", "save_as"
  },
    { { "path", "/projects/copy" }, { "overwrite", false } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (save_as_request_count_, 1);
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::AlreadyExists);
  EXPECT_EQ (report.message, "a project already exists at '/projects/copy'");
  EXPECT_FALSE (report.job.has_value ());
}

// ============================================================================
// job.get / job.list
// ============================================================================

TEST_F (OperationsTest, TheEnvironmentOwnsOneJobTracker)
{
  EXPECT_EQ (&environment_->jobs (), &environment_->jobs ());
  EXPECT_EQ (environment_->jobs ().job_count (), 0u);
}

TEST_F (OperationsTest, JobQueriesNeedNoRevision)
{
  for (const OperationId id : { kJobGetId, kJobListId })
    {
      const auto * op = operation_registry_.find (id);
      ASSERT_NE (op, nullptr);
      EXPECT_EQ (op->kind (), OperationKind::Query);
      EXPECT_FALSE (op->requires_expected_revision ());
    }
}

// project.save carries its save as a job. job.get returns the report
// of the call as it is now: applied while the save runs and after it
// succeeded, with the job in its current state. The start and the end
// of the job are reported
TEST_F (OperationsTest, ProjectSaveCarriesItsSaveAsAJobThatJobGetFollows)
{
  std::vector<std::string> changed_ids;
  QObject                  listener;
  QObject::connect (
    &environment_->jobs (), &JobTracker::jobChanged, &listener,
    [&changed_ids] (const QString &id) {
      changed_ids.push_back (utils::Utf8String::from_qstring (id).str ());
    });

  const auto report = dispatch (OperationId{ "project", "save" });
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (report.job.has_value ());
  const auto &id = report.job->id;

  const auto job_of = [&] {
    return dispatch (
      OperationId{
        "job", "get"
    },
      { { "id", id } });
  };
  const auto running = job_of ();
  ASSERT_TRUE (running.applied ()) << running.message;
  ASSERT_TRUE (running.job.has_value ());
  EXPECT_EQ (running.job->id, id);
  EXPECT_EQ (running.job->state, JobState::Running);
  EXPECT_EQ (running.result.at ("status"), "applied");
  EXPECT_EQ (
    running.result.at ("result").at ("path").get<std::string> (),
    "/projects/saved");
  EXPECT_EQ (running.revision_after, running.revision_before);

  save_promise_.addResult (QStringLiteral ("/projects/saved/project.zrythm"));
  save_promise_.finish ();
  ASSERT_TRUE (test_helpers::wait_for_job_end (environment_->jobs (), id));

  const auto succeeded = job_of ();
  ASSERT_TRUE (succeeded.applied ()) << succeeded.message;
  ASSERT_TRUE (succeeded.job.has_value ());
  EXPECT_EQ (succeeded.job->state, JobState::Succeeded);
  EXPECT_EQ (succeeded.result.at ("status"), "applied");
  EXPECT_EQ (succeeded.result.at ("job").at ("state"), "succeeded");
  EXPECT_EQ (changed_ids, (std::vector<std::string>{ id, id }));
}

// A save that fails makes its job a failed job, and job.get returns
// an error report with the error as the message and no result
TEST_F (OperationsTest, ProjectSaveCarriesAFailedSaveAsAFailedJob)
{
  const auto report = dispatch (OperationId{ "project", "save" });
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (report.job.has_value ());

  save_promise_.setException (
    std::make_exception_ptr (std::runtime_error ("No space left on device")));
  save_promise_.finish ();
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (environment_->jobs (), report.job->id));

  const auto failed = dispatch (
    OperationId{
      "job", "get"
  },
    { { "id", report.job->id } });
  ASSERT_TRUE (failed.applied ()) << failed.message;
  ASSERT_TRUE (failed.job.has_value ());
  EXPECT_EQ (failed.job->state, JobState::Failed);
  EXPECT_EQ (failed.job->error, "No space left on device");
  EXPECT_EQ (failed.result.at ("status"), "error");
  EXPECT_EQ (failed.result.at ("message"), "No space left on device");
  EXPECT_FALSE (failed.result.contains ("result"));
}

// project.save_as carries its save as a job of its own kind
TEST_F (OperationsTest, ProjectSaveAsCarriesItsSaveAsAJob)
{
  const auto report = dispatch (
    OperationId{
      "project", "save_as"
  },
    { { "path", "/projects/copy" }, { "overwrite", false } });

  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (report.job.has_value ());
  EXPECT_EQ (report.job->kind, "project.save_as");
  EXPECT_EQ (report.job->state, JobState::Running);
  EXPECT_EQ (report_to_json (report).at ("job"), job_to_json (*report.job));
}

// A handler that started asynchronous work and pushed a command the
// stack refused gives an error report that carries the job: the work
// runs, so the session tracks it
TEST_F (OperationsTest, AJobIsAttachedToTheErrorReportOfRefusedPushes)
{
  QPromise<QString> promise;
  promise.start ();
  const OperationId id{ "track", "add_and_bounce" };
  operation_registry_.register_operation (Operation (TypedOperation (
    OperationKind::Edit, id, "Add a track and start a bounce",
    std::array<ParamSpec, 0>{}, "Returns nothing. The call starts a job.",
    [work = promise.future ()] (OperationContext &ctx) -> OperationReport {
      auto &env = ctx.environment ();
      auto  track_ref = env.track_factory ().create_empty_track (
        structure::tracks::Track::Type::Audio);
      EXPECT_FALSE (ctx.push_command (
        std::make_unique<commands::AddEmptyTrackCommand> (
          env.track_collection (), track_ref)));
      return ctx.job_started (work);
    })));
  // the stack refuses every command of the next dispatch
  drop_push_requests_from_ = 1;
  const auto count_before = track_collection_->track_count ();

  const auto report = dispatch (id);

  ASSERT_TRUE (report.failed ());
  ASSERT_TRUE (report.job.has_value ());
  EXPECT_EQ (report.job->kind, "track.add_and_bounce");
  EXPECT_EQ (environment_->jobs ().job_count (), 1u);
  EXPECT_EQ (track_collection_->track_count (), count_before);
  const auto started = environment_->jobs ().report_of (report.job->id);
  ASSERT_TRUE (started.has_value ());
  EXPECT_TRUE (started->failed ());
  EXPECT_EQ (started->job->state, JobState::Running);
}

namespace
{

/** The id of the operation the job completion tests register. */
constexpr OperationId kAddAndBounceId{ "track", "add_and_bounce" };

/**
 * Registers an operation that adds a track, starts the work of @p
 * work, and renames the track when the work ended without an error.
 */
void
register_add_and_bounce (OperationRegistry &registry, QFuture<QString> work)
{
  registry.register_operation (Operation (TypedOperation (
    OperationKind::Edit, kAddAndBounceId, "Add a track and start a bounce",
    std::array<ParamSpec, 0>{},
    "Returns the UUID of the added track under `track`. The call starts "
    "a job; after the job succeeded, the report of the job also holds "
    "`bounced` set to true.",
    [work_future = std::move (work)] (OperationContext &ctx) -> OperationReport {
      auto &env = ctx.environment ();
      auto  track_ref = env.track_factory ().create_empty_track (
        structure::tracks::Track::Type::Audio);
      EXPECT_TRUE (ctx.push_command (
        std::make_unique<commands::AddEmptyTrackCommand> (
          env.track_collection (), track_ref)));
      const auto track_uuid = uuid_to_string (*track_ref.get ());
      ctx.note_affected (track_uuid, "track");
      return ctx.job_started (
        work_future,
        nlohmann::json{
          { "track", track_uuid }
      },
        [track_ref, track_uuid] (OperationContext &completion) {
          EXPECT_TRUE (completion.push_command (
            std::make_unique<commands::RenameTrackCommand> (
              *track_ref.get (), "Bounced")));
          completion.note_affected (track_uuid, "track");
          return completion.applied (
            nlohmann::json{
              { "track",   track_uuid },
              { "bounced", true       }
          });
        });
    })));
}

} // namespace

// A handler whose work ends with an edit puts the edit in the
// completion of its job: while the work runs nothing of the edit
// happened, and when it ended the commands and the objects of the
// completion are in the report of the job and its result replaced the
// one the handler returned
TEST_F (OperationsTest, AJobCompletionAddsItsEditToTheReportOfTheJob)
{
  QPromise<QString> promise;
  promise.start ();
  register_add_and_bounce (operation_registry_, promise.future ());
  const auto undo_count = undo_stack_->count ();

  const auto report = dispatch (kAddAndBounceId);
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (report.job.has_value ());
  EXPECT_EQ (report.job->kind, "track.add_and_bounce");
  EXPECT_EQ (report.job->state, JobState::Running);
  ASSERT_EQ (report.command_texts.size (), 1);
  ASSERT_EQ (report.affected_objects.size (), 1);
  EXPECT_FALSE (report.result.contains ("bounced"));
  const auto track_uuid = report.result.at ("track").get<std::string> ();
  auto *     track = environment_->find_track (*parse_uuid (track_uuid));
  ASSERT_NE (track, nullptr);
  EXPECT_NE (track->name (), QString ("Bounced"));

  promise.addResult (QStringLiteral ("bounced"));
  promise.finish ();
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (environment_->jobs (), report.job->id));

  const auto job = environment_->jobs ().find (report.job->id);
  ASSERT_TRUE (job.has_value ());
  EXPECT_EQ (job->state, JobState::Succeeded);
  EXPECT_EQ (track->name (), QString ("Bounced"));
  const auto ended = environment_->jobs ().report_of (report.job->id);
  ASSERT_TRUE (ended.has_value ());
  EXPECT_TRUE (ended->applied ());
  EXPECT_EQ (
    ended->result,
    (nlohmann::json{
      { "track",   track_uuid },
      { "bounced", true       }
  }));
  ASSERT_EQ (ended->command_texts.size (), 2);
  EXPECT_EQ (ended->command_texts.back (), "Rename Track");
  ASSERT_EQ (ended->affected_objects.size (), 2);
  EXPECT_EQ (ended->revision_before, report.revision_before);
  EXPECT_EQ (ended->revision_after, undo_stack_->revision ());
  EXPECT_GT (ended->revision_after, report.revision_after);
  // the edit of the completion is an undo step of its own
  EXPECT_EQ (undo_stack_->count (), undo_count + 2);
}

// The completion runs in the call when the work ended before the
// handler returned, so the edit is in the report of the call and the
// report carries no job
TEST_F (OperationsTest, AJobCompletionRunsInTheCallWhenTheWorkAlreadyEnded)
{
  QPromise<QString> promise;
  promise.start ();
  promise.addResult (QStringLiteral ("bounced"));
  promise.finish ();
  register_add_and_bounce (operation_registry_, promise.future ());
  const auto undo_count = undo_stack_->count ();

  const auto report = dispatch (kAddAndBounceId);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_FALSE (report.job.has_value ());
  ASSERT_TRUE (report.result.contains ("track"));
  EXPECT_TRUE (report.result.at ("bounced").get<bool> ());
  ASSERT_EQ (report.command_texts.size (), 2);
  EXPECT_EQ (report.command_texts.back (), "Rename Track");
  EXPECT_EQ (report.affected_objects.size (), 2);
  EXPECT_EQ (undo_stack_->count (), undo_count + 2);
  EXPECT_EQ (environment_->jobs ().job_count (), 0u);
}

// A completion that reports an error fails the job with the message of
// the error, and the report of the job is an error report
TEST_F (OperationsTest, AJobCompletionThatReportsAnErrorFailsTheJob)
{
  QPromise<QString> promise;
  promise.start ();
  const OperationId id{ "plugin", "add_failing" };
  operation_registry_.register_operation (Operation (TypedOperation (
    OperationKind::Edit, id, "Add a plugin that fails to instantiate",
    std::array<ParamSpec, 0>{},
    "Returns `7c0d3f4e` under `plugin`. The call starts a job that "
    "fails when the work ended.",
    [work = promise.future ()] (OperationContext &ctx) -> OperationReport {
      return ctx.job_started (
        work,
        nlohmann::json{
          { "plugin", "7c0d3f4e" }
      },
        [] (OperationContext &completion) {
          return completion.error (
            "the plugin 'Broken' failed to instantiate: no such module");
        });
    })));

  const auto report = dispatch (id);
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (report.job.has_value ());

  promise.addResult (QStringLiteral (""));
  promise.finish ();
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (environment_->jobs (), report.job->id));

  const auto job = environment_->jobs ().find (report.job->id);
  ASSERT_TRUE (job.has_value ());
  EXPECT_EQ (job->state, JobState::Failed);
  EXPECT_EQ (
    job->error, "the plugin 'Broken' failed to instantiate: no such module");
  const auto ended = environment_->jobs ().report_of (report.job->id);
  ASSERT_TRUE (ended.has_value ());
  EXPECT_TRUE (ended->failed ());
  EXPECT_EQ (
    ended->message, "the plugin 'Broken' failed to instantiate: no such module");
  EXPECT_TRUE (ended->result.is_null ());
}

// A completion whose stack refused a command gives an error report, so
// the job ends failed with the message of that report
TEST_F (OperationsTest, AJobCompletionWithARefusedPushFailsTheJob)
{
  QPromise<QString> promise;
  promise.start ();
  const OperationId id{ "track", "add_later" };
  operation_registry_.register_operation (Operation (TypedOperation (
    OperationKind::Edit, id, "Add a track when the work ended",
    std::array<ParamSpec, 0>{},
    "Returns nothing. The call starts a job that adds the track when "
    "the work ended.",
    [work = promise.future ()] (OperationContext &ctx) -> OperationReport {
      return ctx.job_started (work, nullptr, [] (OperationContext &completion) {
        auto &env = completion.environment ();
        auto  track_ref = env.track_factory ().create_empty_track (
          structure::tracks::Track::Type::Audio);
        EXPECT_FALSE (completion.push_command (
          std::make_unique<commands::AddEmptyTrackCommand> (
            env.track_collection (), track_ref)));
        return completion.applied ();
      });
    })));
  // the stack refuses the command of the completion
  drop_push_requests_from_ = 1;
  const auto track_count = track_collection_->track_count ();

  const auto report = dispatch (id);
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (report.job.has_value ());

  promise.finish ();
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (environment_->jobs (), report.job->id));

  const auto job = environment_->jobs ().find (report.job->id);
  ASSERT_TRUE (job.has_value ());
  EXPECT_EQ (job->state, JobState::Failed);
  EXPECT_NE (job->error.find ("refused 1"), std::string::npos);
  const auto ended = environment_->jobs ().report_of (report.job->id);
  ASSERT_TRUE (ended.has_value ());
  EXPECT_TRUE (ended->failed ());
  EXPECT_TRUE (ended->result.is_null ());
  EXPECT_EQ (track_collection_->track_count (), track_count);
}

// A completion that pushed a command before it reported an error
// leaves the command and the revision after it in the report of the
// failed job
TEST_F (OperationsTest, AJobCompletionThatFailsAfterAPushKeepsWhatRanInTheReport)
{
  QPromise<QString> promise;
  promise.start ();
  const OperationId id{ "track", "rename_then_fail" };
  operation_registry_.register_operation (Operation (TypedOperation (
    OperationKind::Edit, id, "Rename a track, then fail when the work ended",
    std::array<ParamSpec, 0>{},
    "Returns nothing. The call starts a job that renames the track and "
    "then fails when the work ended.",
    [work = promise.future ()] (OperationContext &ctx) -> OperationReport {
      auto &env = ctx.environment ();
      auto  track_ref = env.track_factory ().create_empty_track (
        structure::tracks::Track::Type::Audio);
      EXPECT_TRUE (ctx.push_command (
        std::make_unique<commands::AddEmptyTrackCommand> (
          env.track_collection (), track_ref)));
      return ctx.job_started (
        work, nullptr, [track_ref] (OperationContext &completion) {
          EXPECT_TRUE (completion.push_command (
            std::make_unique<commands::RenameTrackCommand> (
              *track_ref.get (), "Renamed")));
          return completion.error ("the step after the rename failed");
        });
    })));
  const auto undo_count = undo_stack_->count ();

  const auto report = dispatch (id);
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (report.job.has_value ());
  const auto commands_of_the_call = report.command_texts;

  promise.finish ();
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (environment_->jobs (), report.job->id));

  const auto job = environment_->jobs ().find (report.job->id);
  ASSERT_TRUE (job.has_value ());
  EXPECT_EQ (job->state, JobState::Failed);
  EXPECT_EQ (job->error, "the step after the rename failed");
  const auto ended = environment_->jobs ().report_of (report.job->id);
  ASSERT_TRUE (ended.has_value ());
  ASSERT_TRUE (ended->failed ());
  EXPECT_TRUE (ended->result.is_null ());
  // the command of the handler and the command of the completion ran
  auto ran = commands_of_the_call;
  ran.emplace_back ("Rename Track");
  EXPECT_EQ (ended->command_texts, ran);
  EXPECT_EQ (ended->revision_before, report.revision_before);
  EXPECT_EQ (ended->revision_after, undo_stack_->revision ());
  EXPECT_GT (ended->revision_after, report.revision_after);
  EXPECT_EQ (undo_stack_->count (), undo_count + 2);
}

// job.get refuses an id that is not a UUID, a missing id and an id
// that names no job
TEST_F (OperationsTest, JobGetRefusesAnIdThatIsNoUUIDAndAnUnknownJob)
{
  const auto not_a_uuid = dispatch (
    OperationId{
      "job", "get"
  },
    { { "id", "not-a-uuid" } });
  ASSERT_TRUE (not_a_uuid.refused ());
  EXPECT_EQ (not_a_uuid.refusal_kind, utils::RefusalKind::InvalidParameter);

  const auto missing = dispatch (OperationId{ "job", "get" });
  ASSERT_TRUE (missing.refused ());
  EXPECT_EQ (missing.refusal_kind, utils::RefusalKind::MissingParameter);

  const auto unknown = dispatch (
    OperationId{
      "job", "get"
  },
    { { "id", "00000000-0000-0000-0000-000000000001" } });
  ASSERT_TRUE (unknown.refused ());
  EXPECT_EQ (unknown.refusal_kind, utils::RefusalKind::NotFound);
}

// job.list lists the jobs in start order, one page at a time, and
// states whether the jobs changed since the cursor was made
TEST_F (OperationsTest, JobListListsTheJobsInStartOrderOnePageAtATime)
{
  const auto first = dispatch (OperationId{ "project", "save" });
  const auto second = dispatch (
    OperationId{
      "project", "save_as"
  },
    { { "path", "/projects/copy" }, { "overwrite", false } });
  const auto third = dispatch (OperationId{ "project", "save" });
  ASSERT_TRUE (first.applied ()) << first.message;
  ASSERT_TRUE (second.applied ()) << second.message;
  ASSERT_TRUE (third.applied ()) << third.message;
  ASSERT_TRUE (first.job.has_value ());
  ASSERT_TRUE (second.job.has_value ());
  ASSERT_TRUE (third.job.has_value ());

  const auto all = dispatch (OperationId{ "job", "list" });
  ASSERT_TRUE (all.applied ()) << all.message;
  EXPECT_EQ (
    all.result.at ("items"),
    nlohmann::json::array (
      { job_to_json (*first.job), job_to_json (*second.job),
        job_to_json (*third.job) }));
  EXPECT_EQ (all.result.at ("total_count"), 3);
  // a page covering the whole list carries no cursor
  EXPECT_TRUE (all.result.at ("next_cursor").is_null ());
  EXPECT_FALSE (all.result.at ("revision_changed").get<bool> ());

  const auto page = dispatch (
    OperationId{
      "job", "list"
  },
    { { "limit", 2 } });
  ASSERT_TRUE (page.applied ()) << page.message;
  EXPECT_EQ (page.result.at ("items").size (), 2u);
  EXPECT_EQ (page.result.at ("total_count"), 3);
  ASSERT_FALSE (page.result.at ("next_cursor").is_null ());
  EXPECT_FALSE (page.result.at ("revision_changed").get<bool> ());

  // the saves end before the next page is read
  save_promise_.addResult (QStringLiteral ("/projects/saved"));
  save_promise_.finish ();
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (environment_->jobs (), first.job->id));
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (environment_->jobs (), second.job->id));
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (environment_->jobs (), third.job->id));
  const auto rest = dispatch (
    OperationId{
      "job", "list"
  },
    { { "limit", 2 },
      { "cursor", page.result.at ("next_cursor").get<std::string> () } });
  ASSERT_TRUE (rest.applied ()) << rest.message;
  // the page shows the job as it is now
  const auto third_now = environment_->jobs ().find (third.job->id);
  ASSERT_TRUE (third_now.has_value ());
  EXPECT_EQ (third_now->state, JobState::Succeeded);
  EXPECT_EQ (
    rest.result.at ("items"),
    nlohmann::json::array ({ job_to_json (*third_now) }));
  EXPECT_TRUE (rest.result.at ("next_cursor").is_null ());
  EXPECT_EQ (rest.result.at ("total_count"), 3);
  EXPECT_TRUE (rest.result.at ("revision_changed").get<bool> ());
}

TEST_F (OperationsTest, ProjectLoadPassesTheDirectoryAndTheFlagToTheHost)
{
  const ProjectDirectory project;
  const auto load = [&] (const std::filesystem::path &path, bool discard) {
    return dispatch (
      OperationId{
        "project", "load"
    },
      { { "path", utils::Utf8String::from_path (path).str () },
        { "discard_unsaved_changes", discard } });
  };

  const auto by_file = load (project.project_file (), true);
  ASSERT_TRUE (by_file.applied ()) << by_file.message;
  EXPECT_EQ (load_request_count_, 1);
  EXPECT_EQ (loaded_dir_, project.path);
  EXPECT_TRUE (discard_unsaved_changes_);
  // The report names the project directory, whatever the caller gave
  EXPECT_EQ (
    by_file.result.at ("path").get<std::string> (),
    utils::Utf8String::from_path (project.path).str ());
  EXPECT_EQ (by_file.revision_after, by_file.revision_before);

  const auto by_directory = load (project.path, false);
  ASSERT_TRUE (by_directory.applied ()) << by_directory.message;
  EXPECT_EQ (load_request_count_, 2);
  EXPECT_FALSE (discard_unsaved_changes_);
}

// A path that names no project is refused before the host is asked
TEST_F (OperationsTest, ProjectLoadRefusesAPathThatNamesNoProject)
{
  const ProjectDirectory empty (false);
  const ProjectDirectory other_files (false);
  {
    std::ofstream file (other_files.path / "notes.txt");
  }

  const auto refused = [&] (const std::filesystem::path &path) {
    const auto report = dispatch (
      OperationId{
        "project", "load"
    },
      { { "path", utils::Utf8String::from_path (path).str () },
        { "discard_unsaved_changes", false } });
    EXPECT_TRUE (report.refused ()) << path << ": " << report.message;
    EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound) << path;
  };
  refused (empty.path);
  refused (other_files.path);
  refused (other_files.path / "missing");
  refused (other_files.path / "notes.txt");

  EXPECT_EQ (load_request_count_, 0);
}

TEST_F (OperationsTest, ProjectLoadRefusesAMissingOrOversizedParameter)
{
  const ProjectDirectory project;

  const auto no_path = dispatch (
    OperationId{
      "project", "load"
  },
    { { "discard_unsaved_changes", true } });
  ASSERT_TRUE (no_path.refused ());
  EXPECT_EQ (no_path.refusal_kind, utils::RefusalKind::MissingParameter);

  const auto no_flag = dispatch (
    OperationId{
      "project", "load"
  },
    { { "path", utils::Utf8String::from_path (project.path).str () } });
  ASSERT_TRUE (no_flag.refused ());
  EXPECT_EQ (no_flag.refusal_kind, utils::RefusalKind::MissingParameter);

  const auto oversized = dispatch (
    OperationId{
      "project", "load"
  },
    { { "path", std::string (kMaxProjectPathBytes + 1, 'a') },
      { "discard_unsaved_changes", true } });
  ASSERT_TRUE (oversized.refused ());
  EXPECT_EQ (oversized.refusal_kind, utils::RefusalKind::OutOfRange);

  EXPECT_EQ (load_request_count_, 0);
}

TEST_F (OperationsTest, ProjectLoadRefusesInASessionWhoseHostCannotOpenOne)
{
  use_environment_without_session_hooks ();
  const ProjectDirectory project;

  const auto report = dispatch (
    OperationId{
      "project", "load"
  },
    { { "path", utils::Utf8String::from_path (project.path).str () },
      { "discard_unsaved_changes", false } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unavailable);
}

// The refusal of the host passes through the report
TEST_F (OperationsTest, ProjectLoadRefusesWithTheReasonOfTheHost)
{
  const ProjectDirectory project;
  load_refusal_ = utils::RefusalReason{
    .kind = utils::RefusalKind::InvalidState,
    .text = utils::Utf8String::from_utf8_encoded_string (
      "another project is already being opened")
  };

  const auto report = dispatch (
    OperationId{
      "project", "load"
  },
    { { "path", utils::Utf8String::from_path (project.path).str () },
      { "discard_unsaved_changes", false } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (load_request_count_, 1);
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
  EXPECT_EQ (report.message, "another project is already being opened");
}

// ============================================================================
// selection.get / SelectionRef
// ============================================================================

TEST_F (OperationsTest, SelectionGetReturnsTheItemsOfTheScope)
{
  selected (SelectionScope::MidiEditor).push_back ({ "uuid-1", "midi_note" });
  selected (SelectionScope::Track).push_back ({ "uuid-2", "track" });

  const auto report = dispatch (
    OperationId{
      "selection", "get"
  },
    { { "scope", "midi_editor" } });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &items = report.result.at ("items");
  ASSERT_EQ (items.size (), 1);
  EXPECT_EQ (items.at (0).at ("uuid").get<std::string> (), "uuid-1");
  EXPECT_EQ (items.at (0).at ("kind").get<std::string> (), "midi_note");
  EXPECT_EQ (report.revision_after, report.revision_before);

  // a scope with no selected object returns an empty list
  const auto empty = dispatch (
    OperationId{
      "selection", "get"
  },
    { { "scope", "timeline" } });
  ASSERT_TRUE (empty.applied ());
  EXPECT_TRUE (empty.result.at ("items").empty ());
}

TEST_F (OperationsTest, SelectionGetRefusesAMissingOrUnknownScope)
{
  const auto missing = dispatch ({ "selection", "get" });
  ASSERT_TRUE (missing.refused ());
  EXPECT_EQ (missing.refusal_kind, utils::RefusalKind::MissingParameter);

  const auto unknown = dispatch (
    OperationId{
      "selection", "get"
  },
    { { "scope", "piano_roll" } });
  ASSERT_TRUE (unknown.refused ());
  EXPECT_EQ (unknown.refusal_kind, utils::RefusalKind::InvalidParameter);
  // the reason names the scopes that exist
  EXPECT_NE (unknown.message.find ("midi_editor"), std::string::npos);
}

TEST_F (OperationsTest, SelectionGetRefusesInASessionWithoutViews)
{
  use_environment_without_session_hooks ();

  const auto report = dispatch (
    OperationId{
      "selection", "get"
  },
    { { "scope", "timeline" } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unavailable);
}

TEST_F (OperationsTest, SelectionScopeSchemaListsTheWireNames)
{
  const auto schema =
    operation_registry_.find ({ "selection", "get" })
      ->tool_definition ("selection_get")
      .at ("inputSchema")
      .at ("properties")
      .at ("scope");
  EXPECT_EQ (schema.at ("type").get<std::string> (), "string");
  EXPECT_EQ (
    schema.at ("enum").get<std::vector<std::string>> (),
    (std::vector<std::string>{
      "timeline", "midi_editor", "automation_editor", "chord_editor",
      "audio_editor", "track", "plugin" }));
}

TEST_F (OperationsTest, SelectionRefResolvesItsScopeWhenTheOperationRuns)
{
  // a query that returns the UUIDs of the timeline selection it receives
  const auto echo_selection = TypedOperation (
    OperationKind::Query, OperationId{ "test", "echo_selection" },
    "Return the selected timeline objects",
    std::array<ParamSpec, 1>{
      { { "objects", "The selected timeline objects" } } },
    "Returns the UUIDs of the selected timeline objects under `uuids`.",
    [] (OperationContext &ctx, SelectionRef<SelectionScope::Timeline> objects)
      -> OperationReport {
      auto uuids = nlohmann::json::array ();
      for (const auto &item : objects.items ())
        {
          uuids.push_back (item.uuid);
        }
      return ctx.applied (
        nlohmann::json{
          { "uuids", std::move (uuids) }
      });
    });
  operation_registry_.register_operation (Operation (echo_selection));
  selected (SelectionScope::Timeline) = {
    { "uuid-a", "midi_clip" },
    { "uuid-b", "marker"    }
  };
  selected (SelectionScope::Track) = {
    { "uuid-c", "track" }
  };
  const OperationId              id{ "test", "echo_selection" };
  const std::vector<std::string> timeline_uuids{ "uuid-a", "uuid-b" };

  // an absent argument resolves to the selection of the declared scope
  auto report = dispatch (id);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (
    report.result.at ("uuids").get<std::vector<std::string>> (), timeline_uuids);

  // a value is refused: the parameter takes its objects from the session
  report = dispatch (
    id,
    {
      { "objects", "uuid-c" }
  });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  // an in-process caller passes the selection it holds
  operations::OperationDispatcher dispatcher (
    operation_registry_, *environment_);
  const auto direct = dispatcher.invoke (
    echo_selection,
    std::vector<ObjectRef>{
      { "uuid-z", "marker" }
  });
  ASSERT_TRUE (direct.applied ());
  EXPECT_EQ (
    direct.result.at ("uuids").get<std::vector<std::string>> (),
    (std::vector<std::string>{ "uuid-z" }));

  // a session without views cannot resolve the scope
  use_environment_without_session_hooks ();
  report = dispatch (id);
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unavailable);
}

// ============================================================================
// Transactions over dispatched edits
// ============================================================================

TEST_F (OperationsTest, DispatchedEditsCommitAsOneUndoStep)
{
  auto * track = add_audio_track_directly ();
  track->setName ("Original");

  auto tx = undo_stack_->begin_transaction (QStringLiteral ("Batch rename"));
  auto first = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) }, { "new_name", "Intro" } });
  ASSERT_TRUE (first.applied ()) << first.message;
  auto second = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) }, { "new_name", "Drums" } });
  ASSERT_TRUE (second.applied ()) << second.message;
  ASSERT_TRUE (tx->commit ());

  EXPECT_EQ (track->name (), QString ("Drums"));
  EXPECT_EQ (undo_stack_->count (), 1);
  undo_stack_->undo ();
  EXPECT_EQ (track->name (), QString ("Original"));
}

TEST_F (OperationsTest, DispatchedEditsAbortLeavesProjectUnchanged)
{
  auto * track = add_audio_track_directly ();
  track->setName ("Original");

  auto tx = undo_stack_->begin_transaction (QStringLiteral ("Batch rename"));
  dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) }, { "new_name", "Intro" } });
  const auto revision_before_abort = undo_stack_->revision ();
  ASSERT_TRUE (tx->abort ());

  EXPECT_EQ (track->name (), QString ("Original"));
  EXPECT_EQ (undo_stack_->count (), 0);
  // the revision keeps counting forward after the abort
  EXPECT_GT (undo_stack_->revision (), revision_before_abort);
}

TEST_F (OperationsTest, TransactionAbortsAfterMidwayRefusal)
{
  auto * track = add_audio_track_directly ();
  track->setName ("Original");

  auto tx = undo_stack_->begin_transaction (QStringLiteral ("Batch rename"));
  auto applied = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) }, { "new_name", "Intro" } });
  ASSERT_TRUE (applied.applied ());
  auto refused = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) },
      { "new_name", std::string ("Bad\xC3\x28 name") } });
  ASSERT_TRUE (refused.refused ());
  ASSERT_TRUE (tx->abort ());

  EXPECT_EQ (track->name (), QString ("Original"));
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (OperationsTest, InTransactionEditsThreadExpectedRevisionsFromReports)
{
  auto * track = add_audio_track_directly ();
  track->setName ("Original");

  auto tx = undo_stack_->begin_transaction (QStringLiteral ("Batch rename"));
  auto first = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) }, { "new_name", "Intro" } });
  ASSERT_TRUE (first.applied ()) << first.message;

  // the first push moved the revision, so the revision from before the
  // transaction is stale now
  auto stale = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) }, { "new_name", "Drums" } },
    DispatchOptions{ .expected_revision = first.revision_before });
  EXPECT_TRUE (stale.refused ());

  // each report's revision_after is the revision the next call must pass
  auto second = dispatch (
    OperationId{
      "track", "set_name"
  },
    { { "track", uuid_of (*track) }, { "new_name", "Drums" } },
    DispatchOptions{ .expected_revision = first.revision_after });
  ASSERT_TRUE (second.applied ()) << second.message;

  ASSERT_TRUE (tx->commit ());
  EXPECT_EQ (track->name (), QString ("Drums"));
}

// ============================================================================
// Transactions of the transaction operations
// ============================================================================

namespace
{

/**
 * Checks that @p report is a refusal with InvalidState whose message
 * holds @p reason.
 */
void
expect_invalid_state (const OperationReport &report, std::string_view reason)
{
  EXPECT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState)
    << report.message;
  EXPECT_NE (report.message.find (reason), std::string::npos) << report.message;
}

} // namespace

// transaction.begin gives an id, and the tracker holds the open
// transaction with its label and its owner. The edits that follow are
// one undo step under the label once the owner commits. Without a
// label the step is named "Transaction".
TEST_F (OperationsTest, ATransactionOfACallerGroupsItsEditsIntoOneUndoStep)
{
  auto * first = add_audio_track_directly ();
  auto * second = add_audio_track_directly ();
  first->setName ("First");
  second->setName ("Second");
  const auto caller = make_caller ("the test caller");
  auto      &groups = environment_->transactions ();

  const auto id = begin_transaction_as (caller);
  ASSERT_FALSE (id.empty ());
  const auto &open = groups.open ();
  ASSERT_TRUE (open.has_value ());
  EXPECT_EQ (open->id, id);
  EXPECT_EQ (open->label.view (), "Batch rename");
  EXPECT_EQ (open->owner, caller);
  EXPECT_EQ (open->purpose, TransactionTracker::Purpose::Transaction);
  EXPECT_TRUE (undo_stack_->macroActive ());

  ASSERT_TRUE (rename_as (*first, "Intro", caller).applied ());
  ASSERT_TRUE (rename_as (*second, "Verse", caller).applied ());
  // The edits are one entry of the history, and nothing can be undone
  // until the transaction ends.
  EXPECT_EQ (undo_stack_->count (), 1);
  EXPECT_FALSE (undo_stack_->canUndo ());
  const auto committed = dispatch (
    kTransactionCommitId,
    {
      { "id", id }
  },
    DispatchOptions{ .caller = caller });
  ASSERT_TRUE (committed.applied ()) << committed.message;
  EXPECT_EQ (committed.result.at ("id"), id);
  EXPECT_FALSE (groups.open ().has_value ());
  ASSERT_EQ (undo_stack_->count (), 1);
  EXPECT_EQ (undo_stack_->text (0), QString ("Batch rename"));
  EXPECT_TRUE (undo_stack_->canUndo ());

  // Without a label the undo step is named "Transaction".
  const auto unnamed = dispatch (
    kTransactionBeginId, nlohmann::json::object (),
    DispatchOptions{ .caller = caller });
  ASSERT_TRUE (unnamed.applied ()) << unnamed.message;
  ASSERT_TRUE (rename_as (*first, "Second edit", caller).applied ());
  ASSERT_TRUE (
    dispatch (
      kTransactionCommitId,
      {
        { "id", unnamed.result.at ("id") }
  },
      DispatchOptions{ .caller = caller })
      .applied ());
  ASSERT_EQ (undo_stack_->count (), 2);
  EXPECT_EQ (undo_stack_->text (1), QString ("Transaction"));

  // Each transaction is one undo step.
  ASSERT_TRUE (undo_stack_->undo ());
  EXPECT_EQ (first->name (), QString ("Intro"));
  EXPECT_EQ (second->name (), QString ("Verse"));
  ASSERT_TRUE (undo_stack_->undo ());
  EXPECT_EQ (first->name (), QString ("First"));
  EXPECT_EQ (second->name (), QString ("Second"));
}

// While a transaction is open, its owner cannot begin another and
// another caller cannot begin one. Each refusal names the reason, and
// the open transaction stays.
TEST_F (OperationsTest, OnlyOneTransactionIsOpenAtATime)
{
  const auto owner = make_caller ("the owner");
  const auto other = make_caller ("the other caller");
  const auto id = begin_transaction_as (owner);
  ASSERT_FALSE (id.empty ());

  expect_invalid_state (
    dispatch (
      kTransactionBeginId, nlohmann::json::object (),
      DispatchOptions{ .caller = owner }),
    "commit or abort it");
  expect_invalid_state (
    dispatch (
      kTransactionBeginId, nlohmann::json::object (),
      DispatchOptions{ .caller = other }),
    "a transaction of the owner is open");

  EXPECT_EQ (environment_->transactions ().open_id (), id);
}

// While a transaction is open, the edits of a dispatch that names no
// caller, of another caller and of a typed invocation are refused with
// a message that names the owner, and the revision stays. The other
// kinds pass for every caller, and the owner edits.
TEST_F (OperationsTest, EditsOfOtherCallersAreRefusedWhileATransactionIsOpen)
{
  auto * track = add_audio_track_directly ();
  track->setName ("Original");
  const auto owner = make_caller ("the owner");
  const auto other = make_caller ("the other caller");
  const auto id = begin_transaction_as (owner);
  ASSERT_FALSE (id.empty ());
  const auto revision = undo_stack_->revision ();

  const auto expects_refusal = [&] (const OperationReport &report) {
    expect_invalid_state (report, "a transaction of the owner is open");
    EXPECT_EQ (report.revision_after, revision);
  };
  expects_refusal (rename_as (*track, "No caller"));
  expects_refusal (rename_as (*track, "Other caller", other));

  // A typed invocation names no caller.
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  expects_refusal (dispatcher.invoke (
    track_set_name_operation (), track, utils::Utf8String (u8"Typed")));
  EXPECT_EQ (track->name (), QString ("Original"));

  // A query and a control call of another caller pass.
  const auto listed = dispatch (
    OperationId{ "track", "list" }, nlohmann::json::object (),
    DispatchOptions{ .caller = other });
  EXPECT_TRUE (listed.applied ()) << listed.message;
  const auto logged = dispatch (
    OperationId{
      "app", "log"
  },
    { { "message", "Hello from the other caller" } },
    DispatchOptions{ .caller = other });
  EXPECT_TRUE (logged.applied ()) << logged.message;
  EXPECT_EQ (undo_stack_->revision (), revision);

  // The owner edits.
  ASSERT_TRUE (rename_as (*track, "Intro", owner).applied ());
  EXPECT_EQ (track->name (), QString ("Intro"));
}

// A transaction ends only with the id of its begin and as the caller
// that began it: another id is not found, and another caller or a
// dispatch that names no caller is refused. The transaction stays
// open until its owner ends it.
TEST_F (OperationsTest, ATransactionEndsOnlyWithItsIdAndItsCaller)
{
  const auto owner = make_caller ("the owner");
  const auto other = make_caller ("the other caller");
  const auto id = begin_transaction_as (owner);
  ASSERT_FALSE (id.empty ());
  const auto revision = undo_stack_->revision ();

  const auto unknown_id =
    utils::Utf8String::from_qstring (
      QUuid::createUuid ().toString (QUuid::WithoutBraces))
      .str ();
  const auto unknown = dispatch (
    kTransactionCommitId,
    {
      { "id", unknown_id }
  },
    DispatchOptions{ .caller = owner });
  EXPECT_TRUE (unknown.refused ()) << unknown.message;
  EXPECT_EQ (unknown.refusal_kind, utils::RefusalKind::NotFound);
  EXPECT_NE (
    unknown.message.find ("no transaction with the id"), std::string::npos);

  for (const auto &end_id : { kTransactionCommitId, kTransactionAbortId })
    {
      expect_invalid_state (
        dispatch (
          end_id,
          {
            { "id", id }
      },
          DispatchOptions{ .caller = other }),
        "a transaction of the owner is open");
      expect_invalid_state (
        dispatch (
          end_id,
          {
            { "id", id }
      }),
        "only the caller that began it may end it");
    }
  EXPECT_EQ (environment_->transactions ().open_id (), id);
  EXPECT_EQ (undo_stack_->revision (), revision);

  // The owner ends it.
  const auto aborted = dispatch (
    kTransactionAbortId,
    {
      { "id", id }
  },
    DispatchOptions{ .caller = owner });
  ASSERT_TRUE (aborted.applied ()) << aborted.message;
  EXPECT_EQ (aborted.result.at ("id"), id);
  EXPECT_FALSE (environment_->transactions ().open ().has_value ());
}

// An aborted transaction reverts its edits and leaves no entry in the
// history and nothing to redo. The revision moves on.
TEST_F (OperationsTest, AnAbortedTransactionLeavesNoEntry)
{
  auto * track = add_audio_track_directly ();
  track->setName ("Original");
  const auto caller = make_caller ("the test caller");
  const auto revision_before = undo_stack_->revision ();
  const auto id = begin_transaction_as (caller);
  ASSERT_FALSE (id.empty ());
  ASSERT_TRUE (rename_as (*track, "Intro", caller).applied ());

  const auto aborted = dispatch (
    kTransactionAbortId,
    {
      { "id", id }
  },
    DispatchOptions{ .caller = caller });
  ASSERT_TRUE (aborted.applied ()) << aborted.message;
  EXPECT_EQ (track->name (), QString ("Original"));
  EXPECT_EQ (undo_stack_->count (), 0);
  EXPECT_FALSE (undo_stack_->canRedo ());
  EXPECT_GT (undo_stack_->revision (), revision_before);
  EXPECT_FALSE (environment_->transactions ().open ().has_value ());

  // The history takes edits again.
  ASSERT_TRUE (rename_as (*track, "After the abort", caller).applied ());
  EXPECT_EQ (undo_stack_->count (), 1);
}

// The undo stack cannot open a transaction while a plain macro is
// open: transaction.begin refuses with the state of the history as
// the reason, and applies once the macro ended.
TEST_F (OperationsTest, TransactionBeginRefusesWhileTheUndoHistoryIsBusy)
{
  const auto caller = make_caller ("the test caller");
  undo_stack_->beginMacro (QStringLiteral ("Record"));
  expect_invalid_state (
    dispatch (
      kTransactionBeginId, nlohmann::json::object (),
      DispatchOptions{ .caller = caller }),
    "undo history is busy");
  EXPECT_FALSE (environment_->transactions ().open ().has_value ());

  undo_stack_->endMacro ();
  EXPECT_FALSE (begin_transaction_as (caller).empty ());
}

// A dispatch that names no caller cannot begin a transaction: the
// transaction belongs to the caller that begins it.
TEST_F (OperationsTest, TransactionBeginNeedsACaller)
{
  expect_invalid_state (dispatch (kTransactionBeginId), "names no caller");
  EXPECT_FALSE (environment_->transactions ().open ().has_value ());
}

// invoke() runs an operation for the caller of its dispatcher, the host
// of a session. dispatch() runs it for the caller of its options.
TEST_F (OperationsTest, InvokeNamesTheCallerOfTheDispatcher)
{
  auto *                          track = add_audio_track_directly ();
  operations::OperationDispatcher dispatcher (
    operation_registry_, *environment_);
  const auto host = make_caller ("the host");
  dispatcher.set_caller (host);

  // The host begins and edits a transaction through invoke()
  const auto begun = dispatcher.invoke (
    transaction_begin_operation (),
    utils::Utf8String::from_utf8_encoded_string ("Batch"));
  ASSERT_TRUE (begun.applied ()) << begun.message;
  const auto id = begun.result.at ("id").get<std::string> ();
  ASSERT_TRUE (environment_->transactions ().open ().has_value ());
  EXPECT_EQ (environment_->transactions ().open ()->owner, host);
  const auto edit = dispatcher.invoke (
    track_set_name_operation (), track,
    utils::Utf8String::from_utf8_encoded_string ("Intro"));
  EXPECT_TRUE (edit.applied ()) << edit.message;

  // dispatch() names the caller of its options, so the host ends its
  // transaction through it
  const auto committed = dispatcher.dispatch (
    kTransactionCommitId,
    {
      { "id", id }
  },
    DispatchOptions{ .expected_revision = std::nullopt, .caller = host });
  ASSERT_TRUE (committed.applied ()) << committed.message;
  ASSERT_EQ (undo_stack_->count (), 1);
  EXPECT_EQ (undo_stack_->text (0), QString ("Batch"));

  // dispatch() names no caller when its options name none
  expect_invalid_state (
    dispatcher.dispatch (kTransactionBeginId), "names no caller");
}

// A dispatcher names no caller in invoke() until its host sets one:
// inside a transaction of another caller, its Edit is refused
TEST_F (OperationsTest, InvokeNamesNoCallerUntilTheHostSetsOne)
{
  auto *     track = add_audio_track_directly ();
  const auto client = make_caller ("the client");
  ASSERT_FALSE (begin_transaction_as (client).empty ());
  operations::OperationDispatcher dispatcher (
    operation_registry_, *environment_);

  const auto report = dispatcher.invoke (
    track_set_name_operation (), track,
    utils::Utf8String::from_utf8_encoded_string ("Intro"));

  expect_invalid_state (report, "only the caller that began it may edit");
}

// The completion of asynchronous work that runs would push its
// commands into a transaction that begins meanwhile: transaction.begin
// refuses while such work runs, and applies once it ended.
TEST_F (OperationsTest, TransactionBeginRefusesWhileWorkThatEndsWithAnEditRuns)
{
  const auto        caller = make_caller ("the test caller");
  QPromise<QString> promise;
  promise.start ();
  const auto job = environment_->jobs ().start (
    OperationId{ "plugin", "add" }, OperationReport{}, promise.future (),
    [] (OperationReport &) { });
  ASSERT_TRUE (environment_->jobs ().is_running_an_edit ());

  expect_invalid_state (
    dispatch (
      kTransactionBeginId, nlohmann::json::object (),
      DispatchOptions{ .caller = caller }),
    "ends with an edit is running");
  EXPECT_FALSE (environment_->transactions ().open ().has_value ());

  promise.addResult (QStringLiteral ("done"));
  promise.finish ();
  ASSERT_TRUE (test_helpers::wait_for_job_end (environment_->jobs (), job.id));
  EXPECT_FALSE (environment_->jobs ().is_running_an_edit ());
  EXPECT_FALSE (begin_transaction_as (caller).empty ());
}

// The completion of asynchronous work that started inside a
// transaction would push its commands after the transaction ended:
// the end of the transaction refuses while such work runs, and the
// transaction stays open.
TEST_F (OperationsTest, TransactionEndRefusesWhileWorkOfTheTransactionRuns)
{
  const auto caller = make_caller ("the test caller");
  const auto id = begin_transaction_as (caller);
  ASSERT_FALSE (id.empty ());
  QPromise<QString> promise;
  promise.start ();
  const auto job = environment_->jobs ().start (
    OperationId{ "plugin", "add" }, OperationReport{}, promise.future (),
    [] (OperationReport &) { }, environment_->transactions ().open_id ());
  ASSERT_TRUE (environment_->jobs ().is_running_an_edit_of (id));

  for (const auto &end_id : { kTransactionCommitId, kTransactionAbortId })
    {
      expect_invalid_state (
        dispatch (
          end_id,
          {
            { "id", id }
      },
          DispatchOptions{ .caller = caller }),
        "running inside the transaction");
    }
  EXPECT_EQ (environment_->transactions ().open_id (), id);

  promise.addResult (QStringLiteral ("done"));
  promise.finish ();
  ASSERT_TRUE (test_helpers::wait_for_job_end (environment_->jobs (), job.id));
  const auto committed = dispatch (
    kTransactionCommitId,
    {
      { "id", id }
  },
    DispatchOptions{ .caller = caller });
  ASSERT_TRUE (committed.applied ()) << committed.message;
  EXPECT_FALSE (environment_->transactions ().open ().has_value ());
}

// A script holds no group between two of its waits, and a transaction
// begun then would take the edits of the next step of the script.
// transaction.begin refuses while a script runs, and app.run_script
// refuses while a group of the undo history is open.
TEST_F (OperationsTest, TransactionsAndScriptsExcludeEachOther)
{
  QPromise<QString> promise;
  promise.start ();
  environment_ = make_environment (
    transport_.get (),
    SessionHooks{
      .script_run_request =
        [work = promise.future ()] (std::string_view, std::string_view)
        -> std::expected<ScriptRunStart, utils::RefusalReason> {
        return ScriptRunStart{ .end = work };
      } });
  const auto caller = make_caller ("the test caller");

  const auto run = dispatch (
    kAppRunScriptId,
    {
      { "source", "return 1;" }
  });
  ASSERT_TRUE (run.applied ()) << run.message;
  ASSERT_TRUE (run.job.has_value ());
  EXPECT_FALSE (environment_->transactions ().open ().has_value ());
  expect_invalid_state (
    dispatch (
      kTransactionBeginId, nlohmann::json::object (),
      DispatchOptions{ .caller = caller }),
    "a script is running");

  promise.addResult (QStringLiteral ("1"));
  promise.finish ();
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (environment_->jobs (), run.job->id));
  EXPECT_FALSE (begin_transaction_as (caller).empty ());

  expect_invalid_state (
    dispatch (
      kAppRunScriptId,
      {
        { "source", "return 1;" }
  }),
    "undo group is open");
}

// A transaction whose caller stops calling is reverted when its idle
// time passed: the edits are undone and the history holds nothing.
TEST_F (OperationsTest, AnIdleTransactionIsReverted)
{
  auto * track = add_audio_track_directly ();
  track->setName ("Original");
  const auto caller = make_caller ("the test caller");
  auto      &groups = environment_->transactions ();
  groups.set_idle_timeout (std::chrono::milliseconds{ 50 });
  const auto id = begin_transaction_as (caller);
  ASSERT_FALSE (id.empty ());
  ASSERT_TRUE (rename_as (*track, "Intro", caller).applied ());
  EXPECT_EQ (track->name (), QString ("Intro"));

  EXPECT_TRUE (
    QTest::qWaitFor ([&] { return !groups.open ().has_value (); }, 5000))
    << "the idle transaction was not reverted";
  EXPECT_EQ (track->name (), QString ("Original"));
  EXPECT_EQ (undo_stack_->count (), 0);
  EXPECT_FALSE (undo_stack_->canRedo ());
  // The transaction is gone, so its id is no longer known.
  const auto committed = dispatch (
    kTransactionCommitId,
    {
      { "id", id }
  },
    DispatchOptions{ .caller = caller });
  EXPECT_EQ (committed.refusal_kind, utils::RefusalKind::NotFound);
}

// A job without a completion changes nothing at its end: it is not
// work that ends with an edit, so a transaction begins while it runs.
TEST_F (OperationsTest, AJobWithoutACompletionDoesNotEndWithAnEdit)
{
  QPromise<int> promise;
  promise.start ();
  const OperationId kind{ "project", "save" };
  OperationContext  ctx (*environment_, kind);
  auto              report = ctx.job_started (promise.future ());
  ctx.attach_started_job (environment_->jobs (), report);
  ASSERT_TRUE (report.job.has_value ());
  EXPECT_TRUE (environment_->jobs ().is_running (kind));
  EXPECT_FALSE (environment_->jobs ().is_running_an_edit ());
  const auto caller = make_caller ("the test caller");
  const auto id = begin_transaction_as (caller);
  ASSERT_FALSE (id.empty ());
  EXPECT_TRUE (
    environment_->transactions ().commit_transaction (id, caller).has_value ());

  promise.addResult (0);
  promise.finish ();
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (environment_->jobs (), report.job->id));
  EXPECT_FALSE (environment_->jobs ().is_running_an_edit ());
}

// A caller without an id cannot own a transaction: the tracker refuses
// to begin one, so no group is left that nobody can end.
TEST_F (OperationsTest, ATransactionNeedsACallerWithAnId)
{
  const auto begun = environment_->transactions ().begin_transaction (
    utils::Utf8String::from_utf8_encoded_string ("Batch"),
    CallerId{ .id = "", .name = "the test caller" });
  ASSERT_FALSE (begun.has_value ());
  EXPECT_EQ (begun.error ().kind, utils::RefusalKind::InvalidState);
  EXPECT_NE (begun.error ().text.str ().find ("no id"), std::string::npos);
  EXPECT_FALSE (environment_->transactions ().open ().has_value ());
}

// The owner of a group is known by the id of its caller: a caller with
// that id edits and ends the group, whatever its name.
TEST_F (OperationsTest, TheOwnerOfAGroupIsKnownByTheIdOfItsCaller)
{
  const auto caller = make_caller ("the test caller");
  const auto id = begin_transaction_as (caller);
  ASSERT_FALSE (id.empty ());
  const CallerId renamed{ .id = caller.id, .name = "the renamed caller" };
  EXPECT_FALSE (
    environment_->transactions ()
      .check_call (OperationKind::Edit, renamed)
      .has_value ());
  EXPECT_TRUE (
    environment_->transactions ().commit_transaction (id, renamed).has_value ());
  EXPECT_FALSE (environment_->transactions ().open ().has_value ());
}

// A job that ends with an edit and started inside a transaction drops
// its completion when the transaction is reverted: its commands do not
// land after the revert, and its report says why.
TEST_F (OperationsTest, AJobOfARevertedTransactionDropsItsCompletion)
{
  auto &groups = environment_->transactions ();
  auto &jobs = environment_->jobs ();
  groups.set_idle_timeout (std::chrono::milliseconds{ 50 });
  const auto caller = make_caller ("the test caller");
  const auto id = begin_transaction_as (caller);
  ASSERT_FALSE (id.empty ());

  QPromise<QString> promise;
  promise.start ();
  bool       completed = false;
  const auto job = jobs.start (
    OperationId{ "plugin", "add" }, OperationReport{}, promise.future (),
    [&completed] (OperationReport &) { completed = true; }, id);
  ASSERT_TRUE (jobs.is_running_an_edit_of (id));

  EXPECT_TRUE (
    QTest::qWaitFor ([&] { return !groups.open ().has_value (); }, 5000))
    << "the idle transaction was not reverted";
  // The job no longer ends with an edit.
  EXPECT_FALSE (jobs.is_running_an_edit ());
  EXPECT_FALSE (jobs.is_running_an_edit_of (id));

  promise.addResult (QStringLiteral ("done"));
  promise.finish ();
  ASSERT_TRUE (test_helpers::wait_for_job_end (jobs, job.id));
  EXPECT_FALSE (completed);
  const auto report = jobs.report_of (job.id);
  ASSERT_TRUE (report.has_value ());
  EXPECT_EQ (report->status, OperationStatus::Error);
  EXPECT_NE (report->message.find ("reverted"), std::string::npos);
  EXPECT_EQ (undo_stack_->count (), 0);
}

// A job of the undo step of a script run drops its completion when the
// run fails and the step is reverted. A job of a step that commits
// keeps its completion.
TEST_F (OperationsTest, AJobOfARevertedScriptStepDropsItsCompletion)
{
  auto      &groups = environment_->transactions ();
  auto      &jobs = environment_->jobs ();
  const auto run = make_caller ("the script 'test.js'");
  const auto label = QString{ "Run Script 'test.js'" };
  bool       completed = false;
  const auto start_edit_job = [&] (std::string_view group_id) {
    auto promise = std::make_shared<QPromise<QString>> ();
    promise->start ();
    const auto job = jobs.start (
      OperationId{ "plugin", "add" }, OperationReport{}, promise->future (),
      [&completed] (OperationReport &) { completed = true; }, group_id);
    return std::pair{ job, std::move (promise) };
  };

  ASSERT_TRUE (groups.ensure_script_step (label, run).has_value ());
  const auto [reverted_job, reverted_promise] =
    start_edit_job (groups.open_id ());
  EXPECT_TRUE (groups.end_of_run (run, false));
  EXPECT_FALSE (jobs.is_running_an_edit ());
  reverted_promise->addResult (QStringLiteral ("done"));
  reverted_promise->finish ();
  ASSERT_TRUE (test_helpers::wait_for_job_end (jobs, reverted_job.id));
  EXPECT_FALSE (completed);
  EXPECT_EQ (jobs.report_of (reverted_job.id)->status, OperationStatus::Error);

  ASSERT_TRUE (groups.ensure_script_step (label, run).has_value ());
  const auto [kept_job, kept_promise] = start_edit_job (groups.open_id ());
  EXPECT_TRUE (groups.end_of_run (run, true));
  EXPECT_TRUE (jobs.is_running_an_edit ());
  kept_promise->addResult (QStringLiteral ("done"));
  kept_promise->finish ();
  ASSERT_TRUE (test_helpers::wait_for_job_end (jobs, kept_job.id));
  EXPECT_TRUE (completed);
}

// ============================================================================
// Engine-refused pushes
// ============================================================================

TEST_F (OperationsTest, EditReportsErrorWhenTheEngineRefusesTheCommands)
{
  const auto count_before = track_collection_->track_count ();

  drop_push_requests_from_ = 1;
  auto report = dispatch (
    OperationId{
      "track", "add"
  },
    { { "type", "Audio" } });
  ASSERT_TRUE (report.failed ());
  EXPECT_NE (report.message.find ("refused"), std::string::npos);
  EXPECT_TRUE (report.command_texts.empty ());
  EXPECT_TRUE (report.result.is_null ());
  EXPECT_TRUE (report.affected_objects.empty ());
  EXPECT_EQ (track_collection_->track_count (), count_before);
  EXPECT_EQ (undo_stack_->count (), 0);
  EXPECT_EQ (report.revision_after, report.revision_before);

  // the same edit applies once the engine cooperates again
  drop_push_requests_from_ = 0;
  auto retry = dispatch (
    OperationId{
      "track", "add"
  },
    { { "type", "Audio" } });
  ASSERT_TRUE (retry.applied ()) << retry.message;
  EXPECT_EQ (track_collection_->track_count (), count_before + 1);
  EXPECT_GT (retry.revision_after, retry.revision_before);
}

TEST_F (OperationsTest, PartiallyRefusedEditReportsErrorWithTheCommandsThatRan)
{
  const auto count_before = track_collection_->track_count ();

  // the track is added, its master routing is refused
  drop_push_requests_from_ = 2;
  auto report = dispatch (
    OperationId{
      "track", "add"
  },
    { { "type", "Audio" } });

  ASSERT_TRUE (report.failed ());
  EXPECT_NE (report.message.find ("refused 1"), std::string::npos);
  ASSERT_EQ (report.command_texts.size (), 1);
  EXPECT_EQ (report.command_texts.front (), "Add Track");
  EXPECT_TRUE (report.result.is_null ());
  EXPECT_FALSE (report.affected_objects.empty ());
  EXPECT_EQ (track_collection_->track_count (), count_before + 1);
  EXPECT_EQ (undo_stack_->count (), 1);
  EXPECT_GT (report.revision_after, report.revision_before);

  // the commands that ran still undo
  drop_push_requests_from_ = 0;
  undo_stack_->undo ();
  EXPECT_EQ (track_collection_->track_count (), count_before);
}

// ============================================================================
// port.connect
// ============================================================================

TEST_F (OperationsTest, PortConnectAddsUndoableConnection)
{
  auto * src = add_cv_port (u8"CV out", dsp::PortFlow::Output);
  auto * dest = add_cv_port (u8"CV in", dsp::PortFlow::Input);

  auto report = dispatch (
    OperationId{
      "port", "connect"
  },
    { { "source", uuid_of (*src) }, { "destination", uuid_of (*dest) } });

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (port_connections_manager_->connection_exists (
    src->get_uuid (), dest->get_uuid ()));
  EXPECT_EQ (undo_stack_->count (), 1);
  EXPECT_GT (report.revision_after, report.revision_before);
  ASSERT_EQ (report.affected_objects.size (), 2);
  EXPECT_EQ (report.affected_objects[0].kind, "port");

  undo_stack_->undo ();
  EXPECT_FALSE (port_connections_manager_->connection_exists (
    src->get_uuid (), dest->get_uuid ()));
}

TEST_F (OperationsTest, PortConnectRefusesInvalidPairings)
{
  auto * src = add_cv_port (u8"CV out", dsp::PortFlow::Output);
  auto * dest = add_cv_port (u8"CV in", dsp::PortFlow::Input);

  const auto self = dispatch (
    OperationId{
      "port", "connect"
  },
    { { "source", uuid_of (*src) }, { "destination", uuid_of (*src) } });
  ASSERT_TRUE (self.refused ());
  EXPECT_NE (self.message.find ("itself"), std::string::npos);

  const auto direction = dispatch (
    OperationId{
      "port", "connect"
  },
    { { "source", uuid_of (*dest) }, { "destination", uuid_of (*src) } });
  ASSERT_TRUE (direction.refused ());
  EXPECT_NE (direction.message.find ("input port"), std::string::npos);

  const auto unknown_port = dispatch (
    OperationId{
      "port", "connect"
  },
    { { "source", uuid_of (*src) },
      { "destination",
        QUuid::createUuid ().toString (QUuid::WithoutBraces).toStdString () } });
  ASSERT_TRUE (unknown_port.refused ());
  EXPECT_NE (unknown_port.message.find ("no port with UUID"), std::string::npos);

  port_connections_manager_->add_default_connection (
    src->get_uuid (), dest->get_uuid (), false);
  const auto duplicate = dispatch (
    OperationId{
      "port", "connect"
  },
    { { "source", uuid_of (*src) }, { "destination", uuid_of (*dest) } });
  ASSERT_TRUE (duplicate.refused ());
  EXPECT_NE (duplicate.message.find ("already connected"), std::string::npos);

  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (OperationsTest, PortConnectRefusesWhenGraphRejects)
{
  auto * src = add_cv_port (u8"CV out", dsp::PortFlow::Output);
  auto * dest = add_cv_port (u8"CV in", dsp::PortFlow::Input);

  environment_ = make_environment (
    transport_.get (),
    SessionHooks{
      .port_connectivity_query = [] (const dsp::Port &, const dsp::Port &) {
        return std::optional<utils::RefusalReason>{
          utils::RefusalReason{
                               utils::RefusalKind::CyclicRoute,
                               utils::Utf8String::from_utf8_encoded_string (
              "the wiring would close a signal loop") }
        };
      } });

  auto report = dispatch (
    OperationId{
      "port", "connect"
  },
    { { "source", uuid_of (*src) }, { "destination", uuid_of (*dest) } });

  ASSERT_TRUE (report.refused ());
  EXPECT_NE (report.message.find ("signal loop"), std::string::npos);
  EXPECT_FALSE (port_connections_manager_->connection_exists (
    src->get_uuid (), dest->get_uuid ()));
  EXPECT_EQ (undo_stack_->count (), 0);
}

// ============================================================================
// port.disconnect
// ============================================================================

TEST_F (OperationsTest, PortDisconnectRemovesAndUndoRestores)
{
  auto * src = add_cv_port (u8"CV out", dsp::PortFlow::Output);
  auto * dest = add_cv_port (u8"CV in", dsp::PortFlow::Input);
  ASSERT_TRUE (
    dispatch (
      OperationId{
        "port", "connect"
  },
      { { "source", uuid_of (*src) }, { "destination", uuid_of (*dest) } })
      .applied ());

  auto report = dispatch (
    OperationId{
      "port", "disconnect"
  },
    { { "source", uuid_of (*src) }, { "destination", uuid_of (*dest) } });

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_FALSE (port_connections_manager_->connection_exists (
    src->get_uuid (), dest->get_uuid ()));
  EXPECT_EQ (undo_stack_->count (), 2);

  undo_stack_->undo ();
  EXPECT_TRUE (port_connections_manager_->connection_exists (
    src->get_uuid (), dest->get_uuid ()));
}

TEST_F (OperationsTest, PortDisconnectRefusesMissingAndLocked)
{
  auto * src = add_cv_port (u8"CV out", dsp::PortFlow::Output);
  auto * dest = add_cv_port (u8"CV in", dsp::PortFlow::Input);
  auto * locked_dest = add_cv_port (u8"Locked in", dsp::PortFlow::Input);
  port_connections_manager_->add_default_connection (
    src->get_uuid (), locked_dest->get_uuid (), true);

  const auto missing = dispatch (
    OperationId{
      "port", "disconnect"
  },
    { { "source", uuid_of (*src) }, { "destination", uuid_of (*dest) } });
  ASSERT_TRUE (missing.refused ());
  EXPECT_NE (missing.message.find ("no connection"), std::string::npos);

  const auto locked = dispatch (
    OperationId{
      "port", "disconnect"
  },
    { { "source", uuid_of (*src) }, { "destination", uuid_of (*locked_dest) } });
  ASSERT_TRUE (locked.refused ());
  EXPECT_NE (locked.message.find ("locked"), std::string::npos);
  EXPECT_TRUE (port_connections_manager_->connection_exists (
    src->get_uuid (), locked_dest->get_uuid ()));

  EXPECT_EQ (undo_stack_->count (), 0);
}

// ============================================================================
// port.set_connection_multiplier
// ============================================================================

TEST_F (OperationsTest, PortMultiplierUpdatesMergeAndElide)
{
  auto * src = add_cv_port (u8"CV out", dsp::PortFlow::Output);
  auto * dest = add_cv_port (u8"CV in", dsp::PortFlow::Input);
  ASSERT_TRUE (
    dispatch (
      OperationId{
        "port", "connect"
  },
      { { "source", uuid_of (*src) }, { "destination", uuid_of (*dest) } })
      .applied ());
  const auto * conn = port_connections_manager_->get_connection (
    src->get_uuid (), dest->get_uuid ());
  ASSERT_NE (conn, nullptr);

  const auto set_multiplier = [&] (double value) {
    return dispatch (
      OperationId{
        "port", "set_connection_multiplier"
    },
      { { "source", uuid_of (*src) },
        { "destination", uuid_of (*dest) },
        { "multiplier", value } });
  };

  auto first = set_multiplier (0.5);
  ASSERT_TRUE (first.applied ()) << first.message;
  EXPECT_FLOAT_EQ (conn->multiplier_, 0.5f);
  EXPECT_EQ (undo_stack_->count (), 2);

  // consecutive changes within the merge window undo as one step
  auto second = set_multiplier (0.7);
  ASSERT_TRUE (second.applied ()) << second.message;
  EXPECT_FLOAT_EQ (conn->multiplier_, 0.7f);
  EXPECT_EQ (undo_stack_->count (), 2);

  undo_stack_->undo ();
  EXPECT_FLOAT_EQ (conn->multiplier_, 1.f);
  undo_stack_->redo ();
  EXPECT_FLOAT_EQ (conn->multiplier_, 0.7f);

  auto elided = set_multiplier (0.7);
  ASSERT_TRUE (elided.applied ());
  EXPECT_EQ (undo_stack_->count (), 2);
  EXPECT_EQ (elided.revision_after, elided.revision_before);
}

TEST_F (OperationsTest, PortMultiplierRefusesInvalidInput)
{
  auto * src = add_cv_port (u8"CV out", dsp::PortFlow::Output);
  auto * dest = add_cv_port (u8"CV in", dsp::PortFlow::Input);
  auto   midi_dest_ref = utils::create_object<dsp::MidiPort> (
    registry_, u8"MIDI in", dsp::PortFlow::Input);
  port_refs_.push_back (midi_dest_ref.as_untyped ());
  auto * midi_dest = midi_dest_ref.get ();
  ASSERT_TRUE (
    dispatch (
      OperationId{
        "port", "connect"
  },
      { { "source", uuid_of (*src) }, { "destination", uuid_of (*dest) } })
      .applied ());
  port_connections_manager_->add_default_connection (
    src->get_uuid (), midi_dest->get_uuid (), false);

  const auto set_multiplier = [&] (const dsp::Port &port, double value) {
    return dispatch (
      OperationId{
        "port", "set_connection_multiplier"
    },
      { { "source", uuid_of (*src) },
        { "destination", uuid_of (port) },
        { "multiplier", value } });
  };

  const auto wire_range = set_multiplier (*dest, 2.5);
  ASSERT_TRUE (wire_range.refused ());
  EXPECT_NE (wire_range.message.find ("between -2 and 2"), std::string::npos);

  const auto cv_range = set_multiplier (*dest, 1.5);
  ASSERT_TRUE (cv_range.refused ());
  EXPECT_NE (cv_range.message.find ("between -1 and 1"), std::string::npos);

  const auto midi = set_multiplier (*midi_dest, 0.5);
  ASSERT_TRUE (midi.refused ());
  EXPECT_NE (midi.message.find ("MIDI"), std::string::npos);

  const auto missing =
    set_multiplier (*add_cv_port (u8"Other in", dsp::PortFlow::Input), 0.5);
  ASSERT_TRUE (missing.refused ());
  EXPECT_NE (missing.message.find ("no connection"), std::string::npos);

  EXPECT_EQ (undo_stack_->count (), 1);
}

// ============================================================================
// port.set_connection_enabled
// ============================================================================

TEST_F (OperationsTest, PortEnabledTogglesAndElides)
{
  auto * src = add_cv_port (u8"CV out", dsp::PortFlow::Output);
  auto * dest = add_cv_port (u8"CV in", dsp::PortFlow::Input);
  ASSERT_TRUE (
    dispatch (
      OperationId{
        "port", "connect"
  },
      { { "source", uuid_of (*src) }, { "destination", uuid_of (*dest) } })
      .applied ());
  const auto * conn = port_connections_manager_->get_connection (
    src->get_uuid (), dest->get_uuid ());
  ASSERT_NE (conn, nullptr);
  EXPECT_TRUE (conn->enabled_);

  const auto set_enabled = [&] (bool enabled) {
    return dispatch (
      OperationId{
        "port", "set_connection_enabled"
    },
      { { "source", uuid_of (*src) },
        { "destination", uuid_of (*dest) },
        { "enabled", enabled } });
  };

  auto disabled = set_enabled (false);
  ASSERT_TRUE (disabled.applied ()) << disabled.message;
  EXPECT_FALSE (conn->enabled_);
  EXPECT_EQ (undo_stack_->count (), 2);

  undo_stack_->undo ();
  EXPECT_TRUE (conn->enabled_);
  undo_stack_->redo ();
  EXPECT_FALSE (conn->enabled_);

  auto elided = set_enabled (false);
  ASSERT_TRUE (elided.applied ());
  EXPECT_EQ (undo_stack_->count (), 2);
  EXPECT_EQ (elided.revision_after, elided.revision_before);

  auto * locked_dest = add_cv_port (u8"Locked in", dsp::PortFlow::Input);
  port_connections_manager_->add_default_connection (
    src->get_uuid (), locked_dest->get_uuid (), true);
  const auto locked = dispatch (
    OperationId{
      "port", "set_connection_enabled"
  },
    { { "source", uuid_of (*src) },
      { "destination", uuid_of (*locked_dest) },
      { "enabled", false } });
  ASSERT_TRUE (locked.refused ());
  EXPECT_NE (locked.message.find ("locked"), std::string::npos);
}

// ============================================================================
// parameter.set_value
// ============================================================================

TEST_F (OperationsTest, ParameterSetValueAppliesAndUndoes)
{
  auto * param = add_parameter (u8"gain");
  param->setBaseValue (0.5f);

  auto report = dispatch (
    OperationId{
      "parameter", "set_value"
  },
    { { "parameter", uuid_of (*param) }, { "value", 0.75 } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_FLOAT_EQ (param->baseValue (), 0.75f);
  EXPECT_GT (report.revision_after, report.revision_before);
  EXPECT_EQ (undo_stack_->count (), 1);

  undo_stack_->undo ();
  EXPECT_FLOAT_EQ (param->baseValue (), 0.5f);
  undo_stack_->redo ();
  EXPECT_FLOAT_EQ (param->baseValue (), 0.75f);
}

TEST_F (OperationsTest, ParameterSetValueElidesCurrentValue)
{
  auto * param = add_parameter (u8"gain");
  param->setBaseValue (0.5f);

  const auto report = dispatch (
    OperationId{
      "parameter", "set_value"
  },
    { { "parameter", uuid_of (*param) }, { "value", 0.5 } });
  ASSERT_TRUE (report.applied ());
  EXPECT_FLOAT_EQ (param->baseValue (), 0.5f);
  EXPECT_EQ (undo_stack_->count (), 0);
  EXPECT_EQ (report.revision_after, report.revision_before);
}

TEST_F (OperationsTest, ParameterSetValueRefusesOutOfRangeValue)
{
  auto * param = add_parameter (u8"gain");
  param->setBaseValue (0.5f);

  const auto report = dispatch (
    OperationId{
      "parameter", "set_value"
  },
    { { "parameter", uuid_of (*param) }, { "value", 1.5 } });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_FLOAT_EQ (param->baseValue (), 0.5f);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (OperationsTest, ParameterSetValueRefusesUnknownParameter)
{
  const auto report = dispatch (
    OperationId{
      "parameter", "set_value"
  },
    { { "parameter", "11111111-2222-3333-4444-555555555555" },
      { "value", 0.5 } });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);
}

TEST_F (OperationsTest, ParameterSetValueRefusesMissingValue)
{
  auto * param = add_parameter (u8"gain");

  const auto report = dispatch (
    OperationId{
      "parameter", "set_value"
  },
    { { "parameter", uuid_of (*param) } });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::MissingParameter);
  EXPECT_EQ (undo_stack_->count (), 0);
}

// ============================================================================
// parameter.set_value_live
// ============================================================================

TEST_F (OperationsTest, ParameterSetValueLiveAppliesWithoutCommands)
{
  auto * param = add_parameter (u8"mute");
  param->setBaseValue (0.f);

  const auto report = dispatch (
    OperationId{
      "parameter", "set_value_live"
  },
    { { "parameter", uuid_of (*param) }, { "value", 1.0 } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_FLOAT_EQ (param->baseValue (), 1.f);
  EXPECT_EQ (undo_stack_->count (), 0);
  EXPECT_EQ (report.revision_before, report.revision_after);
}

TEST_F (OperationsTest, ParameterSetValueLiveElidesCurrentValue)
{
  auto * param = add_parameter (u8"mute");
  param->setBaseValue (0.5f);

  const auto report = dispatch (
    OperationId{
      "parameter", "set_value_live"
  },
    { { "parameter", uuid_of (*param) }, { "value", 0.5 } });
  ASSERT_TRUE (report.applied ());
  EXPECT_FLOAT_EQ (param->baseValue (), 0.5f);
  EXPECT_TRUE (report.affected_objects.empty ());
}

TEST_F (OperationsTest, ParameterSetValueLiveRefusesOutOfRangeValue)
{
  auto * param = add_parameter (u8"mute");
  param->setBaseValue (0.f);

  const auto report = dispatch (
    OperationId{
      "parameter", "set_value_live"
  },
    { { "parameter", uuid_of (*param) }, { "value", -0.5 } });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_FLOAT_EQ (param->baseValue (), 0.f);
}

TEST_F (OperationsTest, ParameterSetValueLiveRefusesUnknownParameter)
{
  const auto report = dispatch (
    OperationId{
      "parameter", "set_value_live"
  },
    { { "parameter", "11111111-2222-3333-4444-555555555555" },
      { "value", 0.5 } });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);
}

// ============================================================================
// Typed dispatch (C++ callers)
// ============================================================================

TEST_F (OperationsTest, TypedDispatchAppliesAndRefuses)
{
  auto * track = add_audio_track_directly ();
  track->setName ("Original");

  operations::OperationDispatcher dispatcher (
    operation_registry_, *environment_);
  auto applied = dispatcher.invoke (
    operations::track_set_name_operation (), track,
    utils::Utf8String (u8"Intro"));
  ASSERT_TRUE (applied.applied ()) << applied.message;
  EXPECT_EQ (track->name (), QString ("Intro"));
  EXPECT_GT (applied.revision_after, applied.revision_before);

  // the typed path validates like the JSON path
  auto refused = dispatcher.invoke (
    operations::track_set_name_operation (), track, utils::Utf8String (u8""));
  EXPECT_TRUE (refused.refused ());
  EXPECT_NE (refused.message.find ("new_name"), std::string::npos);
  EXPECT_EQ (track->name (), QString ("Intro"));
  EXPECT_EQ (undo_stack_->count (), 1);

  undo_stack_->undo ();
  EXPECT_EQ (track->name (), QString ("Original"));
}

TEST_F (OperationsTest, TypedPortDispatchAppliesAndRefuses)
{
  dsp::Port * src = add_cv_port (u8"CV out", dsp::PortFlow::Output);
  dsp::Port * dest = add_cv_port (u8"CV in", dsp::PortFlow::Input);

  operations::OperationDispatcher dispatcher (
    operation_registry_, *environment_);
  auto applied =
    dispatcher.invoke (operations::port_connect_operation (), src, dest);
  ASSERT_TRUE (applied.applied ()) << applied.message;
  EXPECT_TRUE (port_connections_manager_->connection_exists (
    src->get_uuid (), dest->get_uuid ()));

  // the typed path validates like the JSON path
  auto refused =
    dispatcher.invoke (operations::port_connect_operation (), src, src);
  EXPECT_TRUE (refused.refused ());
  EXPECT_NE (refused.message.find ("itself"), std::string::npos);
  EXPECT_EQ (undo_stack_->count (), 1);
}

// ============================================================================
// Registry-wide conformance sweep
// ============================================================================

TEST_F (OperationsTest, EveryOperationHandlesEmptyArguments)
{
  for (const auto &op : operation_registry_.operations ())
    {
      auto report = dispatch (op.id (), nlohmann::json::object ());
      if (report.refused ())
        {
          EXPECT_FALSE (report.message.empty ())
            << op.id ().to_string () << " refused without a reason";
        }
      else
        {
          EXPECT_TRUE (report.applied ()) << op.id ().to_string ();
        }
      EXPECT_TRUE (report.command_texts.empty () || report.applied ());
    }
}

TEST_F (OperationsTest, UnknownOperationFails)
{
  auto report = dispatch ({ "track", "does_not_exist" });

  ASSERT_TRUE (report.failed ());
  EXPECT_NE (report.message.find ("unknown operation"), std::string::npos);
}

TEST_F (OperationsTest, EveryOperationRefusesAnUnknownArgument)
{
  for (const auto &op : operation_registry_.operations ())
    {
      const auto report = dispatch (
        op.id (),
        {
          { "not_a_parameter", 1 }
      });
      EXPECT_TRUE (report.refused ()) << op.id ().to_string ();
      EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter)
        << op.id ().to_string ();
      EXPECT_NE (report.message.find ("not_a_parameter"), std::string::npos)
        << op.id ().to_string () << ": " << report.message;
      EXPECT_TRUE (report.command_texts.empty ()) << op.id ().to_string ();
      EXPECT_TRUE (report.affected_objects.empty ()) << op.id ().to_string ();
      EXPECT_EQ (report.revision_before, report.revision_after)
        << op.id ().to_string ();
    }
}

TEST_F (OperationsTest, DispatchRefusesUnknownArgumentsAndPreservesCheckOrder)
{
  auto * track = add_audio_track_directly ();
  track->setName ("Original");
  const OperationId set_name_id{ .group = "track", .function = "set_name" };

  // an unknown key alongside valid arguments is refused before the handler runs
  auto report = dispatch (
    set_name_id,
    {
      { "track",    uuid_of (*track) },
      { "new_name", "Intro"          },
      { "extra",    1                }
  });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (report.message.find ("extra"), std::string::npos);
  EXPECT_EQ (track->name (), QString ("Original"));
  EXPECT_EQ (undo_stack_->count (), 0);

  // an unknown key with a null value is refused as well
  report = dispatch (
    set_name_id,
    {
      { "track",    uuid_of (*track) },
      { "new_name", "Intro"          },
      { "extra",    nullptr          }
  });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (report.message.find ("extra"), std::string::npos);

  // unknown-name checks run before required-parameter checks, so a typo names
  // the misspelled key
  report = dispatch (
    set_name_id,
    {
      { "track",   uuid_of (*track) },
      { "new_nam", "Intro"          }
  });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (report.message.find ("new_nam"), std::string::npos);

  // revision checks run before argument validation
  report = operation_registry_.dispatch (
    set_name_id,
    {
      { "extra", 1 }
  },
    *environment_);
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::MissingRevision);

  report = dispatch (
    set_name_id,
    {
      { "extra", 1 }
  },
    DispatchOptions{ .expected_revision = undo_stack_->revision () + 1 });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::StaleRevision);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (OperationsTest, DispatchRefusesExpectedRevisionInArguments)
{
  auto * track = add_audio_track_directly ();
  track->setName ("Original");
  const auto revision = undo_stack_->revision ();

  auto report = dispatch (
    OperationId{
      .group = "track", .function = "set_name"
  },
    { { "track", uuid_of (*track) },
      { "new_name", "Intro" },
      { "expected_revision", revision } },
    DispatchOptions{ .expected_revision = revision });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (report.message.find ("expected_revision"), std::string::npos);
  EXPECT_EQ (track->name (), QString ("Original"));
  EXPECT_EQ (undo_stack_->count (), 0);

  report = dispatch (
    OperationId{
      .group = "track", .function = "list"
  },
    { { "expected_revision", 0 } });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (report.message.find ("expected_revision"), std::string::npos);

  report = dispatch (
    OperationId{
      .group = "transport", .function = "play"
  },
    { { "expected_revision", 0 } });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (report.message.find ("expected_revision"), std::string::npos);
}

TEST_F (OperationsTest, DispatchRefusesNonObjectArguments)
{
  const auto invalid_values = std::array<nlohmann::json, 6>{
    nlohmann::json (nullptr),      nlohmann::json::array (),
    nlohmann::json::array ({ 1 }), nlohmann::json ("text"),
    nlohmann::json (42),           nlohmann::json (true),
  };
  for (const auto &args : invalid_values)
    {
      for (
        const auto &id : std::array<OperationId, 2>{
          { OperationId{ .group = "track", .function = "list" },
           OperationId{ .group = "track", .function = "set_name" } }
      })
        {
          const auto report = dispatch (id, args);
          EXPECT_TRUE (report.refused ())
            << id.to_string () << " with " << args.dump ();
          EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter)
            << id.to_string () << " with " << args.dump ();
          EXPECT_NE (report.message.find ("object"), std::string::npos)
            << id.to_string () << ": " << report.message;
        }
    }
}

// ============================================================================
// Arranger objects
// ============================================================================

namespace
{

/** Adds a MIDI track with an empty first lane and returns it. */
structure::tracks::MidiTrack *
add_midi_track (
  structure::tracks::TrackFactory    &factory,
  structure::tracks::TrackCollection &collection)
{
  auto   ref = factory.create_empty_track<structure::tracks::MidiTrack> ();
  auto * track = ref.get_object_as<structure::tracks::MidiTrack> ();
  collection.add_track (ref);
  track->lanes ()->create_missing_lanes (0);
  return track;
}

/** The first lane of @p track. */
structure::tracks::TrackLane *
first_lane (structure::tracks::Track &track)
{
  return track.lanes ()->at (0);
}

/** The UUID an applied report carries under @p key. */
std::string
result_id (const OperationReport &report, std::string_view key)
{
  return report.result.at (std::string (key)).get<std::string> ();
}

/**
 * A MIDI note of @p pitch, with velocity 90 and channel 0, from @p
 * start to @p end in ticks.
 */
dsp::MidiFile::Note
make_note (midi_byte_t pitch, double start, double end)
{
  dsp::MidiFile::Note result;
  result.pitch = pitch;
  result.velocity = 90;
  result.start_ticks = units::ticks (start);
  result.end_ticks = units::ticks (end);
  return result;
}

using MidiClips =
  structure::arrangement::ArrangerObjectOwner<structure::arrangement::MidiClip>;
using AudioClips =
  structure::arrangement::ArrangerObjectOwner<structure::arrangement::AudioClip>;
using MidiNotes =
  structure::arrangement::ArrangerObjectOwner<structure::arrangement::MidiNote>;
using ControlEvents = structure::arrangement::ArrangerObjectOwner<
  structure::arrangement::MidiControlEvent>;
using TempoObjects = structure::arrangement::ArrangerObjectOwner<
  structure::arrangement::TempoObject>;
using TimeSignatureObjects = structure::arrangement::ArrangerObjectOwner<
  structure::arrangement::TimeSignatureObject>;
using ChordClips =
  structure::arrangement::ArrangerObjectOwner<structure::arrangement::ChordClip>;
using ChordObjects = structure::arrangement::ArrangerObjectOwner<
  structure::arrangement::ChordObject>;
using ScaleObjects = structure::arrangement::ArrangerObjectOwner<
  structure::arrangement::ScaleObject>;

/**
 * Adds an empty MIDI clip at the start of @p lane and returns it, or
 * null when the operation refused.
 */
structure::arrangement::MidiClip *
add_midi_clip (
  OperationDispatcher          &dispatcher,
  structure::tracks::TrackLane &lane)
{
  const auto report = dispatcher.invoke (
    clip_add_midi_operation (), &lane, at (0.0), std::nullopt, std::nullopt,
    std::nullopt);
  if (!report.applied ())
    {
      return nullptr;
    }
  return lane.MidiClips::get_children_view ().front ();
}

/** Adds an audio track with an empty first lane and returns it. */
structure::tracks::AudioTrack *
add_audio_track (
  structure::tracks::TrackFactory    &factory,
  structure::tracks::TrackCollection &collection)
{
  auto   ref = factory.create_empty_track<structure::tracks::AudioTrack> ();
  auto * track = ref.get_object_as<structure::tracks::AudioTrack> ();
  collection.add_track (ref);
  track->lanes ()->create_missing_lanes (0);
  return track;
}

/** Removes every lane of @p track but the first. */
void
keep_first_lane_only (structure::tracks::Track &track)
{
  auto * lanes = track.lanes ();
  for (
    const auto index :
    std::views::iota (size_t{ 1 }, lanes->size ()) | std::views::reverse)
    {
      lanes->removeLane (index);
    }
}

} // namespace

TEST_F (OperationsTest, MarkerAddPutsAMarkerOnTheMarkerTrack)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              marker_track = singleton_tracks_->markerTrack ();

  const auto report = dispatcher.invoke (
    marker_add_operation (), marker_track, utils::Utf8String (u8"Test Marker"),
    at (100.0));
  ASSERT_TRUE (report.applied ()) << report.message;

  const auto markers = marker_track->get_children_view ();
  ASSERT_EQ (markers.size (), 1u);
  auto * marker = markers.front ();
  EXPECT_EQ (id_of (*marker), result_id (report, "marker"));
  EXPECT_EQ (
    marker->markerType (), structure::arrangement::Marker::MarkerType::Custom);
  EXPECT_EQ (marker->name ()->name (), QString ("Test Marker"));
  EXPECT_DOUBLE_EQ (marker->position ()->ticks (), 100.0);
  ASSERT_EQ (report.affected_objects.size (), 1u);
  EXPECT_EQ (report.affected_objects.front ().kind, "marker");

  undo_stack_->undo ();
  EXPECT_TRUE (marker_track->get_children_view ().empty ());
  undo_stack_->redo ();
  EXPECT_EQ (marker_track->get_children_view ().size (), 1u);
}

TEST_F (OperationsTest, MarkerAddRefusesATrackThatIsNoMarkerTrack)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);

  const auto report = dispatcher.invoke (
    marker_add_operation (), singleton_tracks_->chordTrack (),
    utils::Utf8String (u8"Marker"), at (0.0));

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (OperationsTest, TempoAddTakesTheTempoAndTheCurveOfTheCall)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);

  const auto report = dispatcher.invoke (
    tempo_add_operation (), at (1920.0), 140.0,
    dsp::TempoEventWrapper::CurveType::Linear);
  ASSERT_TRUE (report.applied ()) << report.message;

  auto      &manager = arranger_parts_->tempo_object_manager ();
  const auto tempos = manager.TempoObjects::get_children_view ();
  ASSERT_EQ (tempos.size (), 1u);
  auto * tempo = tempos.front ();
  EXPECT_EQ (id_of (*tempo), result_id (report, "tempo"));
  EXPECT_DOUBLE_EQ (tempo->tempo (), 140.0);
  EXPECT_EQ (tempo->curve (), dsp::TempoEventWrapper::CurveType::Linear);
  EXPECT_DOUBLE_EQ (tempo->position ()->ticks (), 1920.0);

  undo_stack_->undo ();
  EXPECT_TRUE (manager.TempoObjects::get_children_view ().empty ());
}

TEST_F (OperationsTest, TempoAddRefusesATempoOutsideItsRange)
{
  const auto report = dispatch (
    {
      "tempo", "add"
  },
    nlohmann::json{ { "ticks", 0 }, { "bpm", 0.5 }, { "curve_type", "Linear" } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_NE (report.message.find ("bpm"), std::string::npos);
}

TEST_F (
  OperationsTest,
  TimeSignatureAddTakesTheSignatureAndRefusesOtherDenominators)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto               &manager = arranger_parts_->tempo_object_manager ();

  auto report =
    dispatcher.invoke (tempo_add_time_signature_operation (), at (0.0), 6, 8);
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto events = manager.TimeSignatureObjects::get_children_view ();
  ASSERT_EQ (events.size (), 1u);
  EXPECT_EQ (id_of (*events.front ()), result_id (report, "time_signature"));
  EXPECT_EQ (events.front ()->numerator (), 6);
  EXPECT_EQ (events.front ()->denominator (), 8);

  report =
    dispatcher.invoke (tempo_add_time_signature_operation (), at (0.0), 4, 3);
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_EQ (undo_stack_->count (), 1);
}

TEST_F (OperationsTest, ClipAddToALanePutsTheClipInTheLane)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  auto * lane = first_lane (*track);
  track->setName ("Piano");

  const auto report = dispatcher.invoke (
    clip_add_midi_operation (), lane, at (480.0), std::nullopt, std::nullopt,
    std::nullopt);
  ASSERT_TRUE (report.applied ()) << report.message;

  const auto clips = lane->MidiClips::get_children_view ();
  ASSERT_EQ (clips.size (), 1u);
  auto * clip = clips.front ();
  EXPECT_EQ (id_of (*clip), result_id (report, "midi_clip"));
  EXPECT_EQ (clip->name ()->name (), QString ("Piano"));
  EXPECT_DOUBLE_EQ (clip->position ()->ticks (), 480.0);

  undo_stack_->undo ();
  EXPECT_TRUE (lane->MidiClips::get_children_view ().empty ());
  undo_stack_->redo ();
  EXPECT_EQ (lane->MidiClips::get_children_view ().size (), 1u);
}

TEST_F (OperationsTest, ClipAddRefusesALaneThatBelongsToNoTrack)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto lane_ref = utils::create_object<structure::tracks::TrackLane> (
    registry_, structure::tracks::TrackLane::TrackLaneDependencies{ registry_ });

  const auto report = dispatcher.invoke (
    clip_add_midi_operation (), lane_ref.get (), at (0.0), std::nullopt,
    std::nullopt, std::nullopt);

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (OperationsTest, ClipAddToAClipSlotPutsTheClipOnTheSlot)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  track->setName ("Piano");
  auto * slot = add_clip_slot_for (*track);

  const auto report = dispatcher.invoke (
    clip_add_midi_operation (), slot, std::nullopt, std::nullopt, std::nullopt,
    std::nullopt);
  ASSERT_TRUE (report.applied ()) << report.message;

  auto * clip = qobject_cast<structure::arrangement::MidiClip *> (slot->clip ());
  ASSERT_NE (clip, nullptr);
  EXPECT_EQ (id_of (*clip), result_id (report, "midi_clip"));
  EXPECT_EQ (
    clip->name ()->name (), track->generate_name_for_clip (*clip).to_qstring ());

  undo_stack_->undo ();
  EXPECT_EQ (slot->clip (), nullptr);
  undo_stack_->redo ();
  EXPECT_EQ (slot->clip (), clip);
}

TEST_F (OperationsTest, ClipAddToAClipSlotReplacesTheClipOfTheSlot)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  auto * slot = add_clip_slot_for (*track);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_midi_operation (), slot, std::nullopt, std::nullopt,
        std::nullopt, std::nullopt)
      .applied ());
  auto * first_clip = slot->clip ();

  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_midi_operation (), slot, std::nullopt, std::nullopt,
        std::nullopt, std::nullopt)
      .applied ());

  EXPECT_NE (slot->clip (), first_clip);
  undo_stack_->undo ();
  EXPECT_EQ (slot->clip (), first_clip);
}

TEST_F (OperationsTest, ClipAddToATrackPutsTheClipInTheFirstLane)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  track->setName ("Piano");

  const auto report = dispatcher.invoke (
    clip_add_midi_operation (), track, std::nullopt, std::nullopt, std::nullopt,
    std::nullopt);
  ASSERT_TRUE (report.applied ()) << report.message;

  auto * clip = first_lane (*track)->MidiClips::get_children_view ().front ();
  EXPECT_EQ (id_of (*clip), result_id (report, "midi_clip"));
  EXPECT_EQ (clip->name ()->name (), QString ("Piano"));
  EXPECT_DOUBLE_EQ (clip->position ()->ticks (), 0.0);
  EXPECT_FALSE (track->lanes ()->lanesVisible ());
}

TEST_F (OperationsTest, ClipAddToATrackSkipsTheLanesWhereTheNewClipOverlapsAClip)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  track->lanes ()->create_missing_lanes (1);
  auto *              first = first_lane (*track);
  auto *              second = track->lanes ()->at (1);
  dsp::MidiFile::Note note;
  note.pitch = 60;
  note.velocity = 90;
  note.end_ticks = units::ticks (960.0);

  // a clip over the first 960 ticks
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_midi_operation (), track, at (0.0), std::nullopt,
        std::vector<dsp::MidiFile::Note>{ note }, utils::Utf8String (u8""))
      .applied ());
  // starts inside that clip
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_midi_operation (), track, at (480.0), std::nullopt,
        std::nullopt, std::nullopt)
      .applied ());
  // starts after it
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_midi_operation (), track, at (2000.0), std::nullopt,
        std::nullopt, std::nullopt)
      .applied ());

  EXPECT_EQ (first->MidiClips::get_children_view ().size (), 2u);
  const auto second_clips = second->MidiClips::get_children_view ();
  ASSERT_EQ (second_clips.size (), 1u);
  EXPECT_DOUBLE_EQ (second_clips.front ()->position ()->ticks (), 480.0);
  EXPECT_TRUE (track->lanes ()->lanesVisible ());

  // After an undo of the clip of the second lane, that lane is the one
  // empty lane the list ends with; the lanes stay visible
  undo_stack_->undo ();
  undo_stack_->undo ();
  EXPECT_EQ (track->lanes ()->size (), 2u);
  EXPECT_TRUE (track->lanes ()->lanesVisible ());
  undo_stack_->redo ();
  EXPECT_EQ (track->lanes ()->size (), 3u);
}

TEST_F (OperationsTest, ClipAddToATrackAddsALaneWhenEveryLaneHasAClipAtTheStart)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  track->lanes ()->create_missing_lanes (1);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_midi_operation (), first_lane (*track), std::nullopt,
        std::nullopt, std::nullopt, std::nullopt)
      .applied ());
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_midi_operation (), track->lanes ()->at (1), std::nullopt,
        std::nullopt, std::nullopt, std::nullopt)
      .applied ());
  // the list ends with an empty lane for new clips: drop it so that
  // every lane has a clip at 0
  track->lanes ()->removeLane (track->lanes ()->size () - 1);
  ASSERT_EQ (track->lanes ()->size (), 2u);

  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_midi_operation (), track, std::nullopt, std::nullopt,
        std::nullopt, std::nullopt)
      .applied ());

  // the new lane, then the empty lane the list appends to its end
  ASSERT_EQ (track->lanes ()->size (), 4u);
  EXPECT_EQ (
    track->lanes ()->at (2)->MidiClips::get_children_view ().size (), 1u);
  EXPECT_TRUE (track->lanes ()->lanesVisible ());

  // After an undo the added lane stays, as the one empty lane the list
  // ends with; the lanes stay visible
  undo_stack_->undo ();
  EXPECT_EQ (track->lanes ()->size (), 3u);
  EXPECT_TRUE (track->lanes ()->at (2)->is_empty ());
  EXPECT_TRUE (track->lanes ()->lanesVisible ());
}

// An audio clip keeps a clip that overlaps it out of its lane, as a MIDI
// clip does
TEST_F (OperationsTest, ClipAddToATrackSkipsALaneWhereOnlyAnAudioClipOverlaps)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_audio_track (*track_factory_, *track_collection_);
  track->lanes ()->create_missing_lanes (1);
  auto * first = first_lane (*track);
  auto * second = track->lanes ()->at (1);

  ASSERT_TRUE (
    dispatcher
      .invoke (clip_add_audio_operation (), first, at (0.0), std::nullopt)
      .applied ());
  // a clip without frames is one tick long: the first one gets a longer one
  first->AudioClips::get_children_view ().front ()->length ()->setTicks (100.0);
  // starts inside the clip of the first lane
  ASSERT_TRUE (
    dispatcher
      .invoke (clip_add_audio_operation (), track, at (50.0), std::nullopt)
      .applied ());
  // starts far after it
  ASSERT_TRUE (
    dispatcher
      .invoke (clip_add_audio_operation (), track, at (1e9), std::nullopt)
      .applied ());

  EXPECT_EQ (first->AudioClips::get_children_view ().size (), 2u);
  const auto second_clips = second->AudioClips::get_children_view ();
  ASSERT_EQ (second_clips.size (), 1u);
  EXPECT_DOUBLE_EQ (second_clips.front ()->position ()->ticks (), 50.0);
  EXPECT_TRUE (track->lanes ()->lanesVisible ());
}

// The track behind the owner decides which kinds of clips it takes
TEST_F (OperationsTest, ClipAddRefusesAnOwnerWhoseTrackTakesNoClipOfThatKind)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * midi_track = add_midi_track (*track_factory_, *track_collection_);
  auto * audio_track = add_audio_track (*track_factory_, *track_collection_);
  auto * midi_slot = add_clip_slot_for (*midi_track);
  auto * audio_slot = add_clip_slot_for (*audio_track);
  const auto expect_refused = [] (const OperationReport &report) {
    EXPECT_TRUE (report.refused ()) << report.message;
    EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  };
  const auto midi_clip_on = [&] (auto * owner) {
    expect_refused (dispatcher.invoke (
      clip_add_midi_operation (), owner, std::nullopt, std::nullopt,
      std::nullopt, std::nullopt));
  };
  const auto audio_clip_on = [&] (auto * owner) {
    expect_refused (dispatcher.invoke (
      clip_add_audio_operation (), owner, std::nullopt, std::nullopt));
  };

  // a MIDI clip on an audio track, through the track, a lane and a slot
  midi_clip_on (audio_track);
  midi_clip_on (first_lane (*audio_track));
  midi_clip_on (audio_slot);
  // an audio clip on a MIDI track
  audio_clip_on (midi_track);
  audio_clip_on (first_lane (*midi_track));
  audio_clip_on (midi_slot);
  // a MIDI clip on the slot of a track that has no lanes
  midi_clip_on (add_clip_slot_for (*singleton_tracks_->chordTrack ()));
  // a MIDI clip on a track that has no lanes: the kind of the track is
  // the cause
  const auto report = dispatcher.invoke (
    clip_add_midi_operation (), singleton_tracks_->chordTrack (), std::nullopt,
    std::nullopt, std::nullopt, std::nullopt);
  expect_refused (report);
  EXPECT_NE (
    report.message.find ("the track takes no MIDI clips"), std::string::npos);

  EXPECT_EQ (undo_stack_->count (), 0);
  EXPECT_EQ (audio_slot->clip (), nullptr);
  EXPECT_EQ (midi_slot->clip (), nullptr);
}

TEST_F (OperationsTest, ClipAddRefusesAStartGivenWithAClipSlot)
{
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  auto * slot = add_clip_slot_for (*track);

  const auto report = dispatch (
    {
      "clip", "add_midi"
  },
    nlohmann::json{ { "owner", id_of (*slot) }, { "ticks", 480 } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_EQ (slot->clip (), nullptr);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (OperationsTest, ClipAddRefusesAClipSlotThatIsInNoScene)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto                slot_ref =
    utils::create_object<structure::scenes::ClipSlot> (registry_, registry_);

  const auto report = dispatcher.invoke (
    clip_add_midi_operation (), slot_ref.get (), std::nullopt, std::nullopt,
    std::nullopt, std::nullopt);

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (OperationsTest, ClipAddRefusesAnOwnerOfAnotherKind)
{
  const auto report = dispatch (
    {
      "clip", "add_midi"
  },
    nlohmann::json{
      { "owner", id_of (arranger_parts_->tempo_object_manager ()) } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);
}

TEST_F (OperationsTest, ClipAddRefusesAnOwnerThatIsNoUUID)
{
  const auto report = dispatch (
    {
      "clip", "add_midi"
  },
    nlohmann::json{ { "owner", "piano" } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
}

TEST_F (OperationsTest, ClipAddRefusesAMissingOwner)
{
  const auto report = dispatch (
    {
      "clip", "add_midi"
  },
    nlohmann::json{ { "ticks", 0 } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::MissingParameter);
}

// A clip with notes and no length ends at its last note
TEST_F (
  OperationsTest,
  ClipAddMidiWithNotesAddsTheNotesAndEndsTheClipAtTheLastNote)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  auto * lane = first_lane (*track);
  dsp::MidiFile::Note first;
  first.pitch = 60;
  first.velocity = 90;
  first.end_ticks = units::ticks (480.0);
  dsp::MidiFile::Note second = first;
  second.pitch = 64;
  second.start_ticks = units::ticks (480.0);
  second.end_ticks = units::ticks (960.0);

  const auto report = dispatcher.invoke (
    clip_add_midi_operation (), lane, at (0.0), std::nullopt,
    std::vector<dsp::MidiFile::Note>{ first, second },
    utils::Utf8String (u8"Verse"));
  ASSERT_TRUE (report.applied ()) << report.message;

  auto * clip = lane->MidiClips::get_children_view ().front ();
  EXPECT_EQ (id_of (*clip), result_id (report, "midi_clip"));
  EXPECT_EQ (clip->name ()->name (), QString ("Verse"));
  const auto notes = clip->MidiNotes::get_children_view ();
  ASSERT_EQ (notes.size (), 2u);
  using structure::arrangement::MidiNote;
  const auto found_60 = std::ranges::find (notes, 60, &MidiNote::pitch);
  const auto found_64 = std::ranges::find (notes, 64, &MidiNote::pitch);
  ASSERT_NE (found_60, notes.end ());
  ASSERT_NE (found_64, notes.end ());
  auto * first_note = *found_60;
  auto * second_note = *found_64;
  EXPECT_EQ (first_note->velocity (), 90);
  EXPECT_EQ (first_note->midiChannel (), 0);
  EXPECT_DOUBLE_EQ (first_note->position ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (first_note->length ()->ticks (), 480.0);
  EXPECT_DOUBLE_EQ (second_note->position ()->ticks (), 480.0);
  EXPECT_DOUBLE_EQ (second_note->length ()->ticks (), 480.0);
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 960.0);
}

TEST_F (OperationsTest, ClipAddMidiWithAnEmptyNameNamesTheClipAfterTheTrack)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  track->setName ("Piano");
  dsp::MidiFile::Note note;
  note.pitch = 60;
  note.velocity = 90;
  note.end_ticks = units::ticks (480.0);

  const auto report = dispatcher.invoke (
    clip_add_midi_operation (), first_lane (*track), at (0.0), std::nullopt,
    std::vector<dsp::MidiFile::Note>{ note }, utils::Utf8String (u8""));
  ASSERT_TRUE (report.applied ()) << report.message;

  auto * clip = first_lane (*track)->MidiClips::get_children_view ().front ();
  EXPECT_EQ (clip->name ()->name (), track->name ());
}

TEST_F (OperationsTest, ClipAddMidiRefusesAnEmptyNoteList)
{
  auto * track = add_midi_track (*track_factory_, *track_collection_);

  const auto report = dispatch (
    {
      "clip", "add_midi"
  },
    nlohmann::json{
      { "owner", id_of (*first_lane (*track)) },
      { "ticks", 0 },
      { "notes", nlohmann::json::array () },
      { "name", "" } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
}

TEST_F (OperationsTest, AudioClipAddPutsAnEmptyClipOnTheLane)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto                track_ref =
    track_factory_->create_empty_track<structure::tracks::AudioTrack> ();
  auto * track = track_ref.get_object_as<structure::tracks::AudioTrack> ();
  track_collection_->add_track (track_ref);
  track->lanes ()->create_missing_lanes (0);
  auto * lane = first_lane (*track);

  const auto report = dispatcher.invoke (
    clip_add_audio_operation (), lane, at (0.0), std::nullopt);
  ASSERT_TRUE (report.applied ()) << report.message;

  const auto clips = lane->AudioClips::get_children_view ();
  ASSERT_EQ (clips.size (), 1u);
  EXPECT_EQ (id_of (*clips.front ()), result_id (report, "audio_clip"));

  undo_stack_->undo ();
  EXPECT_TRUE (lane->AudioClips::get_children_view ().empty ());
}

/** The path @p name inside @p dir. */
utils::Utf8String
path_in (const QTemporaryDir &dir, const char * name)
{
  return utils::Utf8String::from_path (
    utils::Utf8String::from_qstring (dir.path ()).to_path () / name);
}

TEST_F (OperationsTest, AudioClipAddRefusesAMissingFile)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *     track = add_audio_track (*track_factory_, *track_collection_);
  const auto dir = utils::io::make_tmp_dir ();

  const auto report = dispatcher.invoke (
    clip_add_audio_operation (), first_lane (*track), at (0.0),
    path_in (*dir, "missing.wav"));

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (OperationsTest, AudioClipAddRefusesAPathThatIsNotAFile)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_audio_track (*track_factory_, *track_collection_);
  // a directory
  const auto dir = utils::io::make_tmp_dir ();
  const auto directory = path_in (*dir, "sound.wav");
  std::filesystem::create_directory (directory.to_path ());

  const auto report = dispatcher.invoke (
    clip_add_audio_operation (), first_lane (*track), at (0.0), directory);

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (OperationsTest, AudioClipAddPutsAClipOfTheFileOnTheLane)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_audio_track (*track_factory_, *track_collection_);
  auto * lane = first_lane (*track);

  const auto report = dispatcher.invoke (
    clip_add_audio_operation (), lane, at (480.0),
    utils::Utf8String::from_utf8_encoded_string (TEST_WAV_FILE_PATH));
  ASSERT_TRUE (report.applied ()) << report.message;

  const auto clips = lane->AudioClips::get_children_view ();
  ASSERT_EQ (clips.size (), 1u);
  auto * clip = clips.front ();
  EXPECT_EQ (id_of (*clip), result_id (report, "audio_clip"));
  EXPECT_DOUBLE_EQ (clip->position ()->ticks (), 480.0);

  undo_stack_->undo ();
  EXPECT_TRUE (lane->AudioClips::get_children_view ().empty ());
  undo_stack_->redo ();
  EXPECT_EQ (lane->AudioClips::get_children_view ().size (), 1u);
}

TEST_F (OperationsTest, ClipAddMidiTakesTheLength)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  auto * lane = first_lane (*track);

  const auto report = dispatcher.invoke (
    clip_add_midi_operation (), lane, at (480.0), units::ticks (1920.0),
    std::nullopt, utils::Utf8String (u8"Verse"));
  ASSERT_TRUE (report.applied ()) << report.message;

  auto * clip = lane->MidiClips::get_children_view ().front ();
  EXPECT_EQ (id_of (*clip), result_id (report, "midi_clip"));
  EXPECT_EQ (clip->name ()->name (), QString ("Verse"));
  EXPECT_DOUBLE_EQ (clip->position ()->ticks (), 480.0);
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 1920.0);
  // the loop covers the whole clip
  EXPECT_DOUBLE_EQ (clip->loopEndPosition ()->ticks (), 1920.0);
}

TEST_F (OperationsTest, ClipAddMidiWithoutALengthGetsTheDefaultLength)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  auto * lane = first_lane (*track);
  // the factory of the fixture gives a new timeline object this length
  constexpr double default_length = 100.0;

  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_midi_operation (), lane, at (0.0), std::nullopt, std::nullopt,
        std::nullopt)
      .applied ());
  auto * clip = lane->MidiClips::get_children_view ().front ();
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), default_length);
}

// The length of the call sizes the clip; a note may end after the clip
TEST_F (OperationsTest, ClipAddMidiWithNotesTakesTheLengthOfTheCall)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  auto * lane = first_lane (*track);

  const auto report = dispatcher.invoke (
    clip_add_midi_operation (), lane, at (0.0), units::ticks (480.0),
    std::vector<dsp::MidiFile::Note>{ make_note (60, 0.0, 960.0) },
    std::nullopt);
  ASSERT_TRUE (report.applied ()) << report.message;

  auto * clip = lane->MidiClips::get_children_view ().front ();
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 480.0);
  const auto notes = clip->MidiNotes::get_children_view ();
  ASSERT_EQ (notes.size (), 1u);
  EXPECT_DOUBLE_EQ (notes.front ()->length ()->ticks (), 960.0);
}

TEST_F (OperationsTest, ClipAddMidiParsesItsArguments)
{
  auto * track = add_midi_track (*track_factory_, *track_collection_);

  const auto report = dispatch (
    {
      "clip", "add_midi"
  },
    nlohmann::json{
      { "owner", id_of (*first_lane (*track)) },
      { "ticks", 480 },
      { "length_ticks", 1920 },
      { "notes",
        nlohmann::json::array (
          { nlohmann::json{
            { "pitch", 60 },
            { "velocity", 100 },
            { "midi_channel", 2 },
            { "start_ticks", 120 },
            { "length_ticks", 240 },
          } }) },
      { "name", "Verse" } });
  ASSERT_TRUE (report.applied ()) << report.message;

  auto * clip = first_lane (*track)->MidiClips::get_children_view ().front ();
  EXPECT_EQ (clip->name ()->name (), QString ("Verse"));
  EXPECT_DOUBLE_EQ (clip->position ()->ticks (), 480.0);
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 1920.0);
  const auto notes = clip->MidiNotes::get_children_view ();
  ASSERT_EQ (notes.size (), 1u);
  auto * added = notes.front ();
  EXPECT_EQ (added->pitch (), 60);
  EXPECT_EQ (added->velocity (), 100);
  EXPECT_EQ (added->midiChannel (), 2);
  EXPECT_DOUBLE_EQ (added->position ()->ticks (), 120.0);
  EXPECT_DOUBLE_EQ (added->length ()->ticks (), 240.0);
}

TEST_F (OperationsTest, ClipAddMidiRefusesALengthBelowOneTick)
{
  auto *     track = add_midi_track (*track_factory_, *track_collection_);
  const auto lane_id = id_of (*first_lane (*track));

  // one tick is the smallest length of an arranger object
  for (const auto length : { 0.0, 0.5, -480.0 })
    {
      const auto report = dispatch (
        {
          "clip", "add_midi"
      },
        nlohmann::json{
          { "owner", lane_id }, { "ticks", 0 }, { "length_ticks", length } });
      ASSERT_TRUE (report.refused ());
      EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
    }
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (OperationsTest, ClipAddMidiRefusesAClipThatEndsPastTheTickBound)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *           track = add_midi_track (*track_factory_, *track_collection_);
  auto *           lane = first_lane (*track);
  constexpr double bound = 1e12;

  // a start and a length whose sum passes the bound
  auto report = dispatcher.invoke (
    clip_add_midi_operation (), lane, at (bound - 100.0), units::ticks (200.0),
    std::nullopt, std::nullopt);
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  // with notes and no length, the last note ends past the bound
  report = dispatcher.invoke (
    clip_add_midi_operation (), lane, at (bound - 100.0), std::nullopt,
    std::vector<dsp::MidiFile::Note>{ make_note (60, 0.0, 960.0) },
    std::nullopt);
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  EXPECT_TRUE (lane->MidiClips::get_children_view ().empty ());
  EXPECT_EQ (undo_stack_->count (), 0);
}

// ============================================================================
// track.get
// ============================================================================

TEST_F (
  OperationsTest,
  TrackGetDescribesTheLanesTheClipSlotsAndTheAutomationTracks)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  track->setName ("Piano");
  auto *              lane = first_lane (*track);
  dsp::MidiFile::Note note;
  note.pitch = 60;
  note.velocity = 90;
  note.end_ticks = units::ticks (960.0);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_midi_operation (), lane, at (480.0), std::nullopt,
        std::vector<dsp::MidiFile::Note>{ note }, utils::Utf8String (u8"Verse"))
      .applied ());
  auto * slot = add_clip_slot_for (*track);
  arranger_parts_->clip_launcher ().scenes ()->scenes ().back ()->setName (
    "Verse");
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_midi_operation (), slot, std::nullopt, std::nullopt,
        std::nullopt, std::nullopt)
      .applied ());
  auto *     clip = lane->MidiClips::get_children_view ().front ();
  auto *     clip_of_slot = slot->clip ();
  const auto automation_tracks =
    track->automationTracklist ()->automation_tracks ()
    | std::ranges::to<std::vector> ();
  ASSERT_FALSE (automation_tracks.empty ());
  auto * automation = automation_tracks.front ();
  ASSERT_NE (automation->parameter (), nullptr);

  const auto report = dispatch (
    {
      "track", "get"
  },
    nlohmann::json{ { "track", id_of (*track) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &result = report.result;

  EXPECT_EQ (
    result.at ("track").at ("uuid").get<std::string> (), id_of (*track));
  EXPECT_EQ (result.at ("track").at ("name").get<std::string> (), "Piano");
  EXPECT_EQ (result.at ("track").at ("type").get<std::string> (), "Midi");

  const auto uuid_of_entry = [] (const nlohmann::json &entry) {
    return entry.at ("uuid").get<std::string> ();
  };
  const auto &lanes = result.at ("lanes");
  const auto  described_lane =
    std::ranges::find (lanes, id_of (*lane), uuid_of_entry);
  ASSERT_NE (described_lane, lanes.end ());
  EXPECT_EQ (
    described_lane->at ("name").get<std::string> (),
    utils::Utf8String::from_qstring (lane->name ()).str ());
  ASSERT_EQ (described_lane->at ("clips").size (), 1u);
  const auto &described_clip = described_lane->at ("clips").at (0);
  EXPECT_EQ (described_clip.at ("uuid").get<std::string> (), id_of (*clip));
  EXPECT_EQ (described_clip.at ("kind").get<std::string> (), "midi_clip");
  EXPECT_DOUBLE_EQ (described_clip.at ("ticks").get<double> (), 480.0);
  EXPECT_DOUBLE_EQ (described_clip.at ("length_ticks").get<double> (), 960.0);

  const auto &clip_slots = result.at ("clip_slots");
  ASSERT_EQ (clip_slots.size (), 1u);
  EXPECT_EQ (clip_slots.at (0).at ("scene_name").get<std::string> (), "Verse");
  EXPECT_EQ (clip_slots.at (0).at ("uuid").get<std::string> (), id_of (*slot));
  EXPECT_EQ (
    clip_slots.at (0).at ("clip").get<std::string> (), id_of (*clip_of_slot));

  const auto &described_automation = result.at ("automation_tracks");
  ASSERT_EQ (described_automation.size (), automation_tracks.size ());
  const auto described = std::ranges::find (
    described_automation, id_of (*automation), uuid_of_entry);
  ASSERT_NE (described, described_automation.end ());
  EXPECT_EQ (
    described->at ("label").get<std::string> (),
    utils::Utf8String::from_qstring (automation->parameter ()->label ()).str ());
  EXPECT_EQ (
    described->at ("parameter").get<std::string> (),
    id_of (*automation->parameter ()));
}

// A scene holds one clip slot per track, also for a track without lanes
TEST_F (OperationsTest, TrackGetOfATrackWithoutLanesDescribesItsEmptySlot)
{
  add_clip_slot_for (*singleton_tracks_->markerTrack ());

  const auto report = dispatch (
    {
      "track", "get"
  },
    nlohmann::json{ { "track", id_of (*singleton_tracks_->markerTrack ()) } });

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (report.result.at ("lanes").empty ());
  EXPECT_TRUE (report.result.at ("automation_tracks").empty ());
  ASSERT_EQ (report.result.at ("clip_slots").size (), 1u);
  EXPECT_TRUE (report.result.at ("clip_slots").at (0).at ("clip").is_null ());
}

TEST_F (
  OperationsTest,
  TrackGetDescribesAudioClipsAndAnAutomationTrackWithoutAParameter)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_audio_track (*track_factory_, *track_collection_);
  auto * lane = first_lane (*track);
  ASSERT_TRUE (
    dispatcher
      .invoke (clip_add_audio_operation (), lane, at (960.0), std::nullopt)
      .applied ());
  auto at_ref = utils::create_object<structure::tracks::AutomationTrack> (
    registry_, tempo_map_wrapper_, registry_);
  track->automationTracklist ()->add_automation_track (at_ref);
  auto * clip = lane->AudioClips::get_children_view ().front ();

  const auto report = dispatch (
    OperationId{
      "track", "get"
  },
    nlohmann::json{ { "track", id_of (*track) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &result = report.result;

  EXPECT_EQ (result.at ("track").at ("type").get<std::string> (), "Audio");
  ASSERT_EQ (result.at ("lanes").size (), 2u);
  const auto &clips = result.at ("lanes").at (0).at ("clips");
  ASSERT_EQ (clips.size (), 1u);
  EXPECT_EQ (clips.at (0).at ("uuid").get<std::string> (), id_of (*clip));
  EXPECT_EQ (clips.at (0).at ("kind").get<std::string> (), "audio_clip");
  EXPECT_DOUBLE_EQ (clips.at (0).at ("ticks").get<double> (), 960.0);
  // a clip without audio has the smallest length of an object
  EXPECT_DOUBLE_EQ (clips.at (0).at ("length_ticks").get<double> (), 1.0);
  // an automation track without a parameter has neither a label nor a
  // parameter
  const auto &automation = result.at ("automation_tracks");
  const auto  described = std::ranges::find (
    automation, id_of (*at_ref), [] (const nlohmann::json &entry) {
      return entry.at ("uuid").get<std::string> ();
    });
  ASSERT_NE (described, automation.end ());
  EXPECT_FALSE (described->contains ("label"));
  EXPECT_FALSE (described->contains ("parameter"));
}

TEST_F (OperationsTest, TrackGetRefusesAUUIDThatNamesNoTrack)
{
  const auto report = dispatch (
    {
      "track", "get"
  },
    nlohmann::json{
      { "track", id_of (arranger_parts_->tempo_object_manager ()) } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);
}

TEST_F (OperationsTest, ChordClipAddRefusesATrackThatIsNotTheChordTrack)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);

  const auto report = dispatcher.invoke (
    clip_add_chord_operation (), singleton_tracks_->markerTrack (), at (0.0),
    std::nullopt, std::nullopt);

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (OperationsTest, ChordClipAddPutsTheClipOnTheChordTrack)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              chord_track = singleton_tracks_->chordTrack ();

  const auto report = dispatcher.invoke (
    clip_add_chord_operation (), chord_track, at (300.0), std::nullopt,
    std::nullopt);
  ASSERT_TRUE (report.applied ()) << report.message;

  const auto clips = chord_track->ChordClips::get_children_view ();
  ASSERT_EQ (clips.size (), 1u);
  EXPECT_EQ (id_of (*clips.front ()), result_id (report, "chord_clip"));
  EXPECT_DOUBLE_EQ (clips.front ()->position ()->ticks (), 300.0);
}

TEST_F (OperationsTest, ChordClipAddTakesChordsAndALength)
{
  const nlohmann::json chords = nlohmann::json::array (
    {
      // C major
      nlohmann::json{
                     { "ticks", 0 },
                     { "root_note", "C" },
                     { "chord_type", "Major" },
                     { "chord_accent", "None" },
                     { "inversion", 0 } },
      // G major with the bass note B, first inversion
      nlohmann::json{
                     { "ticks", 960 },
                     { "root_note", "G" },
                     { "chord_type", "Major" },
                     { "chord_accent", "None" },
                     { "bass_note", "B" },
                     { "inversion", 1 } },
  });

  const auto report = dispatch (
    {
      "clip", "add_chord"
  },
    nlohmann::json{
      { "track", id_of (*singleton_tracks_->chordTrack ()) },
      { "ticks", 300 },
      { "length_ticks", 1920 },
      { "chords", chords } });
  ASSERT_TRUE (report.applied ()) << report.message;

  auto *     chord_track = singleton_tracks_->chordTrack ();
  const auto clips = chord_track->ChordClips::get_children_view ();
  ASSERT_EQ (clips.size (), 1u);
  auto * clip = clips.front ();
  EXPECT_EQ (id_of (*clip), result_id (report, "chord_clip"));
  EXPECT_DOUBLE_EQ (clip->position ()->ticks (), 300.0);
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 1920.0);
  const auto added = clip->ChordObjects::get_children_view ();
  ASSERT_EQ (added.size (), 2u);
  const auto at_ticks = [&] (double ticks) {
    return std::ranges::find (added, ticks, [] (const auto * object) {
      return object->position ()->ticks ();
    });
  };
  const auto at_0 = at_ticks (0.0);
  const auto at_960 = at_ticks (960.0);
  ASSERT_NE (at_0, added.end ());
  ASSERT_NE (at_960, added.end ());
  EXPECT_FALSE ((*at_0)->chordDescriptor ()->hasBass ());
  EXPECT_EQ ((*at_960)->chordDescriptor ()->rootNote (), dsp::MusicalNote::G);
  EXPECT_TRUE ((*at_960)->chordDescriptor ()->hasBass ());
  EXPECT_EQ ((*at_960)->chordDescriptor ()->bassNote (), dsp::MusicalNote::B);
  EXPECT_EQ ((*at_960)->chordDescriptor ()->inversion (), 1);

  // the clip and its chord objects are one undo step
  undo_stack_->undo ();
  EXPECT_TRUE (chord_track->ChordClips::get_children_view ().empty ());
  undo_stack_->redo ();
  const auto redone = chord_track->ChordClips::get_children_view ();
  ASSERT_EQ (redone.size (), 1u);
  EXPECT_EQ (redone.front ()->ChordObjects::get_children_view ().size (), 2u);
}

TEST_F (
  OperationsTest,
  ChordClipAddRefusesAChordWithAnInversionOutsideTheRangeOfTheChord)
{
  for (const auto inversion : { -3, 3 })
    {
      SCOPED_TRACE (inversion);
      const auto report = dispatch (
        {
          "clip", "add_chord"
      },
        nlohmann::json{
          { "track", id_of (*singleton_tracks_->chordTrack ()) },
          { "ticks", 0 },
          { "chords",
            nlohmann::json::array (
              { nlohmann::json{
                { "ticks", 0 },
                { "root_note", "C" },
                { "chord_type", "Major" },
                { "chord_accent", "None" },
                { "inversion", inversion } } }) } });

      EXPECT_TRUE (report.refused ()) << report.message;
      EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
      // the reason names the chord object of the list
      EXPECT_NE (report.message.find ("element 0"), std::string::npos);
      EXPECT_NE (report.message.find ("between -2 and 2"), std::string::npos);
    }
  EXPECT_TRUE (
    singleton_tracks_->chordTrack ()->ChordClips::get_children_view ().empty ());
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (OperationsTest, ChordClipAddRefusesAChordWithoutAField)
{
  const auto report = dispatch (
    {
      "clip", "add_chord"
  },
    nlohmann::json{
      { "track", id_of (*singleton_tracks_->chordTrack ()) },
      { "ticks", 0 },
      { "chords",
        nlohmann::json::array (
          { nlohmann::json{
            { "ticks", 0 }, { "root_note", "C" }, { "chord_type", "Major" } } }) } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::MissingParameter);
  EXPECT_NE (report.message.find ("chord_accent"), std::string::npos);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (OperationsTest, AutomationClipAddRefusesAnAutomationTrackOfAnotherTrack)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              track = add_audio_track_directly ();
  auto *              other_track = add_audio_track_directly ();
  auto *              automation =
    other_track->automationTracklist ()->automation_track_at (0);

  const auto report = dispatcher.invoke (
    clip_add_automation_operation (), track, automation, at (0.0), std::nullopt,
    std::nullopt);

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (
  OperationsTest,
  AutomationClipAddRefusesAnAutomationTrackWithoutAParameter)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              track = add_audio_track_directly ();
  auto at_ref = utils::create_object<structure::tracks::AutomationTrack> (
    registry_, tempo_map_wrapper_, registry_);
  auto * automation =
    track->automationTracklist ()->add_automation_track (at_ref);
  ASSERT_EQ (automation->parameter (), nullptr);

  const auto report = dispatcher.invoke (
    clip_add_automation_operation (), track, automation, at (0.0), std::nullopt,
    std::nullopt);

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (OperationsTest, AutomationClipAddPutsTheClipOnTheAutomationTrack)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              track = add_audio_track_directly ();
  auto *              automation_tracklist = track->automationTracklist ();
  ASSERT_NE (automation_tracklist, nullptr);
  ASSERT_GT (automation_tracklist->rowCount (), 0);
  auto * automation = automation_tracklist->automation_track_at (0);

  const auto report = dispatcher.invoke (
    clip_add_automation_operation (), track, automation, at (0.0), std::nullopt,
    std::nullopt);
  ASSERT_TRUE (report.applied ()) << report.message;

  const auto clips = automation->structure::arrangement::ArrangerObjectOwner<
    structure::arrangement::AutomationClip>::get_children_view ();
  ASSERT_EQ (clips.size (), 1u);
  EXPECT_EQ (id_of (*clips.front ()), result_id (report, "automation_clip"));
}

TEST_F (OperationsTest, AutomationClipAddTakesPointsAndALength)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              track = add_audio_track_directly ();
  auto * automation = track->automationTracklist ()->automation_track_at (0);

  const auto report = dispatcher.invoke (
    clip_add_automation_operation (), track, automation, at (0.0),
    units::ticks (1920.0),
    std::vector<AutomationPointSpec>{
      { .ticks = units::ticks (0.0),    .value = 0.0 },
      { .ticks = units::ticks (960.0),  .value = 0.5 },
      { .ticks = units::ticks (1920.0), .value = 1.0 }
  });
  ASSERT_TRUE (report.applied ()) << report.message;

  using structure::arrangement::ArrangerObjectOwner;
  using structure::arrangement::AutomationClip;
  using structure::arrangement::AutomationPoint;
  auto * clip =
    automation->ArrangerObjectOwner<AutomationClip>::get_children_view ()
      .front ();
  EXPECT_EQ (id_of (*clip), result_id (report, "automation_clip"));
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 1920.0);
  const auto points =
    clip->ArrangerObjectOwner<AutomationPoint>::get_children_view ();
  ASSERT_EQ (points.size (), 3u);
  EXPECT_DOUBLE_EQ (points.front ()->position ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (points.back ()->position ()->ticks (), 1920.0);
  EXPECT_FLOAT_EQ (points.back ()->value (), 1.0f);

  // the clip and its points are one undo step
  undo_stack_->undo ();
  EXPECT_TRUE (
    automation->ArrangerObjectOwner<AutomationClip>::get_children_view ()
      .empty ());
  undo_stack_->redo ();
  ASSERT_EQ (
    automation->ArrangerObjectOwner<AutomationClip>::get_children_view ().size (),
    1u);
}

TEST_F (OperationsTest, AutomationClipAddRefusesAPointOutsideTheValueRange)
{
  auto * track = add_audio_track_directly ();
  auto * automation = track->automationTracklist ()->automation_track_at (0);

  const auto report = dispatch (
    {
      "clip", "add_automation"
  },
    nlohmann::json{
      { "track", id_of (*track) },
      { "automation_track", id_of (*automation) },
      { "ticks", 0 },
      { "points",
        nlohmann::json::array (
          { nlohmann::json{ { "ticks", 0 }, { "value", 1.5 } } }) } });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  // the reason names the point of the list
  EXPECT_NE (report.message.find ("element 0"), std::string::npos);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (OperationsTest, ScaleAddRefusesATrackThatIsNotTheChordTrack)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);

  const auto report = dispatcher.invoke (
    scale_add_operation (), singleton_tracks_->markerTrack (), at (0.0),
    dsp::MusicalNote::A, dsp::MusicalScale::ScaleType::Aeolian);

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  EXPECT_EQ (undo_stack_->count (), 0);
}

TEST_F (OperationsTest, ScaleAddPutsTheScaleOfTheCallOnTheChordTrack)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              chord_track = singleton_tracks_->chordTrack ();

  const auto report = dispatcher.invoke (
    scale_add_operation (), chord_track, at (1920.0), dsp::MusicalNote::D,
    dsp::MusicalScale::ScaleType::Dorian);
  ASSERT_TRUE (report.applied ()) << report.message;

  const auto scales = chord_track->ScaleObjects::get_children_view ();
  ASSERT_EQ (scales.size (), 1u);
  EXPECT_EQ (id_of (*scales.front ()), result_id (report, "scale"));
  EXPECT_DOUBLE_EQ (scales.front ()->position ()->ticks (), 1920.0);
  EXPECT_EQ (scales.front ()->scale ()->rootKey (), dsp::MusicalNote::D);
  EXPECT_EQ (
    scales.front ()->scale ()->scaleType (),
    dsp::MusicalScale::ScaleType::Dorian);

  undo_stack_->undo ();
  EXPECT_TRUE (chord_track->ScaleObjects::get_children_view ().empty ());
}

TEST_F (OperationsTest, MidiNoteAddTakesTheOptionalFields)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  auto * lane = first_lane (*track);
  ASSERT_NE (add_midi_clip (dispatcher, *lane), nullptr);
  auto * clip = lane->MidiClips::get_children_view ().front ();

  auto report = dispatcher.invoke (
    note_add_operation (), clip, inside (120.0), 62, units::ticks (480.0), 100,
    3);
  ASSERT_TRUE (report.applied ()) << report.message;

  auto notes = clip->MidiNotes::get_children_view ();
  ASSERT_EQ (notes.size (), 1u);
  auto * note = notes.front ();
  EXPECT_EQ (id_of (*note), result_id (report, "midi_note"));
  EXPECT_EQ (note->pitch (), 62);
  EXPECT_EQ (note->velocity (), 100);
  EXPECT_EQ (note->midiChannel (), 3);
  EXPECT_DOUBLE_EQ (note->position ()->ticks (), 120.0);
  EXPECT_DOUBLE_EQ (note->length ()->ticks (), 480.0);

  // a note without a length, a velocity and a channel gets the length of
  // the last editor object, the default velocity and channel 0
  report = dispatcher.invoke (
    note_add_operation (), clip, inside (0.0), 60, std::nullopt, std::nullopt,
    std::nullopt);
  ASSERT_TRUE (report.applied ()) << report.message;

  notes = clip->MidiNotes::get_children_view ();
  ASSERT_EQ (notes.size (), 2u);
  const auto found =
    std::ranges::find (notes, 60, &structure::arrangement::MidiNote::pitch);
  ASSERT_NE (found, notes.end ());
  note = *found;
  EXPECT_EQ (
    note->velocity (), structure::arrangement::MidiNote::DEFAULT_VELOCITY);
  EXPECT_EQ (note->midiChannel (), 0);
  EXPECT_DOUBLE_EQ (note->length ()->ticks (), 50.0);
}

TEST_F (OperationsTest, MidiNoteAddRefusesALengthBelowOneTick)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  auto * lane = first_lane (*track);
  ASSERT_NE (add_midi_clip (dispatcher, *lane), nullptr);
  auto * clip = lane->MidiClips::get_children_view ().front ();

  const auto report = dispatcher.invoke (
    note_add_operation (), clip, inside (480.0), 60, units::ticks (0.5),
    std::nullopt, std::nullopt);

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_TRUE (clip->MidiNotes::get_children_view ().empty ());
  EXPECT_EQ (undo_stack_->count (), 1);
}

TEST_F (OperationsTest, MidiNoteAddRefusesANoteThatEndsPastTheTickBound)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  auto * lane = first_lane (*track);
  ASSERT_NE (add_midi_clip (dispatcher, *lane), nullptr);
  auto * clip = lane->MidiClips::get_children_view ().front ();

  const auto report = dispatcher.invoke (
    note_add_operation (), clip, inside (1e12 - 100.0), 60,
    units::ticks (200.0), std::nullopt, std::nullopt);

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_TRUE (clip->MidiNotes::get_children_view ().empty ());
  EXPECT_EQ (undo_stack_->count (), 1);
}

TEST_F (OperationsTest, MidiNoteAddParsesItsArguments)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  auto * lane = first_lane (*track);
  ASSERT_NE (add_midi_clip (dispatcher, *lane), nullptr);

  const auto report = dispatch (
    {
      "note", "add"
  },
    nlohmann::json{
      { "clip", id_of (*lane->MidiClips::get_children_view ().front ()) },
      { "ticks", 0 },
      { "pitch", 64 },
      { "length_ticks", 240 },
      { "velocity", 100 },
      { "midi_channel", 2 } });
  ASSERT_TRUE (report.applied ()) << report.message;

  auto * note =
    lane->MidiClips::get_children_view ()
      .front ()
      ->MidiNotes::get_children_view ()
      .front ();
  EXPECT_EQ (note->pitch (), 64);
  EXPECT_EQ (note->velocity (), 100);
  EXPECT_EQ (note->midiChannel (), 2);
  EXPECT_DOUBLE_EQ (note->length ()->ticks (), 240.0);
}

TEST_F (OperationsTest, MidiControlEventAddTakesItsFieldsAndUndoes)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  auto * lane = first_lane (*track);
  ASSERT_NE (add_midi_clip (dispatcher, *lane), nullptr);
  auto * clip = lane->MidiClips::get_children_view ().front ();
  using EventType = structure::arrangement::MidiControlEvent::EventType;

  auto report = dispatcher.invoke (
    midi_add_control_event_operation (), clip, inside (200.0),
    EventType::ControlChange, 0, 1, 64);
  ASSERT_TRUE (report.applied ()) << report.message;

  auto events = clip->ControlEvents::get_children_view ();
  ASSERT_EQ (events.size (), 1u);
  auto * event = events.front ();
  EXPECT_EQ (id_of (*event), result_id (report, "midi_control_event"));
  EXPECT_EQ (event->controlType (), EventType::ControlChange);
  EXPECT_EQ (event->channel (), 0);
  EXPECT_EQ (event->controller (), 1);
  EXPECT_EQ (event->value (), 64);
  EXPECT_DOUBLE_EQ (event->position ()->ticks (), 200.0);

  // a pitch bend takes values up to 16383
  report = dispatcher.invoke (
    midi_add_control_event_operation (), clip, inside (500.0),
    EventType::PitchBend, 2, 0, 8192);
  ASSERT_TRUE (report.applied ()) << report.message;

  // another event type takes values up to 127 only
  report = dispatcher.invoke (
    midi_add_control_event_operation (), clip, inside (600.0),
    EventType::ControlChange, 0, 7, 200);
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  undo_stack_->undo ();
  EXPECT_EQ (clip->ControlEvents::get_children_view ().size (), 1u);
  undo_stack_->redo ();
  EXPECT_EQ (clip->ControlEvents::get_children_view ().size (), 2u);
}

TEST_F (OperationsTest, AutomationPointAddTakesTheValue)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              track = add_audio_track_directly ();
  auto * automation = track->automationTracklist ()->automation_track_at (0);
  const auto clip_report = dispatcher.invoke (
    clip_add_automation_operation (), track, automation, at (0.0), std::nullopt,
    std::nullopt);
  ASSERT_TRUE (clip_report.applied ()) << clip_report.message;
  auto * clip =
    automation
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::AutomationClip>::get_children_view ()
      .front ();

  const auto report = dispatcher.invoke (
    automation_add_point_operation (), clip, inside (240.0), 0.25);
  ASSERT_TRUE (report.applied ()) << report.message;

  const auto points = clip->structure::arrangement::ArrangerObjectOwner<
    structure::arrangement::AutomationPoint>::get_children_view ();
  ASSERT_EQ (points.size (), 1u);
  EXPECT_EQ (id_of (*points.front ()), result_id (report, "automation_point"));
  EXPECT_DOUBLE_EQ (points.front ()->position ()->ticks (), 240.0);
  EXPECT_FLOAT_EQ (points.front ()->value (), 0.25f);
}

TEST_F (OperationsTest, ChordObjectAddTakesTheDescriptor)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              chord_track = singleton_tracks_->chordTrack ();
  const auto          clip_report = dispatcher.invoke (
    clip_add_chord_operation (), chord_track, at (0.0), std::nullopt,
    std::nullopt);
  ASSERT_TRUE (clip_report.applied ()) << clip_report.message;
  auto * clip = chord_track->ChordClips::get_children_view ().front ();

  // D minor 7 with the bass note A, first inversion
  auto report = dispatcher.invoke (
    chord_add_operation (), clip, inside (0.0), dsp::MusicalNote::D,
    dsp::ChordType::Minor, dsp::ChordAccent::Seventh, dsp::MusicalNote::A, 1);
  ASSERT_TRUE (report.applied ()) << report.message;

  const auto chords = clip->ChordObjects::get_children_view ();
  ASSERT_EQ (chords.size (), 1u);
  auto * descriptor = chords.front ()->chordDescriptor ();
  EXPECT_EQ (id_of (*chords.front ()), result_id (report, "chord_object"));
  EXPECT_EQ (descriptor->rootNote (), dsp::MusicalNote::D);
  EXPECT_EQ (descriptor->chordType (), dsp::ChordType::Minor);
  EXPECT_EQ (descriptor->chordAccent (), dsp::ChordAccent::Seventh);
  EXPECT_TRUE (descriptor->hasBass ());
  EXPECT_EQ (descriptor->bassNote (), dsp::MusicalNote::A);
  EXPECT_EQ (descriptor->inversion (), 1);

  // a chord object without a bass note
  report = dispatcher.invoke (
    chord_add_operation (), clip, inside (480.0), dsp::MusicalNote::E,
    dsp::ChordType::Diminished, dsp::ChordAccent::Ninth, std::nullopt, 2);
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto added = clip->ChordObjects::get_children_view ();
  ASSERT_EQ (added.size (), 2u);
  const auto second_at_480 =
    std::ranges::find (added, 480.0, [] (const auto * object) {
      return object->position ()->ticks ();
    });
  ASSERT_NE (second_at_480, added.end ());
  auto * second = *second_at_480;
  EXPECT_FALSE (second->chordDescriptor ()->hasBass ());
  EXPECT_EQ (second->chordDescriptor ()->inversion (), 2);

  undo_stack_->undo ();
  EXPECT_EQ (clip->ChordObjects::get_children_view ().size (), 1u);
  undo_stack_->redo ();
  EXPECT_EQ (clip->ChordObjects::get_children_view ().size (), 2u);
}

namespace
{

/** An empty chord clip at the start of @p chord_track. */
structure::arrangement::ChordClip *
add_chord_clip (
  OperationDispatcher            &dispatcher,
  structure::tracks::ChordTrack * chord_track)
{
  const auto report = dispatcher.invoke (
    clip_add_chord_operation (), chord_track, at (0.0), std::nullopt,
    std::nullopt);
  EXPECT_TRUE (report.applied ()) << report.message;
  return chord_track->ChordClips::get_children_view ().front ();
}

} // namespace

// A chord without an accent has three notes, so its inversions run from
// -2 to 2
TEST_F (OperationsTest, ChordObjectAddRefusesAnInversionOutsideTheRangeOfTheChord)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * clip = add_chord_clip (dispatcher, singleton_tracks_->chordTrack ());
  const auto count = undo_stack_->count ();

  for (const auto inversion : { -3, 3 })
    {
      SCOPED_TRACE (inversion);
      const auto report = dispatcher.invoke (
        chord_add_operation (), clip, inside (0.0), dsp::MusicalNote::C,
        dsp::ChordType::Major, dsp::ChordAccent::None, std::nullopt, inversion);

      EXPECT_TRUE (report.refused ()) << report.message;
      EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
      EXPECT_NE (report.message.find ("between -2 and 2"), std::string::npos);
    }
  EXPECT_TRUE (clip->ChordObjects::get_children_view ().empty ());
  EXPECT_EQ (undo_stack_->count (), count);
}

// A negative inversion drops the highest note of the chord an octave
TEST_F (OperationsTest, ChordObjectAddTakesANegativeInversion)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * clip = add_chord_clip (dispatcher, singleton_tracks_->chordTrack ());

  const auto report = dispatcher.invoke (
    chord_add_operation (), clip, inside (0.0), dsp::MusicalNote::C,
    dsp::ChordType::Major, dsp::ChordAccent::None, std::nullopt, -1);

  ASSERT_TRUE (report.applied ()) << report.message;
  const auto * chord = clip->ChordObjects::get_children_view ().front ();
  EXPECT_EQ (chord->chordDescriptor ()->inversion (), -1);

  undo_stack_->undo ();
  EXPECT_TRUE (clip->ChordObjects::get_children_view ().empty ());
}

TEST_F (
  OperationsTest,
  ChordObjectSetDescriptorRefusesAnInversionOutsideTheRangeOfTheChord)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * clip = add_chord_clip (dispatcher, singleton_tracks_->chordTrack ());
  ASSERT_TRUE (
    dispatcher
      .invoke (
        chord_add_operation (), clip, inside (0.0), dsp::MusicalNote::C,
        dsp::ChordType::Major, dsp::ChordAccent::None, std::nullopt, 0)
      .applied ());
  auto *     chord = clip->ChordObjects::get_children_view ().front ();
  const auto count = undo_stack_->count ();

  for (const auto inversion : { -3, 3 })
    {
      SCOPED_TRACE (inversion);
      const auto report = dispatcher.invoke (
        chord_set_descriptor_operation (),
        std::vector<structure::arrangement::ChordObject *>{ chord },
        dsp::MusicalNote::A, dsp::ChordType::Minor, dsp::ChordAccent::None,
        std::nullopt, inversion);

      EXPECT_TRUE (report.refused ()) << report.message;
      EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
      EXPECT_NE (report.message.find ("between -2 and 2"), std::string::npos);
    }
  EXPECT_EQ (chord->chordDescriptor ()->rootNote (), dsp::MusicalNote::C);
  EXPECT_EQ (chord->chordDescriptor ()->inversion (), 0);
  EXPECT_EQ (undo_stack_->count (), count);
}

TEST_F (OperationsTest, ChordObjectSetDescriptorTakesANegativeInversion)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * clip = add_chord_clip (dispatcher, singleton_tracks_->chordTrack ());
  ASSERT_TRUE (
    dispatcher
      .invoke (
        chord_add_operation (), clip, inside (0.0), dsp::MusicalNote::C,
        dsp::ChordType::Major, dsp::ChordAccent::None, std::nullopt, 0)
      .applied ());
  auto * chord = clip->ChordObjects::get_children_view ().front ();

  const auto report = dispatcher.invoke (
    chord_set_descriptor_operation (),
    std::vector<structure::arrangement::ChordObject *>{ chord },
    dsp::MusicalNote::A, dsp::ChordType::Minor, dsp::ChordAccent::None,
    std::nullopt, -1);

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (chord->chordDescriptor ()->inversion (), -1);

  undo_stack_->undo ();
  EXPECT_EQ (chord->chordDescriptor ()->inversion (), 0);
}

// Two edits of the same chord object in a row are one history entry
TEST_F (
  OperationsTest,
  ChordObjectSetDescriptorOfOneObjectMergesWithTheEditBeforeIt)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * clip = add_chord_clip (dispatcher, singleton_tracks_->chordTrack ());
  ASSERT_TRUE (
    dispatcher
      .invoke (
        chord_add_operation (), clip, inside (0.0), dsp::MusicalNote::C,
        dsp::ChordType::Major, dsp::ChordAccent::None, std::nullopt, 0)
      .applied ());
  auto *     chord = clip->ChordObjects::get_children_view ().front ();
  const auto count = undo_stack_->count ();

  for (const auto root : { dsp::MusicalNote::A, dsp::MusicalNote::G })
    {
      const auto report = dispatcher.invoke (
        chord_set_descriptor_operation (),
        std::vector<structure::arrangement::ChordObject *>{ chord }, root,
        dsp::ChordType::Minor, dsp::ChordAccent::None, std::nullopt, 0);
      ASSERT_TRUE (report.applied ()) << report.message;
    }
  EXPECT_EQ (chord->chordDescriptor ()->rootNote (), dsp::MusicalNote::G);
  EXPECT_EQ (undo_stack_->count (), count + 1);

  undo_stack_->undo ();
  EXPECT_EQ (chord->chordDescriptor ()->rootNote (), dsp::MusicalNote::C);
  EXPECT_EQ (chord->chordDescriptor ()->chordType (), dsp::ChordType::Major);
  undo_stack_->redo ();
  EXPECT_EQ (chord->chordDescriptor ()->rootNote (), dsp::MusicalNote::G);
  EXPECT_EQ (chord->chordDescriptor ()->chordType (), dsp::ChordType::Minor);
}

TEST_F (OperationsTest, ChordObjectSetDescriptorEditsEachObjectAsOneUndoStep)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              chord_track = singleton_tracks_->chordTrack ();
  const auto          clip_report = dispatcher.invoke (
    clip_add_chord_operation (), chord_track, at (0.0), std::nullopt,
    std::nullopt);
  ASSERT_TRUE (clip_report.applied ()) << clip_report.message;
  auto * clip = chord_track->ChordClips::get_children_view ().front ();
  for (
    const auto [ticks, root] : std::array{
      std::pair{ 0.0,   dsp::MusicalNote::C },
      std::pair{ 480.0, dsp::MusicalNote::G }
  })
    {
      const auto added = dispatcher.invoke (
        chord_add_operation (), clip, inside (ticks), root,
        dsp::ChordType::Major, dsp::ChordAccent::None, std::nullopt, 0);
      ASSERT_TRUE (added.applied ()) << added.message;
    }
  const auto objects = clip->ChordObjects::get_children_view ();
  ASSERT_EQ (objects.size (), 2u);
  const auto count_before = undo_stack_->count ();

  // both become A minor
  const auto report = dispatcher.invoke (
    chord_set_descriptor_operation (),
    std::vector<structure::arrangement::ChordObject *>{
      objects.front (), objects.back () },
    dsp::MusicalNote::A, dsp::ChordType::Minor, dsp::ChordAccent::None,
    std::nullopt, 0);
  ASSERT_TRUE (report.applied ()) << report.message;

  for (auto * object : objects)
    {
      EXPECT_EQ (object->chordDescriptor ()->rootNote (), dsp::MusicalNote::A);
      EXPECT_EQ (
        object->chordDescriptor ()->chordType (), dsp::ChordType::Minor);
    }
  ASSERT_EQ (report.affected_objects.size (), 2u);
  EXPECT_EQ (undo_stack_->count (), count_before + 1);

  undo_stack_->undo ();
  EXPECT_EQ (
    objects.front ()->chordDescriptor ()->rootNote (), dsp::MusicalNote::C);
  EXPECT_EQ (
    objects.back ()->chordDescriptor ()->rootNote (), dsp::MusicalNote::G);
  undo_stack_->redo ();
  EXPECT_EQ (
    objects.front ()->chordDescriptor ()->rootNote (), dsp::MusicalNote::A);
  EXPECT_EQ (
    objects.back ()->chordDescriptor ()->rootNote (), dsp::MusicalNote::A);
}

TEST_F (OperationsTest, ChordObjectSetDescriptorRefusesAChordObjectNamedTwice)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * clip = add_chord_clip (dispatcher, singleton_tracks_->chordTrack ());
  ASSERT_TRUE (
    dispatcher
      .invoke (
        chord_add_operation (), clip, inside (0.0), dsp::MusicalNote::C,
        dsp::ChordType::Major, dsp::ChordAccent::None, std::nullopt, 0)
      .applied ());
  auto *     chord = clip->ChordObjects::get_children_view ().front ();
  const auto count = undo_stack_->count ();

  const auto report = dispatcher.invoke (
    chord_set_descriptor_operation (),
    std::vector<structure::arrangement::ChordObject *>{ chord, chord },
    dsp::MusicalNote::A, dsp::ChordType::Minor, dsp::ChordAccent::None,
    std::nullopt, 0);

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_EQ (chord->chordDescriptor ()->rootNote (), dsp::MusicalNote::C);
  EXPECT_EQ (undo_stack_->count (), count);
}

// ============================================================================
// clip.get
// ============================================================================

TEST_F (OperationsTest, ClipGetDescribesTheClipAndItsObjects)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  track->setName ("Piano");
  auto * lane = first_lane (*track);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_midi_operation (), lane, at (480.0), std::nullopt,
        std::vector<dsp::MidiFile::Note>{
          make_note (60, 240.0, 960.0), make_note (62, 120.0, 480.0) },
        utils::Utf8String (u8"Verse"))
      .applied ());
  auto * clip = lane->MidiClips::get_children_view ().front ();
  ASSERT_TRUE (
    dispatcher
      .invoke (
        midi_add_control_event_operation (), clip, inside (200.0),
        structure::arrangement::MidiControlEvent::EventType::ControlChange, 0,
        1, 64)
      .applied ());
  const auto notes = clip->MidiNotes::get_sorted_children_view ();

  const auto report = dispatch (
    {
      "clip", "get"
  },
    { { "clip", id_of (*clip) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &result = report.result;

  const auto &described_clip = result.at ("clip");
  EXPECT_EQ (described_clip.at ("uuid").get<std::string> (), id_of (*clip));
  EXPECT_EQ (described_clip.at ("kind").get<std::string> (), "midi_clip");
  EXPECT_EQ (described_clip.at ("name").get<std::string> (), "Verse");
  EXPECT_DOUBLE_EQ (described_clip.at ("ticks").get<double> (), 480.0);
  EXPECT_DOUBLE_EQ (described_clip.at ("length_ticks").get<double> (), 960.0);

  // by position: the note at 120, the control event at 200, the note at 240
  const auto &items = result.at ("items");
  ASSERT_EQ (items.size (), 3u);
  EXPECT_EQ (result.at ("total_count").get<int> (), 3);
  EXPECT_TRUE (result.at ("next_cursor").is_null ());

  EXPECT_EQ (
    items.at (0).at ("uuid").get<std::string> (), id_of (*notes.front ()));
  EXPECT_EQ (items.at (0).at ("kind").get<std::string> (), "midi_note");
  EXPECT_DOUBLE_EQ (items.at (0).at ("ticks").get<double> (), 120.0);
  EXPECT_DOUBLE_EQ (items.at (0).at ("length_ticks").get<double> (), 360.0);
  EXPECT_EQ (items.at (0).at ("pitch").get<int> (), 62);
  EXPECT_EQ (items.at (0).at ("velocity").get<int> (), 90);
  EXPECT_EQ (items.at (0).at ("midi_channel").get<int> (), 0);

  EXPECT_EQ (items.at (1).at ("kind").get<std::string> (), "midi_control_event");
  EXPECT_DOUBLE_EQ (items.at (1).at ("ticks").get<double> (), 200.0);
  EXPECT_EQ (
    items.at (1).at ("event_type").get<std::string> (), "ControlChange");
  EXPECT_EQ (items.at (1).at ("channel").get<int> (), 0);
  EXPECT_EQ (items.at (1).at ("controller").get<int> (), 1);
  EXPECT_EQ (items.at (1).at ("value").get<int> (), 64);

  EXPECT_EQ (
    items.at (2).at ("uuid").get<std::string> (), id_of (*notes.back ()));
  EXPECT_EQ (items.at (2).at ("pitch").get<int> (), 60);
  EXPECT_DOUBLE_EQ (items.at (2).at ("ticks").get<double> (), 240.0);
}

TEST_F (OperationsTest, ClipGetPaginatesItsObjects)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  auto * lane = first_lane (*track);
  std::vector<dsp::MidiFile::Note> notes;
  for (const auto i : std::views::iota (0, 5))
    {
      notes.push_back (make_note (60 + i, i * 240.0, i * 240.0 + 120.0));
    }
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_midi_operation (), lane, at (0.0), std::nullopt, notes,
        std::nullopt)
      .applied ());
  auto *     clip = lane->MidiClips::get_children_view ().front ();
  const auto expected =
    clip->MidiNotes::get_sorted_children_view ()
    | std::views::transform ([] (const auto * note) { return id_of (*note); })
    | std::ranges::to<std::vector> ();
  ASSERT_EQ (expected.size (), 5u);

  std::vector<std::string> uuids;
  auto                     report = dispatch (
    {
      "clip", "get"
  },
    { { "clip", id_of (*clip) }, { "limit", 2 } });
  for (int page = 0;; ++page)
    {
      ASSERT_LT (page, 8) << "pagination did not terminate";
      ASSERT_TRUE (report.applied ()) << report.message;
      for (const auto &item : report.result.at ("items"))
        {
          uuids.push_back (item.at ("uuid").get<std::string> ());
        }
      EXPECT_EQ (
        report.result.at ("clip").at ("uuid").get<std::string> (),
        id_of (*clip));
      if (report.result.at ("next_cursor").is_null ())
        {
          break;
        }
      report = dispatch (
        {
          "clip", "get"
      },
        { { "clip", id_of (*clip) },
          { "limit", 2 },
          { "cursor", report.result.at ("next_cursor").get<std::string> () } });
    }

  EXPECT_EQ (report.result.at ("total_count").get<int> (), 5);
  EXPECT_FALSE (report.result.at ("revision_changed").get<bool> ());
  EXPECT_EQ (uuids, expected);
}

TEST_F (OperationsTest, ClipGetDescribesTheChordObjectsOfAChordClip)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * clip = add_chord_clip (dispatcher, singleton_tracks_->chordTrack ());
  ASSERT_TRUE (
    dispatcher
      .invoke (
        chord_add_operation (), clip, inside (0.0), dsp::MusicalNote::D,
        dsp::ChordType::Minor, dsp::ChordAccent::Seventh, dsp::MusicalNote::A, 1)
      .applied ());
  ASSERT_TRUE (
    dispatcher
      .invoke (
        chord_add_operation (), clip, inside (960.0), dsp::MusicalNote::C,
        dsp::ChordType::Major, dsp::ChordAccent::None, std::nullopt, 0)
      .applied ());
  const auto chords = clip->ChordObjects::get_sorted_children_view ();

  const auto report = dispatch (
    {
      "clip", "get"
  },
    { { "clip", id_of (*clip) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (
    report.result.at ("clip").at ("kind").get<std::string> (), "chord_clip");
  const auto &items = report.result.at ("items");
  ASSERT_EQ (items.size (), 2u);

  EXPECT_EQ (
    items.at (0).at ("uuid").get<std::string> (), id_of (*chords.front ()));
  EXPECT_EQ (items.at (0).at ("kind").get<std::string> (), "chord_object");
  EXPECT_DOUBLE_EQ (items.at (0).at ("ticks").get<double> (), 0.0);
  EXPECT_EQ (items.at (0).at ("root_note").get<std::string> (), "D");
  EXPECT_EQ (items.at (0).at ("chord_type").get<std::string> (), "Minor");
  EXPECT_EQ (items.at (0).at ("chord_accent").get<std::string> (), "Seventh");
  EXPECT_EQ (items.at (0).at ("bass_note").get<std::string> (), "A");
  EXPECT_EQ (items.at (0).at ("inversion").get<int> (), 1);

  EXPECT_EQ (
    items.at (1).at ("uuid").get<std::string> (), id_of (*chords.back ()));
  EXPECT_DOUBLE_EQ (items.at (1).at ("ticks").get<double> (), 960.0);
  EXPECT_EQ (items.at (1).at ("chord_type").get<std::string> (), "Major");
  EXPECT_TRUE (items.at (1).at ("bass_note").is_null ());
}

TEST_F (OperationsTest, ClipGetDescribesThePointsOfAnAutomationClip)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              track = add_audio_track_directly ();
  auto * automation = track->automationTracklist ()->automation_track_at (0);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_automation_operation (), track, automation, at (480.0),
        units::ticks (1920.0),
        std::vector<AutomationPointSpec>{
          { .ticks = units::ticks (0.0),    .value = 0.0 },
          { .ticks = units::ticks (960.0),  .value = 0.5 },
          { .ticks = units::ticks (1920.0), .value = 1.0 }
  })
      .applied ());
  using structure::arrangement::ArrangerObjectOwner;
  using structure::arrangement::AutomationClip;
  using structure::arrangement::AutomationPoint;
  auto * clip =
    automation->ArrangerObjectOwner<AutomationClip>::get_children_view ()
      .front ();
  const auto points =
    clip->ArrangerObjectOwner<AutomationPoint>::get_sorted_children_view ()
    | std::ranges::to<std::vector> ();

  const auto report = dispatch (
    {
      "clip", "get"
  },
    { { "clip", id_of (*clip) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (
    report.result.at ("clip").at ("kind").get<std::string> (),
    "automation_clip");
  EXPECT_DOUBLE_EQ (
    report.result.at ("clip").at ("ticks").get<double> (), 480.0);
  EXPECT_DOUBLE_EQ (
    report.result.at ("clip").at ("length_ticks").get<double> (), 1920.0);
  const auto &items = report.result.at ("items");
  ASSERT_EQ (items.size (), 3u);
  for (const auto i : std::views::iota (0uz, items.size ()))
    {
      EXPECT_EQ (
        items.at (i).at ("uuid").get<std::string> (), id_of (*points[i]));
      EXPECT_EQ (
        items.at (i).at ("kind").get<std::string> (), "automation_point");
      EXPECT_DOUBLE_EQ (
        items.at (i).at ("ticks").get<double> (),
        static_cast<double> (i) * 960.0);
    }
  EXPECT_DOUBLE_EQ (items.at (0).at ("value").get<double> (), 0.0);
  EXPECT_DOUBLE_EQ (items.at (1).at ("value").get<double> (), 0.5);
  EXPECT_DOUBLE_EQ (items.at (2).at ("value").get<double> (), 1.0);
}

TEST_F (OperationsTest, ClipGetOfAnAudioClipListsNoObjects)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_audio_track (*track_factory_, *track_collection_);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_audio_operation (), first_lane (*track), at (960.0), std::nullopt)
      .applied ());
  auto * clip = first_lane (*track)->AudioClips::get_children_view ().front ();

  const auto report = dispatch (
    {
      "clip", "get"
  },
    { { "clip", id_of (*clip) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (
    report.result.at ("clip").at ("kind").get<std::string> (), "audio_clip");
  EXPECT_DOUBLE_EQ (
    report.result.at ("clip").at ("ticks").get<double> (), 960.0);
  EXPECT_TRUE (report.result.at ("items").empty ());
  EXPECT_EQ (report.result.at ("total_count").get<int> (), 0);
  EXPECT_TRUE (report.result.at ("next_cursor").is_null ());
}

TEST_F (OperationsTest, ClipGetRefusesAUUIDThatNamesNoClip)
{
  auto * track = add_midi_track (*track_factory_, *track_collection_);

  auto report = dispatch (
    {
      "clip", "get"
  },
    { { "clip", id_of (*track) } });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);

  report = dispatch (
    {
      "clip", "get"
  },
    { { "clip", "not a uuid" } });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
}

// ============================================================================
// marker.list, scale.list, tempo.list
// ============================================================================

TEST_F (OperationsTest, MarkerListListsTheMarkersByPosition)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              marker_track = singleton_tracks_->markerTrack ();
  ASSERT_TRUE (
    dispatcher
      .invoke (
        marker_add_operation (), marker_track, utils::Utf8String (u8"Chorus"),
        at (1920.0))
      .applied ());
  ASSERT_TRUE (
    dispatcher
      .invoke (
        marker_add_operation (), marker_track, utils::Utf8String (u8"Verse"),
        at (480.0))
      .applied ());
  const auto markers =
    marker_track->get_sorted_children_view () | std::ranges::to<std::vector> ();
  ASSERT_EQ (markers.size (), 2u);

  auto report = dispatch ({ "marker", "list" });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &items = report.result.at ("items");
  ASSERT_EQ (items.size (), 2u);
  EXPECT_EQ (
    items.at (0).at ("uuid").get<std::string> (), id_of (*markers.front ()));
  EXPECT_EQ (items.at (0).at ("kind").get<std::string> (), "marker");
  EXPECT_EQ (items.at (0).at ("name").get<std::string> (), "Verse");
  EXPECT_DOUBLE_EQ (items.at (0).at ("ticks").get<double> (), 480.0);
  EXPECT_EQ (items.at (0).at ("marker_type").get<std::string> (), "Custom");
  EXPECT_EQ (items.at (1).at ("name").get<std::string> (), "Chorus");
  EXPECT_EQ (report.result.at ("total_count").get<int> (), 2);
  EXPECT_TRUE (report.result.at ("next_cursor").is_null ());

  // one marker per page
  report = dispatch (
    {
      "marker", "list"
  },
    { { "limit", 1 } });
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_EQ (report.result.at ("items").size (), 1u);
  const auto cursor = report.result.at ("next_cursor").get<std::string> ();
  report = dispatch (
    {
      "marker", "list"
  },
    { { "limit", 1 }, { "cursor", cursor } });
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_EQ (report.result.at ("items").size (), 1u);
  EXPECT_EQ (
    report.result.at ("items").at (0).at ("name").get<std::string> (), "Chorus");
  EXPECT_TRUE (report.result.at ("next_cursor").is_null ());
}

TEST_F (OperationsTest, ScaleListListsTheScaleObjectsByPosition)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              chord_track = singleton_tracks_->chordTrack ();
  ASSERT_TRUE (
    dispatcher
      .invoke (
        scale_add_operation (), chord_track, at (1920.0), dsp::MusicalNote::D,
        dsp::MusicalScale::ScaleType::Dorian)
      .applied ());
  ASSERT_TRUE (
    dispatcher
      .invoke (
        scale_add_operation (), chord_track, at (480.0), dsp::MusicalNote::A,
        dsp::MusicalScale::ScaleType::Aeolian)
      .applied ());
  const auto scales = chord_track->ScaleObjects::get_children_view ();
  ASSERT_EQ (scales.size (), 2u);

  const auto report = dispatch ({ "scale", "list" });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &items = report.result.at ("items");
  ASSERT_EQ (items.size (), 2u);
  EXPECT_EQ (
    items.at (0).at ("uuid").get<std::string> (), id_of (*scales.back ()));
  EXPECT_EQ (items.at (0).at ("kind").get<std::string> (), "scale");
  EXPECT_DOUBLE_EQ (items.at (0).at ("ticks").get<double> (), 480.0);
  EXPECT_EQ (items.at (0).at ("root_note").get<std::string> (), "A");
  EXPECT_EQ (items.at (0).at ("scale_type").get<std::string> (), "Aeolian");
  EXPECT_EQ (
    items.at (1).at ("uuid").get<std::string> (), id_of (*scales.front ()));
  EXPECT_EQ (items.at (1).at ("root_note").get<std::string> (), "D");
  EXPECT_EQ (items.at (1).at ("scale_type").get<std::string> (), "Dorian");
  EXPECT_EQ (report.result.at ("total_count").get<int> (), 2);

  // one scale object per page
  auto paged = dispatch (
    {
      "scale", "list"
  },
    { { "limit", 1 } });
  ASSERT_TRUE (paged.applied ()) << paged.message;
  ASSERT_EQ (paged.result.at ("items").size (), 1u);
  paged = dispatch (
    {
      "scale", "list"
  },
    { { "limit", 1 },
      { "cursor", paged.result.at ("next_cursor").get<std::string> () } });
  ASSERT_TRUE (paged.applied ()) << paged.message;
  ASSERT_EQ (paged.result.at ("items").size (), 1u);
  EXPECT_TRUE (paged.result.at ("next_cursor").is_null ());
}

TEST_F (OperationsTest, TempoListListsTheEventsByPosition)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        tempo_add_operation (), at (1920.0), 140.0,
        dsp::TempoEventWrapper::CurveType::Linear)
      .applied ());
  ASSERT_TRUE (
    dispatcher
      .invoke (
        tempo_add_operation (), at (480.0), 110.0,
        dsp::TempoEventWrapper::CurveType::Constant)
      .applied ());
  ASSERT_TRUE (
    dispatcher.invoke (tempo_add_time_signature_operation (), at (3840.0), 6, 8)
      .applied ());
  auto      &manager = arranger_parts_->tempo_object_manager ();
  const auto tempos =
    manager.TempoObjects::get_children_view () | std::ranges::to<std::vector> ();
  const auto signatures =
    manager.TimeSignatureObjects::get_children_view ()
    | std::ranges::to<std::vector> ();
  ASSERT_EQ (tempos.size (), 2u);
  ASSERT_EQ (signatures.size (), 1u);

  const auto report = dispatch ({ "tempo", "list" });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &items = report.result.at ("items");
  ASSERT_EQ (items.size (), 3u);
  EXPECT_EQ (
    items.at (0).at ("uuid").get<std::string> (), id_of (*tempos.back ()));
  EXPECT_EQ (items.at (0).at ("kind").get<std::string> (), "tempo");
  EXPECT_DOUBLE_EQ (items.at (0).at ("ticks").get<double> (), 480.0);
  EXPECT_DOUBLE_EQ (items.at (0).at ("bpm").get<double> (), 110.0);
  EXPECT_EQ (items.at (0).at ("curve_type").get<std::string> (), "Constant");
  EXPECT_EQ (
    items.at (1).at ("uuid").get<std::string> (), id_of (*tempos.front ()));
  EXPECT_DOUBLE_EQ (items.at (1).at ("ticks").get<double> (), 1920.0);
  EXPECT_DOUBLE_EQ (items.at (1).at ("bpm").get<double> (), 140.0);
  EXPECT_EQ (items.at (1).at ("curve_type").get<std::string> (), "Linear");
  EXPECT_EQ (
    items.at (2).at ("uuid").get<std::string> (), id_of (*signatures.front ()));
  EXPECT_EQ (items.at (2).at ("kind").get<std::string> (), "time_signature");
  EXPECT_DOUBLE_EQ (items.at (2).at ("ticks").get<double> (), 3840.0);
  EXPECT_EQ (items.at (2).at ("numerator").get<int> (), 6);
  EXPECT_EQ (items.at (2).at ("denominator").get<int> (), 8);
  EXPECT_EQ (report.result.at ("total_count").get<int> (), 3);

  // two events per page, and the base on every page
  auto paged = dispatch (
    {
      "tempo", "list"
  },
    { { "limit", 2 } });
  ASSERT_TRUE (paged.applied ()) << paged.message;
  ASSERT_EQ (paged.result.at ("items").size (), 2u);
  EXPECT_TRUE (paged.result.at ("base").contains ("bpm"));
  paged = dispatch (
    {
      "tempo", "list"
  },
    { { "limit", 2 },
      { "cursor", paged.result.at ("next_cursor").get<std::string> () } });
  ASSERT_TRUE (paged.applied ()) << paged.message;
  ASSERT_EQ (paged.result.at ("items").size (), 1u);
  EXPECT_TRUE (paged.result.at ("next_cursor").is_null ());
}

TEST_F (OperationsTest, TempoListReportsTheBaseTempoAndTheBaseTimeSignature)
{
  tempo_map_wrapper_.setBaseBpm (140.0);
  tempo_map_wrapper_.setBaseTimeSignatureNumerator (6);
  tempo_map_wrapper_.setBaseTimeSignatureDenominator (8);

  const auto report = dispatch ({ "tempo", "list" });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &base = report.result.at ("base");
  EXPECT_DOUBLE_EQ (base.at ("bpm").get<double> (), 140.0);
  EXPECT_EQ (base.at ("numerator").get<int> (), 6);
  EXPECT_EQ (base.at ("denominator").get<int> (), 8);
  EXPECT_TRUE (report.result.at ("items").empty ());
  EXPECT_EQ (report.result.at ("total_count").get<int> (), 0);
}

TEST_F (OperationsTest, TempoListOrdersEventsOfTheSameTickByUUID)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        tempo_add_operation (), at (1920.0), 140.0,
        dsp::TempoEventWrapper::CurveType::Constant)
      .applied ());
  ASSERT_TRUE (
    dispatcher.invoke (tempo_add_time_signature_operation (), at (1920.0), 6, 8)
      .applied ());

  const auto report = dispatch ({ "tempo", "list" });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &items = report.result.at ("items");
  ASSERT_EQ (items.size (), 2u);
  EXPECT_LT (
    items.at (0).at ("uuid").get<std::string> (),
    items.at (1).at ("uuid").get<std::string> ());
}

// ============================================================================
// track.get: the clips of the automation tracks and the objects the track
// owns
// ============================================================================

TEST_F (OperationsTest, TrackGetListsTheClipsOfTheAutomationTracks)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              track = add_audio_track_directly ();
  track->setName ("Drums");
  auto * automation = track->automationTracklist ()->automation_track_at (0);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_automation_operation (), track, automation, at (480.0),
        units::ticks (960.0), std::nullopt)
      .applied ());
  using structure::arrangement::ArrangerObjectOwner;
  using structure::arrangement::AutomationClip;
  auto * clip =
    automation->ArrangerObjectOwner<AutomationClip>::get_children_view ()
      .front ();

  const auto report = dispatch (
    {
      "track", "get"
  },
    { { "track", id_of (*track) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &automation_tracks = report.result.at ("automation_tracks");
  const auto  described = std::ranges::find (
    automation_tracks, id_of (*automation), [] (const nlohmann::json &entry) {
      return entry.at ("uuid").get<std::string> ();
    });
  ASSERT_NE (described, automation_tracks.end ());
  ASSERT_EQ (described->at ("clips").size (), 1u);
  const auto &described_clip = described->at ("clips").at (0);
  EXPECT_EQ (described_clip.at ("uuid").get<std::string> (), id_of (*clip));
  EXPECT_EQ (described_clip.at ("kind").get<std::string> (), "automation_clip");
  EXPECT_DOUBLE_EQ (described_clip.at ("ticks").get<double> (), 480.0);
  EXPECT_DOUBLE_EQ (described_clip.at ("length_ticks").get<double> (), 960.0);

  // an audio track owns no object itself
  EXPECT_TRUE (report.result.at ("objects").empty ());
}

TEST_F (OperationsTest, TrackGetListsTheObjectsTheTrackOwns)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              chord_track = singleton_tracks_->chordTrack ();
  ASSERT_TRUE (
    dispatcher
      .invoke (
        scale_add_operation (), chord_track, at (480.0), dsp::MusicalNote::A,
        dsp::MusicalScale::ScaleType::Aeolian)
      .applied ());
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_chord_operation (), chord_track, at (1920.0),
        units::ticks (960.0), std::nullopt)
      .applied ());
  const auto scales = chord_track->ScaleObjects::get_children_view ();
  const auto clips = chord_track->ChordClips::get_children_view ();
  ASSERT_EQ (scales.size (), 1u);
  ASSERT_EQ (clips.size (), 1u);

  auto report = dispatch (
    {
      "track", "get"
  },
    { { "track", id_of (*chord_track) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &objects = report.result.at ("objects");
  ASSERT_EQ (objects.size (), 2u);
  EXPECT_EQ (
    objects.at (0).at ("uuid").get<std::string> (), id_of (*scales.front ()));
  EXPECT_EQ (objects.at (0).at ("kind").get<std::string> (), "scale");
  EXPECT_EQ (
    objects.at (1).at ("uuid").get<std::string> (), id_of (*clips.front ()));
  EXPECT_EQ (objects.at (1).at ("kind").get<std::string> (), "chord_clip");
  EXPECT_DOUBLE_EQ (objects.at (1).at ("ticks").get<double> (), 1920.0);

  auto * marker_track = singleton_tracks_->markerTrack ();
  ASSERT_TRUE (
    dispatcher
      .invoke (
        marker_add_operation (), marker_track, utils::Utf8String (u8"Verse"),
        at (480.0))
      .applied ());
  report = dispatch (
    {
      "track", "get"
  },
    { { "track", id_of (*marker_track) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &markers = report.result.at ("objects");
  ASSERT_EQ (markers.size (), 1u);
  EXPECT_EQ (markers.at (0).at ("kind").get<std::string> (), "marker");
  EXPECT_EQ (markers.at (0).at ("name").get<std::string> (), "Verse");
}

// ============================================================================
// the lists of a session without a marker track or a chord track
// ============================================================================

TEST_F (OperationsTest, MarkerListRefusesASessionWithoutAMarkerTrack)
{
  auto singletons = std::make_unique<structure::tracks::SingletonTracks> ();
  auto environment =
    make_environment (nullptr, SessionHooks{}, singletons.get ());
  OperationDispatcher dispatcher (operation_registry_, *environment);

  const auto report =
    dispatcher.invoke (marker_list_operation (), 1000, std::string ());

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unavailable);
}

TEST_F (OperationsTest, ScaleListRefusesASessionWithoutAChordTrack)
{
  auto singletons = std::make_unique<structure::tracks::SingletonTracks> ();
  auto environment =
    make_environment (nullptr, SessionHooks{}, singletons.get ());
  OperationDispatcher dispatcher (operation_registry_, *environment);

  const auto report =
    dispatcher.invoke (scale_list_operation (), 1000, std::string ());

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unavailable);
}

// ============================================================================
// clip.get: the length of a clip on the timeline
// ============================================================================

TEST_F (OperationsTest, ClipGetReportsTheLengthOfAStretchedClipOnTheTimeline)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_midi_operation (), first_lane (*track), at (0.0),
        units::ticks (3840.0), std::nullopt, std::nullopt)
      .applied ());
  auto * clip = first_lane (*track)->MidiClips::get_children_view ().front ();
  // in source mode the content follows the tempo of its source: at a
  // project tempo twice as fast, the content takes twice the ticks on
  // the timeline
  clip->contentWarp ()->configure_as_source (units::bpm (120.0));
  tempo_map_wrapper_.setBaseBpm (240.0);
  ASSERT_DOUBLE_EQ (clip->length ()->ticks (), 3840.0);
  ASSERT_NEAR (clip->timelineLengthTicks (), 7680.0, 5.0);

  const auto report = dispatch (
    {
      "clip", "get"
  },
    { { "clip", id_of (*clip) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_DOUBLE_EQ (
    report.result.at ("clip").at ("length_ticks").get<double> (),
    clip->timelineLengthTicks ());
}

// ============================================================================
// arranger.remove
// ============================================================================

namespace
{

using Markers =
  structure::arrangement::ArrangerObjectOwner<structure::arrangement::Marker>;
using AutomationClips = structure::arrangement::ArrangerObjectOwner<
  structure::arrangement::AutomationClip>;

/** Removes @p objects through arranger.remove and returns the report. */
OperationReport
remove_objects (
  OperationDispatcher                                  &dispatcher,
  std::vector<structure::arrangement::ArrangerObject *> objects)
{
  return dispatcher.invoke (arranger_remove_operation (), std::move (objects));
}

/** The text of the newest entry of the history. */
std::string
newest_history_text (const undo::UndoStack &stack)
{
  return utils::Utf8String::from_qstring (stack.text (stack.count () - 1)).str ();
}

} // namespace

TEST_F (OperationsTest, ArrangerRemoveRemovesObjectsOfEveryKindOfOwner)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              midi_lane =
    first_lane (*add_midi_track (*track_factory_, *track_collection_));
  auto * audio_lane =
    first_lane (*add_audio_track (*track_factory_, *track_collection_));
  auto * midi_clip = add_midi_clip (dispatcher, *midi_lane);
  ASSERT_NE (midi_clip, nullptr);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        note_add_operation (), midi_clip, inside (0.0), 60, std::nullopt,
        std::nullopt, std::nullopt)
      .applied ());
  auto * note = midi_clip->MidiNotes::get_children_view ().front ();
  ASSERT_TRUE (
    dispatcher
      .invoke (clip_add_audio_operation (), audio_lane, at (0.0), std::nullopt)
      .applied ());
  auto * audio_clip = audio_lane->AudioClips::get_children_view ().front ();
  auto * audio_track = audio_lane->owner_list ()->track ();
  auto * automation_track =
    audio_track->automationTracklist ()->automation_track_at (0);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_automation_operation (), audio_track, automation_track,
        at (0.0), units::ticks (960.0), std::nullopt)
      .applied ());
  auto * automation_clip =
    automation_track->AutomationClips::get_children_view ().front ();
  auto * chord_track = singleton_tracks_->chordTrack ();
  auto * marker_track = singleton_tracks_->markerTrack ();
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_chord_operation (), chord_track, at (1920.0),
        units::ticks (960.0), std::nullopt)
      .applied ());
  auto * chord_clip = chord_track->ChordClips::get_children_view ().front ();
  ASSERT_TRUE (
    dispatcher
      .invoke (
        scale_add_operation (), chord_track, at (480.0), dsp::MusicalNote::A,
        dsp::MusicalScale::ScaleType::Aeolian)
      .applied ());
  auto * scale = chord_track->ScaleObjects::get_children_view ().front ();
  ASSERT_TRUE (
    dispatcher
      .invoke (
        marker_add_operation (), marker_track, utils::Utf8String (u8"Verse"),
        at (480.0))
      .applied ());
  auto * marker = marker_track->Markers::get_children_view ().front ();
  ASSERT_TRUE (
    dispatcher
      .invoke (
        tempo_add_operation (), at (1920.0), 140.0,
        dsp::TempoEventWrapper::CurveType::Constant)
      .applied ());
  ASSERT_TRUE (
    dispatcher.invoke (tempo_add_time_signature_operation (), at (3840.0), 6, 8)
      .applied ());
  auto  &manager = arranger_parts_->tempo_object_manager ();
  auto * tempo = manager.TempoObjects::get_children_view ().front ();
  auto * time_signature =
    manager.TimeSignatureObjects::get_children_view ().front ();

  const int  count = undo_stack_->count ();
  const auto report = remove_objects (
    dispatcher,
    { midi_clip, audio_clip, note, automation_clip, chord_clip, scale, marker,
      tempo, time_signature });
  ASSERT_TRUE (report.applied ()) << report.message;

  // Whether every owner holds its object
  const auto owners_hold = [&] (bool expected) {
    EXPECT_EQ (
      midi_lane->MidiClips::contains_object (midi_clip->get_uuid ()), expected);
    EXPECT_EQ (
      audio_lane->AudioClips::contains_object (audio_clip->get_uuid ()),
      expected);
    EXPECT_EQ (
      midi_clip->MidiNotes::contains_object (note->get_uuid ()), expected);
    EXPECT_EQ (
      automation_track->AutomationClips::contains_object (
        automation_clip->get_uuid ()),
      expected);
    EXPECT_EQ (
      chord_track->ChordClips::contains_object (chord_clip->get_uuid ()),
      expected);
    EXPECT_EQ (
      chord_track->ScaleObjects::contains_object (scale->get_uuid ()), expected);
    EXPECT_EQ (
      marker_track->Markers::contains_object (marker->get_uuid ()), expected);
    EXPECT_EQ (
      manager.TempoObjects::contains_object (tempo->get_uuid ()), expected);
    EXPECT_EQ (
      manager.TimeSignatureObjects::contains_object (time_signature->get_uuid ()),
      expected);
  };

  owners_hold (false);

  // The report names each removed object with its kind
  const std::vector<ObjectRef> expected_affected{
    { id_of (*midi_clip),       "midi_clip"       },
    { id_of (*audio_clip),      "audio_clip"      },
    { id_of (*note),            "midi_note"       },
    { id_of (*automation_clip), "automation_clip" },
    { id_of (*chord_clip),      "chord_clip"      },
    { id_of (*scale),           "scale"           },
    { id_of (*marker),          "marker"          },
    { id_of (*tempo),           "tempo"           },
    { id_of (*time_signature),  "time_signature"  },
  };
  EXPECT_EQ (report.affected_objects, expected_affected);

  // The whole call is one undo step
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (newest_history_text (*undo_stack_), "Delete 9 Object(s)");

  undo_stack_->undo ();
  owners_hold (true);
  undo_stack_->redo ();
  owners_hold (false);
}

TEST_F (OperationsTest, ArrangerRemoveRefusesTheMarkersThatBoundTheSong)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              marker_track = singleton_tracks_->markerTrack ();

  for (
    const auto type :
    { structure::arrangement::Marker::MarkerType::Start,
      structure::arrangement::Marker::MarkerType::End })
    {
      auto *    marker = add_marker_of_type (type);
      const int count = undo_stack_->count ();

      auto report = remove_objects (dispatcher, { marker });
      ASSERT_TRUE (report.refused ()) << report.message;
      EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);

      // A list that also holds a removable marker is refused as a whole
      auto * custom =
        add_marker_of_type (structure::arrangement::Marker::MarkerType::Custom);
      report = remove_objects (dispatcher, { custom, marker });
      ASSERT_TRUE (report.refused ()) << report.message;
      EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
      EXPECT_TRUE (marker_track->Markers::contains_object (marker->get_uuid ()));
      EXPECT_TRUE (marker_track->Markers::contains_object (custom->get_uuid ()));
      EXPECT_EQ (undo_stack_->count (), count);
    }
}

TEST_F (OperationsTest, ArrangerRemoveRefusesAnObjectNamedTwice)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              marker_track = singleton_tracks_->markerTrack ();
  ASSERT_TRUE (
    dispatcher
      .invoke (
        marker_add_operation (), marker_track, utils::Utf8String (u8"Verse"),
        at (480.0))
      .applied ());
  auto *     marker = marker_track->Markers::get_children_view ().front ();
  const auto count = undo_stack_->count ();

  const auto report = remove_objects (dispatcher, { marker, marker });

  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_TRUE (marker_track->Markers::contains_object (marker->get_uuid ()));
  EXPECT_EQ (undo_stack_->count (), count);
}

TEST_F (OperationsTest, ArrangerRemoveRefusesAValueThatIsNoArrangerObject)
{
  add_audio_track_directly ();

  // the UUID of a track
  auto report = dispatch (
    {
      "arranger", "remove"
  },
    { { "objects",
        nlohmann::json::array (
          { uuid_of (*track_collection_->tracks ().front ().get ()) }) } });
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);

  // a string that is no UUID
  report = dispatch (
    {
      "arranger", "remove"
  },
    { { "objects", nlohmann::json::array ({ "not a UUID" }) } });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  // an empty list
  report = dispatch (
    {
      "arranger", "remove"
  },
    { { "objects", nlohmann::json::array () } });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
}

TEST_F (OperationsTest, ArrangerRemoveRefusesAnObjectThatHasNoOwner)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);

  // A note that is attached to nothing
  const auto orphan_note = utils::create_object<
    structure::arrangement::MidiNote> (registry_, tempo_map_wrapper_);
  // A clip held by a clip slot: no lane, automation track or track holds it
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  auto * slot = add_clip_slot_for (*track);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_midi_operation (), slot, std::nullopt, std::nullopt,
        std::nullopt, std::nullopt)
      .applied ());
  const int count = undo_stack_->count ();

  const std::array<structure::arrangement::ArrangerObject *, 2> objects{
    orphan_note.get (), slot->clip ()
  };
  for (auto * object : objects)
    {
      const auto report = remove_objects (dispatcher, { object });
      ASSERT_TRUE (report.refused ()) << report.message;
      EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
      EXPECT_NE (report.message.find ("has no owner"), std::string::npos);
    }
  EXPECT_NE (slot->clip (), nullptr);
  EXPECT_EQ (undo_stack_->count (), count);
}

// Removing the last clip of a track leaves a single empty lane, and undo
// brings the lanes and the clip back
TEST_F (OperationsTest, ArrangerRemoveCollapsesATrackWithoutContentToASingleLane)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_audio_track (*track_factory_, *track_collection_);
  keep_first_lane_only (*track);
  auto * lanes = track->lanes ();
  auto * lane_2 = lanes->addLane ();
  ASSERT_TRUE (
    dispatcher
      .invoke (clip_add_audio_operation (), lane_2, at (0.0), std::nullopt)
      .applied ());
  // Attaching a clip to lane 2 appended a trailing empty lane below it
  ASSERT_EQ (lanes->size (), 3);
  auto * clip = lane_2->AudioClips::get_children_view ().front ();

  ASSERT_TRUE (remove_objects (dispatcher, { clip }).applied ());
  // The track has no content left, so a single empty lane remains
  EXPECT_EQ (lanes->size (), 1);
  EXPECT_TRUE (lanes->at (0)->is_empty ());

  undo_stack_->undo ();
  EXPECT_EQ (lanes->size (), 3);
  EXPECT_TRUE (lane_2->AudioClips::contains_object (clip->get_uuid ()));

  undo_stack_->redo ();
  EXPECT_EQ (lanes->size (), 1);
}

// Removing the only clip of the last lane with content keeps that lane as
// the trailing empty lane and removes the spare lane below it
TEST_F (OperationsTest, ArrangerRemoveKeepsAnEmptiedLaneAsTheTrailingEmptyLane)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_audio_track (*track_factory_, *track_collection_);
  keep_first_lane_only (*track);
  auto * lanes = track->lanes ();
  auto * lane_1 = lanes->getFirstLane ();
  auto * lane_2 = lanes->addLane ();
  ASSERT_TRUE (
    dispatcher
      .invoke (clip_add_audio_operation (), lane_1, at (0.0), std::nullopt)
      .applied ());
  ASSERT_TRUE (
    dispatcher
      .invoke (clip_add_audio_operation (), lane_2, at (0.0), std::nullopt)
      .applied ());
  // Attaching a clip to lane 2 appended a trailing empty lane below it
  ASSERT_EQ (lanes->size (), 3);
  auto * clip_2 = lane_2->AudioClips::get_children_view ().front ();

  ASSERT_TRUE (remove_objects (dispatcher, { clip_2 }).applied ());
  EXPECT_EQ (lanes->size (), 2);
  EXPECT_EQ (lanes->at (1), lane_2);
  EXPECT_TRUE (lane_2->is_empty ());

  undo_stack_->undo ();
  EXPECT_EQ (lanes->size (), 3);
  EXPECT_TRUE (lane_2->AudioClips::contains_object (clip_2->get_uuid ()));
}

// Undo puts the lanes of the track back as they were, with their
// settings
TEST_F (OperationsTest, ArrangerRemoveUndoPutsTheLanesBackAsTheyWere)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_audio_track (*track_factory_, *track_collection_);
  keep_first_lane_only (*track);
  auto * lanes = track->lanes ();
  auto * lane_2 = lanes->addLane ();
  ASSERT_TRUE (
    dispatcher
      .invoke (clip_add_audio_operation (), lane_2, at (0.0), std::nullopt)
      .applied ());
  // Attaching a clip to lane 2 appended a trailing empty lane below it
  ASSERT_EQ (lanes->size (), 3);
  const auto spare_lane_id = lanes->at (2)->get_uuid ();
  lanes->at (2)->setHeight (96.0);
  auto * clip = lane_2->AudioClips::get_children_view ().front ();

  ASSERT_TRUE (remove_objects (dispatcher, { clip }).applied ());
  ASSERT_EQ (lanes->size (), 1);

  undo_stack_->undo ();
  EXPECT_EQ (lanes->size (), 3);
  EXPECT_EQ (lanes->at (1), lane_2);
  EXPECT_EQ (lanes->at (2)->get_uuid (), spare_lane_id);
  EXPECT_DOUBLE_EQ (lanes->at (2)->height (), 96.0);

  undo_stack_->redo ();
  EXPECT_EQ (lanes->size (), 1);
  undo_stack_->undo ();
  EXPECT_EQ (lanes->size (), 3);
  EXPECT_EQ (lanes->at (2)->get_uuid (), spare_lane_id);
}

// A track keeps its last lane when its last clip is removed
TEST_F (OperationsTest, ArrangerRemoveKeepsTheLastLaneOfATrack)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * track = add_audio_track (*track_factory_, *track_collection_);
  auto * lanes = track->lanes ();
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_audio_operation (), lanes->getFirstLane (), at (0.0),
        std::nullopt)
      .applied ());
  auto * clip =
    lanes->getFirstLane ()->AudioClips::get_children_view ().front ();
  ASSERT_EQ (lanes->size (), 2);

  ASSERT_TRUE (remove_objects (dispatcher, { clip }).applied ());
  EXPECT_EQ (lanes->size (), 1);
}

// Calls inside a macro the caller opened join that macro, as the eraser
// tool erases several objects under one step
TEST_F (OperationsTest, ArrangerRemoveJoinsAMacroTheCallerOpened)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              marker_track = singleton_tracks_->markerTrack ();
  ASSERT_TRUE (
    dispatcher
      .invoke (
        marker_add_operation (), marker_track, utils::Utf8String (u8"Verse"),
        at (480.0))
      .applied ());
  auto * marker = marker_track->Markers::get_children_view ().front ();
  auto * chord_track = singleton_tracks_->chordTrack ();
  ASSERT_TRUE (
    dispatcher
      .invoke (
        scale_add_operation (), chord_track, at (480.0), dsp::MusicalNote::A,
        dsp::MusicalScale::ScaleType::Aeolian)
      .applied ());
  auto *     scale = chord_track->ScaleObjects::get_children_view ().front ();
  const auto count = undo_stack_->count ();

  undo_stack_->beginMacro (QString ("Erase Objects"));
  ASSERT_TRUE (remove_objects (dispatcher, { marker }).applied ());
  ASSERT_TRUE (remove_objects (dispatcher, { scale }).applied ());
  undo_stack_->endMacro ();

  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (newest_history_text (*undo_stack_), "Erase Objects");
  EXPECT_FALSE (marker_track->Markers::contains_object (marker->get_uuid ()));
  EXPECT_FALSE (chord_track->ScaleObjects::contains_object (scale->get_uuid ()));

  undo_stack_->undo ();
  EXPECT_TRUE (marker_track->Markers::contains_object (marker->get_uuid ()));
  EXPECT_TRUE (chord_track->ScaleObjects::contains_object (scale->get_uuid ()));
}

// Removing a tempo event needs no cooperation of the engine, as removing a
// marker does
TEST_F (OperationsTest, ArrangerRemoveNeedsNoEngineCooperation)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              marker_track = singleton_tracks_->markerTrack ();
  ASSERT_TRUE (
    dispatcher
      .invoke (
        marker_add_operation (), marker_track, utils::Utf8String (u8"Verse"),
        at (480.0))
      .applied ());
  auto * marker = marker_track->Markers::get_children_view ().front ();
  ASSERT_TRUE (
    dispatcher
      .invoke (
        tempo_add_operation (), at (1920.0), 140.0,
        dsp::TempoEventWrapper::CurveType::Constant)
      .applied ());
  auto * tempo =
    arranger_parts_->tempo_object_manager ()
      .TempoObjects::get_children_view ()
      .front ();

  int requests = engine_request_count_;
  ASSERT_TRUE (remove_objects (dispatcher, { marker }).applied ());
  EXPECT_EQ (engine_request_count_, requests);

  requests = engine_request_count_;
  ASSERT_TRUE (remove_objects (dispatcher, { tempo }).applied ());
  EXPECT_EQ (engine_request_count_, requests);
}

// A removed clip stays in the registry through the undo command's
// reference, so the sweep of the audio pool keeps its blocks until the
// command leaves the history
TEST_F (OperationsTest, ArrangerRemoveKeepsThePoolBlocksOfARemovedClip)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto                temp_dir = utils::io::make_tmp_dir ();
  const auto          pool_dir =
    utils::Utf8String::from_qstring (temp_dir->path ()).to_path () / "pool";
  dsp::AudioPool pool (
    registry_, [pool_dir] () { return pool_dir; },
    [] () { return units::sample_rate (44100); });
  auto * lane =
    first_lane (*add_audio_track (*track_factory_, *track_collection_));
  // A clip that holds one source, the one the helper attaches
  auto clip_ref = utils::create_object<structure::arrangement::AudioClip> (
    registry_, tempo_map_wrapper_, registry_);
  lane->AudioClips::add_object (clip_ref);
  auto * clip = clip_ref.get_object_as<structure::arrangement::AudioClip> ();
  test_helpers::attach_ramp_source (registry_, tempo_map_wrapper_, *clip, 8);
  auto &source =
    clip
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::AudioSourceObject>::get_children_view ()
      .front ()
      ->file_audio_source ();
  source.set_store (pool.get_block_store ());
  source.flush_tail ();
  ASSERT_EQ (source.get_spans ().size (), 1);
  const auto block_path =
    pool.get_block_store ()->get_blocks_directory ()
    / source.get_spans ().front ().block.hex;
  ASSERT_TRUE (std::filesystem::exists (block_path));

  ASSERT_TRUE (remove_objects (dispatcher, { clip }).applied ());

  // The sweep the project save runs keeps the removed clip's block: the
  // clip left its lane and stays registered
  pool.sweep_unused_blocks ();
  EXPECT_TRUE (std::filesystem::exists (block_path));

  undo_stack_->undo ();
  utils::audio::AudioBuffer samples (source.get_num_channels (), 8);
  const auto                read =
    source.read_span (units::samples (0), units::samples (8), samples);
  ASSERT_TRUE (read.has_value ()) << read.error ();
  EXPECT_FLOAT_EQ (samples.getSample (0, 3), 3.f);
  EXPECT_FLOAT_EQ (samples.getSample (1, 7), 7.f);
}

// ============================================================================
// arranger.move, note.transpose, automation.shift_values
// ============================================================================

namespace
{

using AutomationPoints = structure::arrangement::ArrangerObjectOwner<
  structure::arrangement::AutomationPoint>;

/** Moves @p objects through arranger.move and returns the report. */
OperationReport
move_objects (
  OperationDispatcher                                  &dispatcher,
  std::vector<structure::arrangement::ArrangerObject *> objects,
  units::precise_tick_t                                 delta)
{
  return dispatcher.invoke (
    arranger_move_operation (), std::move (objects), delta);
}

/** Transposes @p notes through note.transpose and returns the report. */
OperationReport
transpose_notes (
  OperationDispatcher                            &dispatcher,
  std::vector<structure::arrangement::MidiNote *> notes,
  int                                             semitones)
{
  return dispatcher.invoke (
    note_transpose_operation (), std::move (notes), semitones);
}

/**
 * Shifts the values of @p points through automation.shift_values and
 * returns the report.
 */
OperationReport
shift_values (
  OperationDispatcher                                   &dispatcher,
  std::vector<structure::arrangement::AutomationPoint *> points,
  double                                                 delta)
{
  return dispatcher.invoke (
    automation_shift_values_operation (), std::move (points), delta);
}

/**
 * A MIDI clip on a new MIDI track that holds one note of each of @p
 * pitches, or null when the clip was refused.
 */
structure::arrangement::MidiClip *
add_clip_with_notes (
  OperationDispatcher                &dispatcher,
  structure::tracks::TrackFactory    &factory,
  structure::tracks::TrackCollection &collection,
  std::initializer_list<int>          pitches)
{
  auto * clip = add_midi_clip (
    dispatcher, *first_lane (*add_midi_track (factory, collection)));
  if (clip == nullptr)
    {
      return nullptr;
    }
  for (const int pitch : pitches)
    {
      EXPECT_TRUE (
        dispatcher
          .invoke (
            note_add_operation (), clip, inside (0.0), pitch, std::nullopt,
            std::nullopt, std::nullopt)
          .applied ());
    }
  return clip;
}

/**
 * An automation clip that lasts 960 ticks on a new audio track and
 * holds one point of each of @p values; each point follows the one
 * before it by 240 ticks. Returns null when the clip was refused.
 */
structure::arrangement::AutomationClip *
add_clip_with_points (
  OperationDispatcher                &dispatcher,
  structure::tracks::TrackFactory    &factory,
  structure::tracks::TrackCollection &collection,
  std::initializer_list<double>       values)
{
  auto * track = add_audio_track (factory, collection);
  auto * automation_track =
    track->automationTracklist ()->automation_track_at (0);
  const auto added =
    dispatcher
      .invoke (
        clip_add_automation_operation (), track, automation_track, at (0.0),
        units::ticks (960.0), std::nullopt)
      .applied ();
  if (!added)
    {
      return nullptr;
    }
  auto * clip = automation_track->AutomationClips::get_children_view ().front ();
  double ticks = 0.0;
  for (const double value : values)
    {
      EXPECT_TRUE (
        dispatcher
          .invoke (automation_add_point_operation (), clip, inside (ticks), value)
          .applied ());
      ticks += 240.0;
    }
  return clip;
}

} // namespace

// One call moves objects of every kind of owner by the same number of
// ticks in their own space, as one undo step, and names each in its
// report. The markers that bound the song move like any other marker.
TEST_F (OperationsTest, ArrangerMoveMovesObjectsOfEveryKindOfOwner)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              midi_lane =
    first_lane (*add_midi_track (*track_factory_, *track_collection_));
  auto * audio_lane =
    first_lane (*add_audio_track (*track_factory_, *track_collection_));
  auto * midi_clip = add_midi_clip (dispatcher, *midi_lane);
  ASSERT_NE (midi_clip, nullptr);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        note_add_operation (), midi_clip, inside (0.0), 60, std::nullopt,
        std::nullopt, std::nullopt)
      .applied ());
  auto * note = midi_clip->MidiNotes::get_children_view ().front ();
  ASSERT_TRUE (
    dispatcher
      .invoke (clip_add_audio_operation (), audio_lane, at (0.0), std::nullopt)
      .applied ());
  auto * audio_clip = audio_lane->AudioClips::get_children_view ().front ();
  auto * audio_track = audio_lane->owner_list ()->track ();
  auto * automation_track =
    audio_track->automationTracklist ()->automation_track_at (0);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_automation_operation (), audio_track, automation_track,
        at (0.0), units::ticks (960.0), std::nullopt)
      .applied ());
  auto * automation_clip =
    automation_track->AutomationClips::get_children_view ().front ();
  ASSERT_TRUE (
    dispatcher
      .invoke (
        automation_add_point_operation (), automation_clip, inside (0.0), 0.5)
      .applied ());
  auto * automation_point =
    automation_clip->AutomationPoints::get_children_view ().front ();
  auto * chord_track = singleton_tracks_->chordTrack ();
  auto * marker_track = singleton_tracks_->markerTrack ();
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_chord_operation (), chord_track, at (1920.0),
        units::ticks (960.0), std::nullopt)
      .applied ());
  auto * chord_clip = chord_track->ChordClips::get_children_view ().front ();
  ASSERT_TRUE (
    dispatcher
      .invoke (
        scale_add_operation (), chord_track, at (480.0), dsp::MusicalNote::A,
        dsp::MusicalScale::ScaleType::Aeolian)
      .applied ());
  auto * scale = chord_track->ScaleObjects::get_children_view ().front ();
  ASSERT_TRUE (
    dispatcher
      .invoke (
        marker_add_operation (), marker_track, utils::Utf8String (u8"Verse"),
        at (480.0))
      .applied ());
  auto * marker = marker_track->Markers::get_children_view ().front ();
  using MarkerType = structure::arrangement::Marker::MarkerType;
  auto * start_marker = add_marker_of_type (MarkerType::Start);
  auto * end_marker = add_marker_of_type (MarkerType::End);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        tempo_add_operation (), at (1920.0), 140.0,
        dsp::TempoEventWrapper::CurveType::Constant)
      .applied ());
  auto  &manager = arranger_parts_->tempo_object_manager ();
  auto * tempo = manager.TempoObjects::get_children_view ().front ();
  ASSERT_TRUE (
    dispatcher.invoke (tempo_add_time_signature_operation (), at (3840.0), 4, 4)
      .applied ());
  auto * time_signature =
    manager.TimeSignatureObjects::get_children_view ().back ();

  // A bar at 4/4 takes the time signature of the second bar to the third
  std::vector<structure::arrangement::ArrangerObject *> objects{
    midi_clip,        audio_clip, note,  automation_clip,
    automation_point, chord_clip, scale, marker,
    start_marker,     end_marker, tempo, time_signature,
  };
  const auto positions = [&objects] {
    return objects | std::views::transform ([] (const auto * object) {
             return object->position ()->ticks ();
           })
           | std::ranges::to<std::vector> ();
  };
  const auto before = positions ();
  const int  count = undo_stack_->count ();

  const auto report = move_objects (dispatcher, objects, units::ticks (3840.0));
  ASSERT_TRUE (report.applied ()) << report.message;

  // Each object moved by the delta in its own space
  const auto expect_moved_by = [&positions, &before] (double delta) {
    for (const auto &[after, was] : std::views::zip (positions (), before))
      {
        EXPECT_DOUBLE_EQ (after, was + delta);
      }
  };
  expect_moved_by (3840.0);

  // The report names each moved object with its kind
  const std::vector<ObjectRef> expected_affected{
    { id_of (*midi_clip),        "midi_clip"        },
    { id_of (*audio_clip),       "audio_clip"       },
    { id_of (*note),             "midi_note"        },
    { id_of (*automation_clip),  "automation_clip"  },
    { id_of (*automation_point), "automation_point" },
    { id_of (*chord_clip),       "chord_clip"       },
    { id_of (*scale),            "scale"            },
    { id_of (*marker),           "marker"           },
    { id_of (*start_marker),     "marker"           },
    { id_of (*end_marker),       "marker"           },
    { id_of (*tempo),            "tempo"            },
    { id_of (*time_signature),   "time_signature"   },
  };
  EXPECT_EQ (report.affected_objects, expected_affected);

  // The whole call is one undo step
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (newest_history_text (*undo_stack_), "Move Objects");

  undo_stack_->undo ();
  expect_moved_by (0.0);
  undo_stack_->redo ();
  expect_moved_by (3840.0);
}

// Moving a tempo event or a time signature event needs no cooperation of
// the engine, as moving a marker does
TEST_F (OperationsTest, ArrangerMoveNeedsNoEngineCooperation)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  using MarkerType = structure::arrangement::Marker::MarkerType;
  auto * marker = add_marker_of_type (MarkerType::Custom);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        tempo_add_operation (), at (1920.0), 140.0,
        dsp::TempoEventWrapper::CurveType::Constant)
      .applied ());
  auto  &manager = arranger_parts_->tempo_object_manager ();
  auto * tempo = manager.TempoObjects::get_children_view ().front ();
  ASSERT_TRUE (
    dispatcher.invoke (tempo_add_time_signature_operation (), at (3840.0), 4, 4)
      .applied ());
  auto * time_signature =
    manager.TimeSignatureObjects::get_children_view ().back ();

  int requests = engine_request_count_;
  ASSERT_TRUE (
    move_objects (dispatcher, { marker }, units::ticks (960.0)).applied ());
  EXPECT_EQ (engine_request_count_, requests);

  requests = engine_request_count_;
  ASSERT_TRUE (
    move_objects (dispatcher, { tempo }, units::ticks (960.0)).applied ());
  EXPECT_EQ (engine_request_count_, requests);

  requests = engine_request_count_;
  // A bar at 4/4 takes the time signature of the second bar to the third
  ASSERT_TRUE (
    move_objects (dispatcher, { time_signature }, units::ticks (3840.0))
      .applied ());
  EXPECT_EQ (engine_request_count_, requests);
}

// A move by zero ticks is applied and pushes no command
TEST_F (OperationsTest, ArrangerMoveOfZeroTicksAppliesWithoutACommand)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  using MarkerType = structure::arrangement::Marker::MarkerType;
  auto * marker = add_marker_of_type (MarkerType::Custom);
  marker->position ()->setTicks (480.0);
  const int count = undo_stack_->count ();

  const auto report = move_objects (dispatcher, { marker }, units::ticks (0.0));

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (report.command_texts.empty ());
  EXPECT_TRUE (report.affected_objects.empty ());
  EXPECT_DOUBLE_EQ (marker->position ()->ticks (), 480.0);
  EXPECT_EQ (undo_stack_->count (), count);
}

// A move that would start an object before the start of the timeline
// is refused as a whole
TEST_F (OperationsTest, ArrangerMoveRefusesAMoveBeforeTheStartOfTheTimeline)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  using MarkerType = structure::arrangement::Marker::MarkerType;
  auto * at_start = add_marker_of_type (MarkerType::Custom);
  auto * later = add_marker_of_type (MarkerType::Custom);
  later->position ()->setTicks (1920.0);
  const int count = undo_stack_->count ();

  const auto report =
    move_objects (dispatcher, { at_start, later }, units::ticks (-480.0));

  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_NE (report.message.find ("start of the timeline"), std::string::npos);
  EXPECT_DOUBLE_EQ (later->position ()->ticks (), 1920.0);
  EXPECT_EQ (undo_stack_->count (), count);
}

// A move that would end an object past the tick bound is refused; a
// move that ends it on the bound is applied
TEST_F (OperationsTest, ArrangerMoveRefusesAMovePastTheTickBound)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              clip = add_clip_with_notes (
    dispatcher, *track_factory_, *track_collection_, { 60 });
  ASSERT_NE (clip, nullptr);
  // The clip ends 960 ticks before the tick bound
  clip->position ()->setTicks (kMaxTicks - clip->timelineLengthTicks () - 960.0);
  const double start = clip->position ()->ticks ();
  const int    count = undo_stack_->count ();

  auto report = move_objects (dispatcher, { clip }, units::ticks (1920.0));
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_NE (report.message.find ("ticks"), std::string::npos);
  EXPECT_DOUBLE_EQ (clip->position ()->ticks (), start);
  EXPECT_EQ (undo_stack_->count (), count);

  report = move_objects (dispatcher, { clip }, units::ticks (960.0));
  ASSERT_TRUE (report.applied ()) << report.message;
}

// A time signature event moves to a bar only
TEST_F (OperationsTest, ArrangerMoveRefusesATimeSignatureThatWouldNotStartOnABar)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  ASSERT_TRUE (
    dispatcher.invoke (tempo_add_time_signature_operation (), at (3840.0), 4, 4)
      .applied ());
  auto * time_signature =
    arranger_parts_->tempo_object_manager ()
      .TimeSignatureObjects::get_children_view ()
      .back ();

  auto report =
    move_objects (dispatcher, { time_signature }, units::ticks (960.0));
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_DOUBLE_EQ (time_signature->position ()->ticks (), 3840.0);

  report = move_objects (dispatcher, { time_signature }, units::ticks (3840.0));
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_DOUBLE_EQ (time_signature->position ()->ticks (), 7680.0);
}

// A list that names an object twice, or holds an object that nothing
// holds, is refused as a whole
TEST_F (OperationsTest, ArrangerMoveRefusesAListItCannotMove)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  using MarkerType = structure::arrangement::Marker::MarkerType;
  auto *     marker = add_marker_of_type (MarkerType::Custom);
  const auto marker_start = marker->position ()->ticks ();
  // A note that is attached to nothing
  const auto orphan_note = utils::create_object<
    structure::arrangement::MidiNote> (registry_, tempo_map_wrapper_);
  // A clip held by a clip slot: no lane, automation track or track
  // holds it
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  auto * slot = add_clip_slot_for (*track);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_midi_operation (), slot, std::nullopt, std::nullopt,
        std::nullopt, std::nullopt)
      .applied ());
  const int count = undo_stack_->count ();

  auto report =
    move_objects (dispatcher, { marker, marker }, units::ticks (960.0));
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  const std::array<structure::arrangement::ArrangerObject *, 2> unowned{
    orphan_note.get (), slot->clip ()
  };
  for (auto * object : unowned)
    {
      report =
        move_objects (dispatcher, { marker, object }, units::ticks (960.0));
      ASSERT_TRUE (report.refused ()) << report.message;
      EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
      EXPECT_NE (report.message.find ("has no owner"), std::string::npos);
    }
  // The marker that could move stays
  EXPECT_DOUBLE_EQ (marker->position ()->ticks (), marker_start);
  EXPECT_EQ (undo_stack_->count (), count);
}

// The objects and the ticks are checked before the call runs
TEST_F (OperationsTest, ArrangerMoveRefusesArgumentsOutsideTheirRanges)
{
  using MarkerType = structure::arrangement::Marker::MarkerType;
  auto *     marker = add_marker_of_type (MarkerType::Custom);
  const auto id = id_of (*marker);
  const auto move = [&] (nlohmann::json args) {
    return dispatch ({ "arranger", "move" }, std::move (args));
  };

  auto report = move (
    {
      { "objects", nlohmann::json::array () },
      { "ticks",   960                      }
  });
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  report = move (
    {
      { "objects", nlohmann::json::array ({ id }) },
      { "ticks",   "fast"                         }
  });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  // A delta past the tick bound on either side
  for (const double delta : { 2e12, -2e12 })
    {
      report = move (
        {
          { "objects", nlohmann::json::array ({ id }) },
          { "ticks",   delta                          }
      });
      ASSERT_TRUE (report.refused ());
      EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
      EXPECT_NE (report.message.find ("ticks"), std::string::npos);
    }

  report = move (
    {
      { "objects", nlohmann::json::array ({ id }) }
  });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::MissingParameter);
}

// ============================================================================
// note.transpose
// ============================================================================

// One call raises the pitch of each note, as one undo step, and names
// each note in its report
TEST_F (OperationsTest, NoteTransposeRaisesThePitchOfEachNote)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              clip = add_clip_with_notes (
    dispatcher, *track_factory_, *track_collection_, { 60, 67 });
  ASSERT_NE (clip, nullptr);
  const std::array<structure::arrangement::MidiNote *, 2> notes{
    clip->MidiNotes::get_children_view ().front (),
    clip->MidiNotes::get_children_view ().back ()
  };
  const int count = undo_stack_->count ();

  const auto report = transpose_notes (dispatcher, { notes[0], notes[1] }, 5);

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (notes[0]->pitch (), 65);
  EXPECT_EQ (notes[1]->pitch (), 72);
  const std::vector<ObjectRef> expected_affected{
    { id_of (*notes[0]), "midi_note" },
    { id_of (*notes[1]), "midi_note" }
  };
  EXPECT_EQ (report.affected_objects, expected_affected);
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (newest_history_text (*undo_stack_), "Move Objects");

  undo_stack_->undo ();
  EXPECT_EQ (notes[0]->pitch (), 60);
  EXPECT_EQ (notes[1]->pitch (), 67);
  undo_stack_->redo ();
  EXPECT_EQ (notes[1]->pitch (), 72);

  // A transpose by zero semitones is applied and pushes no command
  const auto zero = transpose_notes (dispatcher, { notes[0] }, 0);
  ASSERT_TRUE (zero.applied ()) << zero.message;
  EXPECT_TRUE (zero.command_texts.empty ());
  EXPECT_EQ (undo_stack_->count (), count + 1);
}

// A transpose that would take one note below 0 or above 127 is refused
// as a whole
TEST_F (OperationsTest, NoteTransposeRefusesANoteThatWouldLeaveTheRangeOfPitches)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              clip = add_clip_with_notes (
    dispatcher, *track_factory_, *track_collection_, { 60, 125 });
  ASSERT_NE (clip, nullptr);
  const std::array<structure::arrangement::MidiNote *, 2> notes{
    clip->MidiNotes::get_children_view ().front (),
    clip->MidiNotes::get_children_view ().back ()
  };
  const int count = undo_stack_->count ();

  const auto report = transpose_notes (dispatcher, { notes[0], notes[1] }, 5);

  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_EQ (notes[0]->pitch (), 60);
  EXPECT_EQ (notes[1]->pitch (), 125);
  EXPECT_EQ (undo_stack_->count (), count);
}

// The notes and the semitones are checked before the call runs
TEST_F (OperationsTest, NoteTransposeRefusesArgumentsOutsideTheirRanges)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              clip = add_clip_with_notes (
    dispatcher, *track_factory_, *track_collection_, { 60 });
  ASSERT_NE (clip, nullptr);
  auto *     note = clip->MidiNotes::get_children_view ().front ();
  const auto transpose = [&] (nlohmann::json args) {
    return dispatch ({ "note", "transpose" }, std::move (args));
  };

  // The UUID of the clip names no note
  auto report = transpose (
    {
      { "notes",     nlohmann::json::array ({ id_of (*clip) }) },
      { "semitones", 1                                         }
  });
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);

  report = transpose (
    {
      { "notes",     nlohmann::json::array ({ id_of (*note) }) },
      { "semitones", 128                                       }
  });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_NE (report.message.find ("semitones"), std::string::npos);
}

// ============================================================================
// automation.shift_values
// ============================================================================

// One call shifts the value of each point, as one undo step, and
// names each point in its report
TEST_F (OperationsTest, AutomationShiftValuesShiftsTheValueOfEachPoint)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              clip = add_clip_with_points (
    dispatcher, *track_factory_, *track_collection_, { 0.5, 0.25 });
  ASSERT_NE (clip, nullptr);
  const std::array<structure::arrangement::AutomationPoint *, 2> points{
    clip->AutomationPoints::get_children_view ().front (),
    clip->AutomationPoints::get_children_view ().back ()
  };
  const int count = undo_stack_->count ();

  const auto report = shift_values (dispatcher, { points[0], points[1] }, 0.2);

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_FLOAT_EQ (points[0]->value (), 0.7f);
  EXPECT_FLOAT_EQ (points[1]->value (), 0.45f);
  const std::vector<ObjectRef> expected_affected{
    { id_of (*points[0]), "automation_point" },
    { id_of (*points[1]), "automation_point" }
  };
  EXPECT_EQ (report.affected_objects, expected_affected);
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (newest_history_text (*undo_stack_), "Move Objects");

  undo_stack_->undo ();
  EXPECT_FLOAT_EQ (points[0]->value (), 0.5f);
  EXPECT_FLOAT_EQ (points[1]->value (), 0.25f);
  undo_stack_->redo ();
  EXPECT_FLOAT_EQ (points[1]->value (), 0.45f);

  // A shift by zero is applied and pushes no command
  const auto zero = shift_values (dispatcher, { points[0] }, 0.0);
  ASSERT_TRUE (zero.applied ()) << zero.message;
  EXPECT_TRUE (zero.command_texts.empty ());
  EXPECT_EQ (undo_stack_->count (), count + 1);
}

// A shift that would take one point below 0 or above 1 is refused as a whole
TEST_F (
  OperationsTest,
  AutomationShiftValuesRefusesAPointThatWouldLeaveTheRangeOfValues)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              clip = add_clip_with_points (
    dispatcher, *track_factory_, *track_collection_, { 0.5, 0.9 });
  ASSERT_NE (clip, nullptr);
  const std::array<structure::arrangement::AutomationPoint *, 2> points{
    clip->AutomationPoints::get_children_view ().front (),
    clip->AutomationPoints::get_children_view ().back ()
  };
  const int count = undo_stack_->count ();

  const auto report = shift_values (dispatcher, { points[0], points[1] }, 0.2);

  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_FLOAT_EQ (points[0]->value (), 0.5f);
  EXPECT_FLOAT_EQ (points[1]->value (), 0.9f);
  EXPECT_EQ (undo_stack_->count (), count);
}

// The points and the value are checked before the call runs
TEST_F (OperationsTest, AutomationShiftValuesRefusesArgumentsOutsideTheirRanges)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  using MarkerType = structure::arrangement::Marker::MarkerType;
  auto * marker = add_marker_of_type (MarkerType::Custom);
  auto * clip = add_clip_with_points (
    dispatcher, *track_factory_, *track_collection_, { 0.5 });
  ASSERT_NE (clip, nullptr);
  auto *     point = clip->AutomationPoints::get_children_view ().front ();
  const auto shift = [&] (nlohmann::json args) {
    return dispatch ({ "automation", "shift_values" }, std::move (args));
  };

  // The UUID of a marker names no automation point
  auto report = shift (
    {
      { "automation_points", nlohmann::json::array ({ id_of (*marker) }) },
      { "value",             0.1                                         }
  });
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);

  report = shift (
    {
      { "automation_points", nlohmann::json::array ({ id_of (*point) }) },
      { "value",             2.0                                        }
  });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_NE (report.message.find ("value"), std::string::npos);
}

// ============================================================================
// arranger.resize, clip.resize_loop, clip.resize_fade
// ============================================================================

namespace
{

/** Resizes @p objects through arranger.resize and returns the report. */
OperationReport
resize_objects (
  OperationDispatcher                                  &dispatcher,
  std::vector<structure::arrangement::ArrangerObject *> objects,
  ResizeEdge                                            edge,
  units::precise_tick_t                                 ticks)
{
  return dispatcher.invoke (
    arranger_resize_operation (), std::move (objects), edge, ticks);
}

/** Resizes @p clips through clip.resize_loop and returns the report. */
OperationReport
resize_loops (
  OperationDispatcher                        &dispatcher,
  std::vector<structure::arrangement::Clip *> clips,
  ResizeEdge                                  edge,
  units::precise_tick_t                       ticks)
{
  return dispatcher.invoke (
    clip_resize_loop_operation (), std::move (clips), edge, ticks);
}

/**
 * Resizes the fades of @p clips through clip.resize_fade and returns
 * the report.
 */
OperationReport
resize_fades (
  OperationDispatcher                             &dispatcher,
  std::vector<structure::arrangement::AudioClip *> clips,
  ResizeEdge                                       edge,
  units::precise_tick_t                            ticks)
{
  return dispatcher.invoke (
    clip_resize_fade_operation (), std::move (clips), edge, ticks);
}

/**
 * An empty MIDI clip that starts at @p start and lasts @p length
 * ticks on a new MIDI track, or null when the clip was refused.
 */
structure::arrangement::MidiClip *
add_empty_midi_clip (
  OperationDispatcher                &dispatcher,
  structure::tracks::TrackFactory    &factory,
  structure::tracks::TrackCollection &collection,
  double                              start,
  double                              length)
{
  auto *     lane = first_lane (*add_midi_track (factory, collection));
  const auto added =
    dispatcher
      .invoke (
        clip_add_midi_operation (), lane, at (start), units::ticks (length),
        std::nullopt, std::nullopt)
      .applied ();
  if (!added)
    {
      return nullptr;
    }
  return lane->MidiClips::get_children_view ().front ();
}

/**
 * A note of pitch 60 that starts @p start ticks into @p clip and
 * lasts @p length ticks, or null when the note was refused.
 */
structure::arrangement::MidiNote *
add_note (
  OperationDispatcher              &dispatcher,
  structure::arrangement::MidiClip &clip,
  double                            start,
  double                            length)
{
  const auto added =
    dispatcher
      .invoke (
        note_add_operation (), &clip, inside (start), 60, units::ticks (length),
        std::nullopt, std::nullopt)
      .applied ();
  if (!added)
    {
      ADD_FAILURE () << "The note was not added";
      return nullptr;
    }
  return clip.MidiNotes::get_children_view ().back ();
}

/**
 * An audio clip with no audio at the start of a new audio track, or
 * null when the clip was refused.
 */
structure::arrangement::AudioClip *
add_audio_clip (
  OperationDispatcher                &dispatcher,
  structure::tracks::TrackFactory    &factory,
  structure::tracks::TrackCollection &collection)
{
  auto *     lane = first_lane (*add_audio_track (factory, collection));
  const auto added =
    dispatcher
      .invoke (clip_add_audio_operation (), lane, at (0.0), std::nullopt)
      .applied ();
  if (!added)
    {
      return nullptr;
    }
  return lane->AudioClips::get_children_view ().front ();
}

} // namespace

// One call makes each object longer or shorter at either edge, as one
// undo step, and names each object in its report. A positive number of
// ticks makes the object longer at both edges.
TEST_F (OperationsTest, ArrangerResizeMakesEachObjectLongerOrShorterAtEitherEdge)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              clip = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 1920.0, 1920.0);
  ASSERT_NE (clip, nullptr);
  auto * clip_of_note = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 1920.0, 1920.0);
  ASSERT_NE (clip_of_note, nullptr);
  auto * note = add_note (dispatcher, *clip_of_note, 960.0, 960.0);
  ASSERT_NE (note, nullptr);
  const std::vector<structure::arrangement::ArrangerObject *> objects{
    clip, note
  };
  const int count = undo_stack_->count ();

  // The start and the length of the clip and of the note
  struct State
  {
    double clip_start;
    double clip_length;
    double note_start;
    double note_length;
  };
  const auto expect_state = [&] (const State &expected) {
    EXPECT_DOUBLE_EQ (clip->position ()->ticks (), expected.clip_start);
    EXPECT_DOUBLE_EQ (clip->length ()->ticks (), expected.clip_length);
    EXPECT_DOUBLE_EQ (note->position ()->ticks (), expected.note_start);
    EXPECT_DOUBLE_EQ (note->length ()->ticks (), expected.note_length);
  };
  const State original{
    .clip_start = 1920.0,
    .clip_length = 1920.0,
    .note_start = 960.0,
    .note_length = 960.0
  };
  const State longer_at_end{
    .clip_start = 1920.0,
    .clip_length = 2880.0,
    .note_start = 960.0,
    .note_length = 1920.0
  };

  const auto report =
    resize_objects (dispatcher, objects, ResizeEdge::End, units::ticks (960.0));

  ASSERT_TRUE (report.applied ()) << report.message;
  expect_state (longer_at_end);
  const std::vector<ObjectRef> expected_affected{
    { id_of (*clip), "midi_clip" },
    { id_of (*note), "midi_note" }
  };
  EXPECT_EQ (report.affected_objects, expected_affected);
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (newest_history_text (*undo_stack_), "Resize Objects");

  undo_stack_->undo ();
  expect_state (original);
  undo_stack_->redo ();
  expect_state (longer_at_end);
  undo_stack_->undo ();

  // Each of these calls starts from the original state
  const auto resizes_to =
    [&] (ResizeEdge edge, double ticks, const State &expected) {
      const auto resized =
        resize_objects (dispatcher, objects, edge, units::ticks (ticks));
      ASSERT_TRUE (resized.applied ()) << resized.message;
      expect_state (expected);
      undo_stack_->undo ();
      expect_state (original);
    };
  // Longer at the start edge: the start moves back
  resizes_to (
    ResizeEdge::Start, 960.0,
    State{
      .clip_start = 960.0,
      .clip_length = 2880.0,
      .note_start = 0.0,
      .note_length = 1920.0 });
  // Shorter at the end edge
  resizes_to (
    ResizeEdge::End, -480.0,
    State{
      .clip_start = 1920.0,
      .clip_length = 1440.0,
      .note_start = 960.0,
      .note_length = 480.0 });
  // Shorter at the start edge: the start moves on
  resizes_to (
    ResizeEdge::Start, -480.0,
    State{
      .clip_start = 2400.0,
      .clip_length = 1440.0,
      .note_start = 1440.0,
      .note_length = 480.0 });

  // A resize by zero ticks is applied and pushes no command
  const auto zero =
    resize_objects (dispatcher, objects, ResizeEdge::End, units::ticks (0.0));

  ASSERT_TRUE (zero.applied ()) << zero.message;
  EXPECT_TRUE (zero.command_texts.empty ());
  EXPECT_TRUE (zero.affected_objects.empty ());
  EXPECT_EQ (undo_stack_->count (), count + 1);
}

// An object of a kind that has no length is refused
TEST_F (OperationsTest, ArrangerResizeRefusesAnObjectThatHasNoLength)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  using MarkerType = structure::arrangement::Marker::MarkerType;
  auto * marker = add_marker_of_type (MarkerType::Custom);
  marker->position ()->setTicks (480.0);
  const int count = undo_stack_->count ();

  const auto report = resize_objects (
    dispatcher, { marker }, ResizeEdge::End, units::ticks (960.0));

  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (report.message.find ("has no length"), std::string::npos);
  EXPECT_DOUBLE_EQ (marker->position ()->ticks (), 480.0);
  EXPECT_EQ (undo_stack_->count (), count);
}

// A resize that would make an object shorter than 1 tick, start it
// before the start of the timeline or end it past the tick bound is
// refused as a whole. The start of an object inside a clip is where it
// lies on the timeline.
TEST_F (OperationsTest, ArrangerResizeRefusesAResizeOutsideTheTimeline)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              clip = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 1920.0, 1920.0);
  ASSERT_NE (clip, nullptr);
  auto * note = add_note (dispatcher, *clip, 960.0, 960.0);
  ASSERT_NE (note, nullptr);
  const auto refused =
    [&] (const OperationReport &report, std::string_view reason) {
      EXPECT_TRUE (report.refused ()) << report.message;
      EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
      EXPECT_NE (report.message.find (reason), std::string::npos);
    };

  // The clip lasts 1920 ticks: 1 tick is the shortest it can be
  refused (
    resize_objects (
      dispatcher, { clip }, ResizeEdge::End, units::ticks (-1920.0)),
    "shorter than 1 tick");
  ASSERT_TRUE (
    resize_objects (dispatcher, { clip }, ResizeEdge::End, units::ticks (-1919.0))
      .applied ());
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 1.0);
  undo_stack_->undo ();
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 1920.0);

  // The clip starts at 1920 ticks
  refused (
    resize_objects (
      dispatcher, { clip }, ResizeEdge::Start, units::ticks (1921.0)),
    "start of the timeline");
  // The note starts 960 ticks into its clip, at 2880 ticks on the
  // timeline
  refused (
    resize_objects (
      dispatcher, { note }, ResizeEdge::Start, units::ticks (2881.0)),
    "start of the timeline");
  EXPECT_DOUBLE_EQ (note->position ()->ticks (), 960.0);
  // 2880 ticks take the start of the note to the start of the timeline
  ASSERT_TRUE (
    resize_objects (
      dispatcher, { note }, ResizeEdge::Start, units::ticks (2880.0))
      .applied ());
  EXPECT_DOUBLE_EQ (note->position ()->ticks (), -1920.0);
  undo_stack_->undo ();

  // The clip ends 960 ticks before the tick bound
  clip->position ()->setTicks (kMaxTicks - clip->timelineLengthTicks () - 960.0);
  refused (
    resize_objects (dispatcher, { clip }, ResizeEdge::End, units::ticks (1920.0)),
    "ticks");
  // A resize that ends the clip on the tick bound is applied
  ASSERT_TRUE (
    resize_objects (dispatcher, { clip }, ResizeEdge::End, units::ticks (960.0))
      .applied ());
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 2880.0);
}

// A list that names an object twice, or holds an object that nothing
// holds, is refused as a whole
TEST_F (OperationsTest, ArrangerResizeRefusesAListItCannotResize)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              clip = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 0.0, 1920.0);
  ASSERT_NE (clip, nullptr);
  // A note that is attached to nothing
  const auto orphan_note = utils::create_object<
    structure::arrangement::MidiNote> (registry_, tempo_map_wrapper_);
  // A clip held by a clip slot: no lane, automation track or track
  // holds it
  auto * track = add_midi_track (*track_factory_, *track_collection_);
  auto * slot = add_clip_slot_for (*track);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_midi_operation (), slot, std::nullopt, std::nullopt,
        std::nullopt, std::nullopt)
      .applied ());
  const int count = undo_stack_->count ();

  auto report = resize_objects (
    dispatcher, { clip, clip }, ResizeEdge::End, units::ticks (960.0));

  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (
    report.message.find ("objects names an object twice"), std::string::npos);

  const std::array<structure::arrangement::ArrangerObject *, 2> unowned{
    orphan_note.get (), slot->clip ()
  };
  for (auto * object : unowned)
    {
      report = resize_objects (
        dispatcher, { clip, object }, ResizeEdge::End, units::ticks (960.0));
      ASSERT_TRUE (report.refused ()) << report.message;
      EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
      EXPECT_NE (report.message.find ("has no owner"), std::string::npos);
    }
  // The clip that could be resized stays
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 1920.0);
  EXPECT_EQ (undo_stack_->count (), count);
}

// The objects, the edge and the ticks are checked before the call runs
TEST_F (OperationsTest, ArrangerResizeRefusesArgumentsOutsideTheirRanges)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              clip = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 1920.0, 1920.0);
  ASSERT_NE (clip, nullptr);
  const auto id = id_of (*clip);
  const auto resize = [&] (nlohmann::json args) {
    return dispatch ({ "arranger", "resize" }, std::move (args));
  };

  auto report = resize (
    {
      { "objects", nlohmann::json::array () },
      { "edge",    "End"                    },
      { "ticks",   960                      }
  });
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  // An edge that is neither Start nor End
  report = resize (
    {
      { "objects", nlohmann::json::array ({ id }) },
      { "edge",    "Middle"                       },
      { "ticks",   960                            }
  });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (report.message.find ("edge"), std::string::npos);

  report = resize (
    {
      { "objects", nlohmann::json::array ({ id }) },
      { "edge",    "End"                          },
      { "ticks",   "fast"                         }
  });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  // A number of ticks past the tick bound on either side
  for (const double ticks : { 2e12, -2e12 })
    {
      report = resize (
        {
          { "objects", nlohmann::json::array ({ id }) },
          { "edge",    "End"                          },
          { "ticks",   ticks                          }
      });
      ASSERT_TRUE (report.refused ());
      EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
      EXPECT_NE (report.message.find ("ticks"), std::string::npos);
    }

  // No number of ticks
  report = resize (
    {
      { "objects", nlohmann::json::array ({ id }) },
      { "edge",    "End"                          }
  });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::MissingParameter);

  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 1920.0);
}

// clip.resize_loop makes the clip longer while its loop points stay,
// so the clip repeats its loop. arranger.resize takes the loop end
// along with the end of a clip that is not looped.
TEST_F (OperationsTest, ClipResizeLoopKeepsTheLoopPointsOfTheClip)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              looped_clip = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 1920.0, 1920.0);
  ASSERT_NE (looped_clip, nullptr);
  auto * bounds_clip = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 1920.0, 1920.0);
  ASSERT_NE (bounds_clip, nullptr);
  // Each clip is as long as its loop range
  ASSERT_FALSE (looped_clip->looped ());
  ASSERT_FALSE (bounds_clip->looped ());
  const int count = undo_stack_->count ();

  const auto report = resize_loops (
    dispatcher, { looped_clip }, ResizeEdge::End, units::ticks (960.0));

  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_DOUBLE_EQ (looped_clip->position ()->ticks (), 1920.0);
  EXPECT_DOUBLE_EQ (looped_clip->length ()->ticks (), 2880.0);
  EXPECT_DOUBLE_EQ (looped_clip->loopStartPosition ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (looped_clip->loopEndPosition ()->ticks (), 1920.0);
  EXPECT_TRUE (looped_clip->looped ());
  const std::vector<ObjectRef> expected_affected{
    { id_of (*looped_clip), "midi_clip" }
  };
  EXPECT_EQ (report.affected_objects, expected_affected);
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (newest_history_text (*undo_stack_), "Resize Objects");

  undo_stack_->undo ();
  EXPECT_DOUBLE_EQ (looped_clip->length ()->ticks (), 1920.0);
  EXPECT_FALSE (looped_clip->looped ());
  undo_stack_->redo ();
  EXPECT_TRUE (looped_clip->looped ());
  undo_stack_->undo ();

  // Start edge: position and clip start move while loop points stay
  const auto from_start = resize_loops (
    dispatcher, { looped_clip }, ResizeEdge::Start, units::ticks (-480.0));
  ASSERT_TRUE (from_start.applied ()) << from_start.message;
  EXPECT_DOUBLE_EQ (looped_clip->position ()->ticks (), 2400.0);
  EXPECT_DOUBLE_EQ (looped_clip->length ()->ticks (), 1440.0);
  EXPECT_DOUBLE_EQ (looped_clip->clipStartPosition ()->ticks (), 480.0);
  EXPECT_DOUBLE_EQ (looped_clip->loopStartPosition ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (looped_clip->loopEndPosition ()->ticks (), 1920.0);
  undo_stack_->undo ();
  EXPECT_DOUBLE_EQ (looped_clip->position ()->ticks (), 1920.0);
  EXPECT_DOUBLE_EQ (looped_clip->length ()->ticks (), 1920.0);
  EXPECT_DOUBLE_EQ (looped_clip->clipStartPosition ()->ticks (), 0.0);

  // The loop end follows the end of the clip that arranger.resize makes
  // longer
  ASSERT_TRUE (
    resize_objects (
      dispatcher, { bounds_clip }, ResizeEdge::End, units::ticks (960.0))
      .applied ());
  EXPECT_DOUBLE_EQ (bounds_clip->length ()->ticks (), 2880.0);
  EXPECT_DOUBLE_EQ (bounds_clip->loopEndPosition ()->ticks (), 2880.0);
  EXPECT_FALSE (bounds_clip->looped ());

  // A clip that would be shorter than 1 tick is refused
  auto refused = resize_loops (
    dispatcher, { bounds_clip }, ResizeEdge::End, units::ticks (-2880.0));
  ASSERT_TRUE (refused.refused ()) << refused.message;
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_NE (refused.message.find ("shorter than 1 tick"), std::string::npos);
  // A list that names a clip twice is refused
  refused = resize_loops (
    dispatcher, { bounds_clip, bounds_clip }, ResizeEdge::End,
    units::ticks (960.0));
  ASSERT_TRUE (refused.refused ()) << refused.message;
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (
    refused.message.find ("clips names an object twice"), std::string::npos);
  EXPECT_DOUBLE_EQ (bounds_clip->length ()->ticks (), 2880.0);
}

// clip.resize_fade adds the ticks to the fade-in at the start edge and
// to the fade-out at the end edge, as one undo step, and refuses a
// fade that would be shorter than 0 ticks. The bounds of the clip
// stay.
TEST_F (OperationsTest, ClipResizeFadeMakesEachFadeLongerOrShorter)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * clip = add_audio_clip (dispatcher, *track_factory_, *track_collection_);
  ASSERT_NE (clip, nullptr);
  clip->fadeRange ()->fadeInLength ()->setTicks (300.0);
  clip->fadeRange ()->fadeOutLength ()->setTicks (200.0);
  const double clip_length = clip->length ()->ticks ();
  const int    count = undo_stack_->count ();
  const auto   expect_fades = [&] (double fade_in, double fade_out) {
    EXPECT_DOUBLE_EQ (clip->fadeRange ()->fadeInLength ()->ticks (), fade_in);
    EXPECT_DOUBLE_EQ (clip->fadeRange ()->fadeOutLength ()->ticks (), fade_out);
  };

  // Longer at the start edge: the fade-in
  const auto report = resize_fades (
    dispatcher, { clip }, ResizeEdge::Start, units::ticks (100.0));

  ASSERT_TRUE (report.applied ()) << report.message;
  expect_fades (400.0, 200.0);
  const std::vector<ObjectRef> expected_affected{
    { id_of (*clip), "audio_clip" }
  };
  EXPECT_EQ (report.affected_objects, expected_affected);
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (newest_history_text (*undo_stack_), "Resize Objects");

  undo_stack_->undo ();
  expect_fades (300.0, 200.0);
  undo_stack_->redo ();
  expect_fades (400.0, 200.0);
  undo_stack_->undo ();

  // Each of these calls starts from the fades the clip had
  const auto fades_to =
    [&] (ResizeEdge edge, double ticks, double fade_in, double fade_out) {
      const auto resized =
        resize_fades (dispatcher, { clip }, edge, units::ticks (ticks));
      ASSERT_TRUE (resized.applied ()) << resized.message;
      expect_fades (fade_in, fade_out);
      undo_stack_->undo ();
    };
  // Longer at the end edge: the fade-out
  fades_to (ResizeEdge::End, 50.0, 300.0, 250.0);
  // Shorter
  fades_to (ResizeEdge::Start, -100.0, 200.0, 200.0);
  fades_to (ResizeEdge::End, -50.0, 300.0, 150.0);
  // A fade of 0 ticks is the shortest a fade can be
  fades_to (ResizeEdge::Start, -300.0, 0.0, 200.0);

  // A fade that would be shorter than 0 ticks is refused
  auto refused = resize_fades (
    dispatcher, { clip }, ResizeEdge::Start, units::ticks (-300.5));
  ASSERT_TRUE (refused.refused ()) << refused.message;
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_NE (refused.message.find ("fade-in"), std::string::npos);
  refused =
    resize_fades (dispatcher, { clip }, ResizeEdge::End, units::ticks (-200.5));
  ASSERT_TRUE (refused.refused ()) << refused.message;
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_NE (refused.message.find ("fade-out"), std::string::npos);

  // The bounds of the clip stay
  expect_fades (300.0, 200.0);
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), clip_length);
  EXPECT_EQ (undo_stack_->count (), count + 1);
}

// The two clip operations take objects of their kind only: over JSON
// a list that names an object of another kind is refused
TEST_F (OperationsTest, ClipResizeOperationsRefuseAListThatNamesAnotherKind)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              midi_clip = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 0.0, 1920.0);
  ASSERT_NE (midi_clip, nullptr);
  auto * note = add_note (dispatcher, *midi_clip, 0.0, 960.0);
  ASSERT_NE (note, nullptr);
  auto * audio_clip =
    add_audio_clip (dispatcher, *track_factory_, *track_collection_);
  ASSERT_NE (audio_clip, nullptr);
  const int count = undo_stack_->count ();

  // The UUID of the note names no clip
  auto report = dispatch (
    {
      "clip", "resize_loop"
  },
    nlohmann::json{
      { "clips", nlohmann::json::array ({ id_of (*note) }) },
      { "edge", "End" },
      { "ticks", 960 } });
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);
  EXPECT_NE (report.message.find ("no clip with UUID"), std::string::npos);

  // The UUID of the MIDI clip names no audio clip
  report = dispatch (
    {
      "clip", "resize_fade"
  },
    nlohmann::json{
      { "clips", nlohmann::json::array ({ id_of (*midi_clip) }) },
      { "edge", "End" },
      { "ticks", 960 } });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);
  EXPECT_NE (report.message.find ("no audio clip with UUID"), std::string::npos);

  // The audio clip is an audio clip: its fade-in gets longer
  report = dispatch (
    {
      "clip", "resize_fade"
  },
    nlohmann::json{
      { "clips", nlohmann::json::array ({ id_of (*audio_clip) }) },
      { "edge", "Start" },
      { "ticks", 100 } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_DOUBLE_EQ (audio_clip->fadeRange ()->fadeInLength ()->ticks (), 100.0);
  EXPECT_EQ (undo_stack_->count (), count + 1);
}

TEST_F (OperationsTest, ArrangerResizeValidatesClipLengthThroughContentWarp)
{
  tempo_map_wrapper_.setBaseBpm (120.0);
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * clip = add_audio_clip (dispatcher, *track_factory_, *track_collection_);
  ASSERT_NE (clip, nullptr);
  clip->timebaseProvider ()->setOverride (dsp::Timebase::Absolute);

  // Ratio 2 (60 BPM source in 120 BPM project): 800 content = 1600 timeline.
  clip->position ()->setTicks (1920.0);
  clip->length ()->setTicks (800.0);
  clip->contentWarp ()->configure_as_source (units::bpm (60.0));

  auto report = resize_objects (
    dispatcher, { clip }, ResizeEdge::End, units::ticks (-1000.0));
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_NEAR (clip->length ()->ticks (), 300.0, 0.5);
  EXPECT_NEAR (clip->timelineLengthTicks (), 600.0, 0.5);
  undo_stack_->undo ();

  report = resize_loops (
    dispatcher, { clip }, ResizeEdge::Start, units::ticks (-1000.0));
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_DOUBLE_EQ (clip->position ()->ticks (), 2920.0);
  EXPECT_NEAR (clip->length ()->ticks (), 300.0, 0.5);
  undo_stack_->undo ();

  // Ratio 0.5 (240 BPM source in 120 BPM project): 800 content = 400 timeline.
  clip->position ()->setTicks (0.0);
  clip->length ()->setTicks (800.0);
  clip->contentWarp ()->configure_as_source (units::bpm (240.0));

  // End before tick 0: refused.
  report = resize_objects (
    dispatcher, { clip }, ResizeEdge::End, units::ticks (-500.0));
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_NE (report.message.find ("shorter than 1 tick"), std::string::npos);
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 800.0);

  // Remaining content length < 1 tick: refused.
  report = resize_objects (
    dispatcher, { clip }, ResizeEdge::End, units::ticks (-399.6));
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 800.0);

  // Remaining content length >= 1 tick: applied.
  report = resize_objects (
    dispatcher, { clip }, ResizeEdge::End, units::ticks (-399.0));
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_NEAR (clip->length ()->ticks (), 2.0, 0.05);
  undo_stack_->undo ();

  // Start past clip end: refused.
  report = resize_loops (
    dispatcher, { clip }, ResizeEdge::Start, units::ticks (-500.0));
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_DOUBLE_EQ (clip->position ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 800.0);
}

// ============================================================================
// arranger.split, arranger.split_timeline, clip.split_contents
// ============================================================================

namespace
{

/** Splits @p objects at timeline tick @p ticks through arranger.split. */
OperationReport
split_objects (
  OperationDispatcher                                  &dispatcher,
  std::vector<structure::arrangement::ArrangerObject *> objects,
  double                                                ticks)
{
  return dispatcher.invoke (
    arranger_split_operation (), std::move (objects), at (ticks));
}

/** Splits every clip on the timeline at @p ticks through
 * arranger.split_timeline. */
OperationReport
split_timeline (OperationDispatcher &dispatcher, double ticks)
{
  return dispatcher.invoke (arranger_split_timeline_operation (), at (ticks));
}

/** Splits the contents of @p clip at content tick @p ticks through
 * clip.split_contents. */
OperationReport
split_clip_contents (
  OperationDispatcher           &dispatcher,
  SplittableClipParam::ValueType clip,
  double                         ticks)
{
  return dispatcher.invoke (
    clip_split_contents_operation (), clip, inside (ticks));
}

/** Adds a C major chord object to @p clip at content tick @p ticks. */
structure::arrangement::ChordObject *
add_chord (
  OperationDispatcher               &dispatcher,
  structure::arrangement::ChordClip &clip,
  double                             ticks)
{
  const auto added =
    dispatcher
      .invoke (
        chord_add_operation (), &clip, inside (ticks), dsp::MusicalNote::C,
        dsp::ChordType::Major, dsp::ChordAccent::None, std::nullopt, 0)
      .applied ();
  if (!added)
    {
      ADD_FAILURE () << "The chord object was not added";
      return nullptr;
    }
  return clip.ChordObjects::get_children_view ().back ();
}

/** Returns the child in @p children whose position is at @p ticks, or null. */
template <typename ChildT, typename Range>
ChildT *
child_at_ticks (const Range &children, double ticks)
{
  for (auto * child : children)
    {
      if (std::abs (child->position ()->ticks () - ticks) < 1e-6)
        {
          return child;
        }
    }
  return nullptr;
}

} // namespace

TEST_F (OperationsTest, ArrangerSplitSplitsLoopedAndTrackBoundsMidiClips)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              looped = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 2000.0, 4000.0);
  ASSERT_NE (looped, nullptr);
  looped->setTrackBounds (false);
  looped->set_loop_range (
    dsp::ContentTick{ units::ticks (500.0) },
    dsp::ContentTick{ units::ticks (1000.0) },
    dsp::ContentTick{ units::ticks (3000.0) });
  auto * looped_lane = first_lane (*track_collection_->tracks ().back ().get ());
  const int count = undo_stack_->count ();

  // Split [2000, 6000) at 4500: clip_start + offset = 500 + 2500 = 3000,
  // wraps across loop [1000, 3000) to 1000.
  auto report = split_objects (dispatcher, { looped }, 4500.0);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (undo_stack_->count (), count + 1);
  ASSERT_TRUE (report.result.contains ("splits"));
  ASSERT_EQ (report.result["splits"].size (), 1u);
  EXPECT_EQ (report.result["splits"][0]["left"], id_of (*looped));

  EXPECT_DOUBLE_EQ (looped->position ()->ticks (), 2000.0);
  EXPECT_DOUBLE_EQ (looped->length ()->ticks (), 2500.0);
  EXPECT_DOUBLE_EQ (looped->clipStartPosition ()->ticks (), 500.0);
  EXPECT_DOUBLE_EQ (looped->loopStartPosition ()->ticks (), 1000.0);
  EXPECT_DOUBLE_EQ (looped->loopEndPosition ()->ticks (), 3000.0);

  const auto clips_after = looped_lane->MidiClips::get_children_view ();
  ASSERT_EQ (clips_after.size (), 2u);
  auto * right =
    child_at_ticks<structure::arrangement::MidiClip> (clips_after, 4500.0);
  ASSERT_NE (right, nullptr);
  EXPECT_EQ (report.result["splits"][0]["right"], id_of (*right));
  EXPECT_DOUBLE_EQ (right->length ()->ticks (), 1500.0);
  EXPECT_DOUBLE_EQ (right->clipStartPosition ()->ticks (), 1000.0);
  EXPECT_DOUBLE_EQ (right->loopStartPosition ()->ticks (), 1000.0);
  EXPECT_DOUBLE_EQ (right->loopEndPosition ()->ticks (), 3000.0);
  EXPECT_FALSE (right->trackBounds ());
  EXPECT_EQ (report.affected_objects.size (), 2u);

  // Undo restores the original clip and removes the right half; redo reapplies.
  undo_stack_->undo ();
  EXPECT_EQ (looped_lane->MidiClips::get_children_view ().size (), 1u);
  EXPECT_DOUBLE_EQ (looped->length ()->ticks (), 4000.0);
  EXPECT_DOUBLE_EQ (looped->clipStartPosition ()->ticks (), 500.0);
  EXPECT_DOUBLE_EQ (looped->loopStartPosition ()->ticks (), 1000.0);
  EXPECT_DOUBLE_EQ (looped->loopEndPosition ()->ticks (), 3000.0);
  EXPECT_FALSE (looped->trackBounds ());

  undo_stack_->redo ();
  const auto clips_redone = looped_lane->MidiClips::get_children_view ();
  ASSERT_EQ (clips_redone.size (), 2u);
  EXPECT_DOUBLE_EQ (looped->length ()->ticks (), 2500.0);
  auto * right_redone =
    child_at_ticks<structure::arrangement::MidiClip> (clips_redone, 4500.0);
  ASSERT_NE (right_redone, nullptr);
  EXPECT_DOUBLE_EQ (right_redone->length ()->ticks (), 1500.0);
  EXPECT_DOUBLE_EQ (right_redone->clipStartPosition ()->ticks (), 1000.0);

  // Clip with default bounds-tracking enabled.
  auto * tracked = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 0.0, 2000.0);
  ASSERT_NE (tracked, nullptr);
  ASSERT_TRUE (tracked->trackBounds ());
  auto * tracked_lane =
    first_lane (*track_collection_->tracks ().back ().get ());

  report = split_objects (dispatcher, { tracked }, 800.0);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_DOUBLE_EQ (tracked->length ()->ticks (), 800.0);
  EXPECT_DOUBLE_EQ (tracked->clipStartPosition ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (tracked->loopStartPosition ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (tracked->loopEndPosition ()->ticks (), 800.0);
  EXPECT_TRUE (tracked->trackBounds ());

  const auto tracked_clips = tracked_lane->MidiClips::get_children_view ();
  ASSERT_EQ (tracked_clips.size (), 2u);
  auto * tracked_right =
    child_at_ticks<structure::arrangement::MidiClip> (tracked_clips, 800.0);
  ASSERT_NE (tracked_right, nullptr);
  EXPECT_DOUBLE_EQ (tracked_right->length ()->ticks (), 1200.0);
  EXPECT_DOUBLE_EQ (tracked_right->clipStartPosition ()->ticks (), 800.0);
  EXPECT_DOUBLE_EQ (tracked_right->loopStartPosition ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (tracked_right->loopEndPosition ()->ticks (), 2000.0);
  EXPECT_FALSE (tracked_right->trackBounds ());
}

TEST_F (OperationsTest, ArrangerSplitSplitsAudioClipAndAdjustsFades)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * clip = add_audio_clip (dispatcher, *track_factory_, *track_collection_);
  ASSERT_NE (clip, nullptr);
  auto * lane = first_lane (*track_collection_->tracks ().back ().get ());
  // Clip spans [3000, 5000); both fades exceed the 1000-tick halves.
  clip->position ()->setTicks (3000.0);
  clip->length ()->setTicks (2000.0);
  clip->fadeRange ()->fadeInLength ()->setTicks (1500.0);
  clip->fadeRange ()->fadeOutLength ()->setTicks (1800.0);
  const int count = undo_stack_->count ();

  auto report = split_objects (dispatcher, { clip }, 4000.0);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (undo_stack_->count (), count + 1);

  // Left half clamps fade-in to its length and zeroes fade-out at the cut.
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 1000.0);
  EXPECT_DOUBLE_EQ (clip->fadeRange ()->fadeInLength ()->ticks (), 1000.0);
  EXPECT_DOUBLE_EQ (clip->fadeRange ()->fadeOutLength ()->ticks (), 0.0);

  // Right half zeroes fade-in at the cut and clamps fade-out to its length.
  const auto clips = lane->AudioClips::get_children_view ();
  ASSERT_EQ (clips.size (), 2u);
  auto * right =
    child_at_ticks<structure::arrangement::AudioClip> (clips, 4000.0);
  ASSERT_NE (right, nullptr);
  EXPECT_NEAR (right->length ()->ticks (), 1000.0, 1e-6);
  EXPECT_DOUBLE_EQ (right->fadeRange ()->fadeInLength ()->ticks (), 0.0);
  EXPECT_NEAR (right->fadeRange ()->fadeOutLength ()->ticks (), 1000.0, 1e-6);

  // Undo restores the original clip and its fade lengths; redo reapplies them.
  undo_stack_->undo ();
  EXPECT_EQ (lane->AudioClips::get_children_view ().size (), 1u);
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 2000.0);
  EXPECT_DOUBLE_EQ (clip->fadeRange ()->fadeInLength ()->ticks (), 1500.0);
  EXPECT_DOUBLE_EQ (clip->fadeRange ()->fadeOutLength ()->ticks (), 1800.0);

  undo_stack_->redo ();
  EXPECT_EQ (lane->AudioClips::get_children_view ().size (), 2u);
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 1000.0);
  EXPECT_DOUBLE_EQ (clip->fadeRange ()->fadeInLength ()->ticks (), 1000.0);
  EXPECT_DOUBLE_EQ (clip->fadeRange ()->fadeOutLength ()->ticks (), 0.0);

  // Outer fades shorter than each half stay unchanged on their outer edges.
  auto * short_fades =
    add_audio_clip (dispatcher, *track_factory_, *track_collection_);
  ASSERT_NE (short_fades, nullptr);
  auto * short_lane = first_lane (*track_collection_->tracks ().back ().get ());
  short_fades->position ()->setTicks (0.0);
  short_fades->length ()->setTicks (4000.0);
  short_fades->fadeRange ()->fadeInLength ()->setTicks (200.0);
  short_fades->fadeRange ()->fadeOutLength ()->setTicks (400.0);

  report = split_objects (dispatcher, { short_fades }, 2000.0);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_DOUBLE_EQ (short_fades->fadeRange ()->fadeInLength ()->ticks (), 200.0);
  EXPECT_DOUBLE_EQ (short_fades->fadeRange ()->fadeOutLength ()->ticks (), 0.0);
  auto * short_right = child_at_ticks<structure::arrangement::AudioClip> (
    short_lane->AudioClips::get_children_view (), 2000.0);
  ASSERT_NE (short_right, nullptr);
  EXPECT_DOUBLE_EQ (short_right->fadeRange ()->fadeInLength ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (
    short_right->fadeRange ()->fadeOutLength ()->ticks (), 400.0);
}

TEST_F (OperationsTest, ArrangerSplitSplitsMidiNoteAndChordObject)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  // MIDI clip at 2000 with its clip start at 500. The clip plays content
  // 500 at its start, so timeline 3250 plays content 1750.
  auto * midi_clip = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 2000.0, 4000.0);
  ASSERT_NE (midi_clip, nullptr);
  midi_clip->set_loop_range (
    dsp::ContentTick{ units::ticks (500.0) },
    dsp::ContentTick{ units::ticks (0.0) },
    dsp::ContentTick{ units::ticks (4000.0) });
  auto * note = add_note (dispatcher, *midi_clip, 1000.0, 1000.0);
  ASSERT_NE (note, nullptr);
  note->setPitch (64);
  note->setVelocity (100);

  // The note at content [1000, 2000) plays at timeline [2500, 3500); split
  // at 3250.
  auto report = split_objects (dispatcher, { note }, 3250.0);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_DOUBLE_EQ (note->position ()->ticks (), 1000.0);
  EXPECT_DOUBLE_EQ (note->length ()->ticks (), 750.0);
  const auto notes = midi_clip->MidiNotes::get_children_view ();
  ASSERT_EQ (notes.size (), 2u);
  auto * right_note =
    child_at_ticks<structure::arrangement::MidiNote> (notes, 1750.0);
  ASSERT_NE (right_note, nullptr);
  EXPECT_DOUBLE_EQ (right_note->length ()->ticks (), 250.0);
  EXPECT_EQ (right_note->pitch (), 64);
  EXPECT_EQ (right_note->velocity (), 100);

  // Chord clip at 2000 with its clip start at 500: the cut at timeline
  // 3250 lands at content 1750.
  auto * chord_clip =
    add_chord_clip (dispatcher, singleton_tracks_->chordTrack ());
  ASSERT_NE (chord_clip, nullptr);
  chord_clip->position ()->setTicks (2000.0);
  chord_clip->length ()->setTicks (4000.0);
  chord_clip->set_loop_range (
    dsp::ContentTick{ units::ticks (500.0) },
    dsp::ContentTick{ units::ticks (0.0) },
    dsp::ContentTick{ units::ticks (4000.0) });
  auto * chord = add_chord (dispatcher, *chord_clip, 1000.0);
  ASSERT_NE (chord, nullptr);

  report = split_objects (dispatcher, { chord }, 3250.0);
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto chords = chord_clip->ChordObjects::get_children_view ();
  ASSERT_EQ (chords.size (), 2u);
  EXPECT_DOUBLE_EQ (chord->position ()->ticks (), 1000.0);
  auto * right_chord =
    child_at_ticks<structure::arrangement::ChordObject> (chords, 1750.0);
  ASSERT_NE (right_chord, nullptr);
  EXPECT_NE (right_chord->chordDescriptor (), chord->chordDescriptor ());
  EXPECT_EQ (
    right_chord->chordDescriptor ()->hasBass (),
    chord->chordDescriptor ()->hasBass ());
  ASSERT_EQ (report.affected_objects.size (), 1u);
  EXPECT_EQ (report.affected_objects[0].uuid, id_of (*right_chord));
}

// A cut inside a later loop pass of a clip splits a note at the content
// the clip plays there.
TEST_F (OperationsTest, ArrangerSplitSplitsANoteAtTheContentOfALoopPass)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  // The clip at 0 is 8000 ticks long and loops over its content
  // [0, 4000), so its second pass plays that content again at timeline
  // [4000, 8000).
  auto * clip = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 0.0, 8000.0);
  ASSERT_NE (clip, nullptr);
  clip->set_loop_range (
    dsp::ContentTick{ units::ticks (0.0) },
    dsp::ContentTick{ units::ticks (0.0) },
    dsp::ContentTick{ units::ticks (4000.0) });
  auto * note = add_note (dispatcher, *clip, 1000.0, 1000.0);
  ASSERT_NE (note, nullptr);

  // Timeline 5500 lies in the second pass, where the clip plays content
  // 1500.
  const auto report = split_objects (dispatcher, { note }, 5500.0);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_DOUBLE_EQ (note->length ()->ticks (), 500.0);
  const auto notes = clip->MidiNotes::get_children_view ();
  ASSERT_EQ (notes.size (), 2u);
  EXPECT_NE (
    child_at_ticks<structure::arrangement::MidiNote> (notes, 1500.0), nullptr);
}

TEST_F (OperationsTest, ArrangerSplitSplitsWarpedLoopedClip)
{
  // Tempo change mid-clip: 120 BPM until tick 1920 (1s), then 240 BPM.
  tempo_map_wrapper_.setBaseBpm (120.0);
  tempo_map_wrapper_.addTempoEvent (
    1920.0, 240.0, dsp::TempoEventWrapper::CurveType::Constant);

  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              clip = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 0.0, 3840.0);
  ASSERT_NE (clip, nullptr);
  auto * track = track_collection_->tracks ().back ().get ();
  auto * lane = first_lane (*track);
  clip->set_source_bpm (units::bpm (120.0));
  track->timebaseProvider ()->setOverride (dsp::Timebase::Absolute);
  ASSERT_FALSE (clip->timebaseProvider ()->hasOverride ());
  ASSERT_EQ (
    clip->timebaseProvider ()->effectiveTimebase (), dsp::Timebase::Absolute);
  clip->set_loop_range (
    dsp::ContentTick{ units::ticks (0.0) },
    dsp::ContentTick{ units::ticks (0.0) },
    dsp::ContentTick{ units::ticks (1920.0) });

  // Clip spans timeline [0, 5760). Cut at 4800 -> playback tick 3360, which
  // plays content 1440 (wrapped by the loop size 1920); the remaining
  // length is 480 playback ticks.
  const auto report = split_objects (dispatcher, { clip }, 4800.0);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 3360.0);

  const auto clips = lane->MidiClips::get_children_view ();
  ASSERT_EQ (clips.size (), 2u);
  auto * right =
    child_at_ticks<structure::arrangement::MidiClip> (clips, 4800.0);
  ASSERT_NE (right, nullptr);
  EXPECT_DOUBLE_EQ (right->clipStartPosition ()->ticks (), 1440.0);
  EXPECT_DOUBLE_EQ (right->loopStartPosition ()->ticks (), 0.0);
  EXPECT_DOUBLE_EQ (right->loopEndPosition ()->ticks (), 1920.0);
  EXPECT_DOUBLE_EQ (right->length ()->ticks (), 480.0);
  EXPECT_DOUBLE_EQ (
    structure::arrangement::timeline_end_ticks (*right).asDouble (), 5760.0);
  EXPECT_FALSE (right->timebaseProvider ()->hasOverride ());
  EXPECT_EQ (
    right->timebaseProvider ()->effectiveTimebase (), dsp::Timebase::Absolute);

  // AudioClip on a default AudioTrack inherits Timebase::Absolute without a
  // clip override. A 2-second source at 120 BPM (3840 content ticks) placed
  // in the 240 BPM region spans timeline [1920, 9600).
  auto * audio_lane =
    first_lane (*add_audio_track (*track_factory_, *track_collection_));
  auto audio_clip_ref = utils::create_object<structure::arrangement::AudioClip> (
    registry_, tempo_map_wrapper_, registry_);
  audio_lane->AudioClips::add_object (audio_clip_ref);
  auto * audio_clip =
    audio_clip_ref.get_object_as<structure::arrangement::AudioClip> ();
  audio_clip->position ()->setTicks (1920.0);
  test_helpers::attach_ramp_source (
    registry_, tempo_map_wrapper_, *audio_clip, 88200);
  ASSERT_FALSE (audio_clip->timebaseProvider ()->hasOverride ());
  ASSERT_EQ (
    audio_clip->timebaseProvider ()->effectiveTimebase (),
    dsp::Timebase::Absolute);

  const auto audio_report = split_objects (dispatcher, { audio_clip }, 5760.0);
  ASSERT_TRUE (audio_report.applied ()) << audio_report.message;
  EXPECT_NEAR (audio_clip->length ()->ticks (), 1920.0, 1e-6);
  const auto audio_clips = audio_lane->AudioClips::get_children_view ();
  ASSERT_EQ (audio_clips.size (), 2u);
  auto * right_audio =
    child_at_ticks<structure::arrangement::AudioClip> (audio_clips, 5760.0);
  ASSERT_NE (right_audio, nullptr);
  EXPECT_NEAR (right_audio->length ()->ticks (), 1920.0, 1e-6);
  EXPECT_NEAR (
    structure::arrangement::timeline_end_ticks (*right_audio).asDouble (),
    9600.0, 1e-6);
  EXPECT_FALSE (right_audio->timebaseProvider ()->hasOverride ());
  EXPECT_EQ (
    right_audio->timebaseProvider ()->effectiveTimebase (),
    dsp::Timebase::Absolute);
}

TEST_F (OperationsTest, ArrangerSplitRefusesInvalidObjectsAndPositions)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              clip = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 2000.0, 4000.0);
  ASSERT_NE (clip, nullptr);
  auto * note = add_note (dispatcher, *clip, 1000.0, 2000.0);
  ASSERT_NE (note, nullptr);
  auto * marker =
    add_marker_of_type (structure::arrangement::Marker::MarkerType::Custom);
  ASSERT_NE (marker, nullptr);
  auto orphan_note_ref =
    arranger_parts_->arranger_object_factory ()
      .get_builder<structure::arrangement::MidiNote> ()
      .with_start_ticks (units::ticks (0.0))
      .with_end_ticks (units::ticks (4000.0))
      .build_in_registry ();
  auto * orphan_note =
    orphan_note_ref.get_object_as<structure::arrangement::MidiNote> ();
  const int count = undo_stack_->count ();

  // Named twice.
  auto report = split_objects (dispatcher, { clip, clip }, 4000.0);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  // Both a clip and one of its children in the same call.
  report = split_objects (dispatcher, { clip, note }, 4000.0);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  // Unowned object.
  report = split_objects (dispatcher, { orphan_note }, 2000.0);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);

  // Unsplittable kind.
  report = split_objects (dispatcher, { marker }, 1000.0);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  // At boundaries, outside span, and leaving a half shorter than 1 tick.
  for (const double pos : { 1000.0, 2000.0, 2000.5, 5999.5, 6000.0, 7000.0 })
    {
      report = split_objects (dispatcher, { clip }, pos);
      EXPECT_TRUE (report.refused ()) << "pos=" << pos;
      EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
    }

  // JSON validation: empty objects array and negative ticks.
  report = dispatch (
    {
      "arranger", "split"
  },
    nlohmann::json{ { "objects", nlohmann::json::array () }, { "ticks", 4000 } });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  report = dispatch (
    {
      "arranger", "split"
  },
    nlohmann::json{
      { "objects", nlohmann::json::array ({ id_of (*clip) }) },
      { "ticks", -10 } });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  EXPECT_DOUBLE_EQ (clip->length ()->ticks (), 4000.0);
  EXPECT_DOUBLE_EQ (note->length ()->ticks (), 2000.0);
  EXPECT_EQ (clip->MidiNotes::get_children_view ().size (), 1u);
  EXPECT_EQ (undo_stack_->count (), count);
}

TEST_F (OperationsTest, ArrangerSplitTimelineSplitsClipsAcrossAllTracks)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              midi_clip = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 2000.0, 4000.0);
  ASSERT_NE (midi_clip, nullptr);
  auto * midi_lane = first_lane (*track_collection_->tracks ().back ().get ());
  auto * note = add_note (dispatcher, *midi_clip, 0.0, 4000.0);
  ASSERT_NE (note, nullptr);

  auto * audio_clip =
    add_audio_clip (dispatcher, *track_factory_, *track_collection_);
  ASSERT_NE (audio_clip, nullptr);
  auto * audio_track = track_collection_->tracks ().back ().get ();
  auto * audio_lane = first_lane (*audio_track);
  audio_clip->position ()->setTicks (3000.0);
  audio_clip->length ()->setTicks (2000.0);

  auto * automation_track =
    audio_track->automationTracklist ()->automation_track_at (0);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_automation_operation (), audio_track, automation_track,
        at (1000.0), units::ticks (5000.0), std::nullopt)
      .applied ());

  auto * chord_clip =
    add_chord_clip (dispatcher, singleton_tracks_->chordTrack ());
  ASSERT_NE (chord_clip, nullptr);
  chord_clip->position ()->setTicks (0.0);
  chord_clip->length ()->setTicks (6000.0);

  const int count = undo_stack_->count ();

  // No clip spans 9000: applied with empty splits and no undo entry.
  auto report = split_timeline (dispatcher, 9000.0);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (report.result["splits"].empty ());
  EXPECT_EQ (undo_stack_->count (), count);

  // Split timeline at 4500: splits all four clips in one undo step without
  // splitting the note inside the MIDI clip.
  report = split_timeline (dispatcher, 4500.0);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (report.result["splits"].size (), 4u);
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (midi_lane->MidiClips::get_children_view ().size (), 2u);
  EXPECT_EQ (audio_lane->AudioClips::get_children_view ().size (), 2u);
  EXPECT_EQ (
    automation_track->AutomationClips::get_children_view ().size (), 2u);
  EXPECT_EQ (
    singleton_tracks_->chordTrack ()->ChordClips::get_children_view ().size (),
    2u);
  EXPECT_EQ (midi_clip->MidiNotes::get_children_view ().size (), 1u);
  EXPECT_DOUBLE_EQ (note->length ()->ticks (), 4000.0);

  undo_stack_->undo ();
  EXPECT_EQ (midi_lane->MidiClips::get_children_view ().size (), 1u);
  EXPECT_EQ (audio_lane->AudioClips::get_children_view ().size (), 1u);
  EXPECT_EQ (
    automation_track->AutomationClips::get_children_view ().size (), 1u);
  EXPECT_EQ (
    singleton_tracks_->chordTrack ()->ChordClips::get_children_view ().size (),
    1u);
}

TEST_F (OperationsTest, ClipSplitContentsSplitsMidiNotesAndChordObjects)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              midi_clip = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 2000.0, 4000.0);
  ASSERT_NE (midi_clip, nullptr);
  auto * note_a = add_note (dispatcher, *midi_clip, 500.0, 1000.0);
  auto * note_b = add_note (dispatcher, *midi_clip, 1500.0, 1000.0);
  ASSERT_NE (note_a, nullptr);
  ASSERT_NE (note_b, nullptr);
  const int midi_count = undo_stack_->count ();

  // Content tick 1000 splits note A and leaves note B and the clip untouched.
  auto report = split_clip_contents (dispatcher, midi_clip, 1000.0);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (report.result["splits"].size (), 1u);
  EXPECT_EQ (undo_stack_->count (), midi_count + 1);
  EXPECT_DOUBLE_EQ (midi_clip->length ()->ticks (), 4000.0);
  EXPECT_DOUBLE_EQ (note_a->length ()->ticks (), 500.0);
  EXPECT_DOUBLE_EQ (note_b->length ()->ticks (), 1000.0);
  const auto notes = midi_clip->MidiNotes::get_children_view ();
  ASSERT_EQ (notes.size (), 3u);
  auto * right_note =
    child_at_ticks<structure::arrangement::MidiNote> (notes, 1000.0);
  ASSERT_NE (right_note, nullptr);
  EXPECT_DOUBLE_EQ (right_note->length ()->ticks (), 500.0);

  // Chord clip with chord A at 500 and chord B at 2500 inside length 4000.
  auto * chord_clip =
    add_chord_clip (dispatcher, singleton_tracks_->chordTrack ());
  ASSERT_NE (chord_clip, nullptr);
  chord_clip->position ()->setTicks (2000.0);
  chord_clip->length ()->setTicks (4000.0);
  ASSERT_NE (add_chord (dispatcher, *chord_clip, 500.0), nullptr);
  ASSERT_NE (add_chord (dispatcher, *chord_clip, 2500.0), nullptr);
  const int chord_count = undo_stack_->count ();

  // Boundaries push nothing and return empty splits.
  for (const double pos : { 0.0, 100.0, 500.0, 2500.0, 4000.0 })
    {
      report = split_clip_contents (dispatcher, chord_clip, pos);
      ASSERT_TRUE (report.applied ()) << "pos=" << pos << ": " << report.message;
      EXPECT_TRUE (report.result["splits"].empty ()) << "pos=" << pos;
    }
  EXPECT_EQ (undo_stack_->count (), chord_count);

  // Inside chord A's span [500, 2500) and chord B's span [2500, 4000).
  report = split_clip_contents (dispatcher, chord_clip, 1000.0);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (report.result["splits"].size (), 1u);
  report = split_clip_contents (dispatcher, chord_clip, 3000.0);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (report.result["splits"].size (), 1u);
  const auto chords = chord_clip->ChordObjects::get_children_view ();
  ASSERT_EQ (chords.size (), 4u);
  EXPECT_NE (
    child_at_ticks<structure::arrangement::ChordObject> (chords, 1000.0),
    nullptr);
  EXPECT_NE (
    child_at_ticks<structure::arrangement::ChordObject> (chords, 3000.0),
    nullptr);

  // Over JSON, an audio clip is rejected by the clip parameter schema.
  auto * audio_clip =
    add_audio_clip (dispatcher, *track_factory_, *track_collection_);
  ASSERT_NE (audio_clip, nullptr);
  report = dispatch (
    {
      "clip", "split_contents"
  },
    nlohmann::json{ { "clip", id_of (*audio_clip) }, { "ticks", 500 } });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);
  EXPECT_NE (
    report.message.find ("no midi clip or chord clip with UUID"),
    std::string::npos);
}

// The loop range of a clip can end beyond its length. clip.split_contents
// splits a chord at a content position past the length that lies inside
// the loop range.
TEST_F (OperationsTest, ClipSplitContentsSplitsAChordPastTheClipLength)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              chord_clip =
    add_chord_clip (dispatcher, singleton_tracks_->chordTrack ());
  ASSERT_NE (chord_clip, nullptr);
  chord_clip->position ()->setTicks (0.0);
  chord_clip->length ()->setTicks (4000.0);
  // The clip starts at content 500 and its first pass runs to content
  // 5000, so the clip plays content [500, 4500) within its length.
  chord_clip->set_loop_range (
    dsp::ContentTick{ units::ticks (500.0) },
    dsp::ContentTick{ units::ticks (500.0) },
    dsp::ContentTick{ units::ticks (5000.0) });
  auto * chord = add_chord (dispatcher, *chord_clip, 4200.0);
  ASSERT_NE (chord, nullptr);

  const auto report = split_clip_contents (dispatcher, chord_clip, 4400.0);
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto chords = chord_clip->ChordObjects::get_children_view ();
  ASSERT_EQ (chords.size (), 2u);
  EXPECT_NE (
    child_at_ticks<structure::arrangement::ChordObject> (chords, 4400.0),
    nullptr);
}

// ============================================================================
// arranger.duplicate
// ============================================================================

namespace
{

/** Duplicates @p objects through arranger.duplicate with optional @p ticks. */
OperationReport
duplicate_objects (
  OperationDispatcher                                  &dispatcher,
  std::vector<structure::arrangement::ArrangerObject *> objects,
  std::optional<double>                                 ticks = std::nullopt)
{
  const auto delta =
    ticks.has_value ()
      ? std::optional<units::precise_tick_t>{ units::ticks (*ticks) }
      : std::optional<units::precise_tick_t>{};
  return dispatcher.invoke (
    arranger_duplicate_operation (), std::move (objects), delta);
}

} // namespace

TEST_F (OperationsTest, ArrangerDuplicateAutoShiftsBySpanAndOneBarFallback)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);

  // Two MIDI notes spanning content [500, 2500): automatic shift is 2000 ticks.
  auto * midi_clip = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 0.0, 6000.0);
  ASSERT_NE (midi_clip, nullptr);
  auto * note_a = add_note (dispatcher, *midi_clip, 500.0, 500.0);
  auto * note_b = add_note (dispatcher, *midi_clip, 2000.0, 500.0);
  ASSERT_NE (note_a, nullptr);
  ASSERT_NE (note_b, nullptr);
  note_a->setPitch (62);
  note_a->setVelocity (95);
  const int count = undo_stack_->count ();

  auto report = duplicate_objects (dispatcher, { note_a, note_b });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (undo_stack_->count (), count + 1);
  ASSERT_TRUE (report.result.contains ("duplicates"));
  ASSERT_EQ (report.result["duplicates"].size (), 2u);
  EXPECT_EQ (report.affected_objects.size (), 2u);

  const auto notes = midi_clip->MidiNotes::get_children_view ();
  ASSERT_EQ (notes.size (), 4u);
  auto * dup_a =
    child_at_ticks<structure::arrangement::MidiNote> (notes, 2500.0);
  auto * dup_b =
    child_at_ticks<structure::arrangement::MidiNote> (notes, 4000.0);
  ASSERT_NE (dup_a, nullptr);
  ASSERT_NE (dup_b, nullptr);
  EXPECT_EQ (report.result["duplicates"][0], id_of (*dup_a));
  EXPECT_EQ (report.result["duplicates"][1], id_of (*dup_b));
  EXPECT_EQ (dup_a->pitch (), 62);
  EXPECT_EQ (dup_a->velocity (), 95);
  EXPECT_DOUBLE_EQ (dup_a->length ()->ticks (), 500.0);
  EXPECT_DOUBLE_EQ (dup_b->length ()->ticks (), 500.0);

  // Undo removes both duplicates in one step; redo puts them back.
  undo_stack_->undo ();
  EXPECT_EQ (midi_clip->MidiNotes::get_children_view ().size (), 2u);
  undo_stack_->redo ();
  EXPECT_EQ (midi_clip->MidiNotes::get_children_view ().size (), 4u);

  // Audio clip on a default AudioTrack clones its source and inherits
  // Timebase::Absolute after attachment.
  auto * audio_lane =
    first_lane (*add_audio_track (*track_factory_, *track_collection_));
  auto audio_clip_ref = utils::create_object<structure::arrangement::AudioClip> (
    registry_, tempo_map_wrapper_, registry_);
  audio_lane->AudioClips::add_object (audio_clip_ref);
  auto * audio_clip =
    audio_clip_ref.get_object_as<structure::arrangement::AudioClip> ();
  audio_clip->position ()->setTicks (0.0);
  test_helpers::attach_ramp_source (
    registry_, tempo_map_wrapper_, *audio_clip, 44100);
  const auto audio_span =
    structure::arrangement::timeline_end_ticks (*audio_clip).asDouble ();
  report = duplicate_objects (dispatcher, { audio_clip });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto audio_clips = audio_lane->AudioClips::get_children_view ();
  ASSERT_EQ (audio_clips.size (), 2u);
  auto * dup_audio =
    child_at_ticks<structure::arrangement::AudioClip> (audio_clips, audio_span);
  ASSERT_NE (dup_audio, nullptr);
  EXPECT_NEAR (
    dup_audio->length ()->ticks (), audio_clip->length ()->ticks (), 1e-6);
  EXPECT_EQ (
    dup_audio->timebaseProvider ()->effectiveTimebase (),
    dsp::Timebase::Absolute);
  const auto orig_sources =
    audio_clip->structure::arrangement::ArrangerObjectOwner<
      structure::arrangement::AudioSourceObject>::get_children_view ();
  const auto dup_sources = dup_audio->structure::arrangement::ArrangerObjectOwner<
    structure::arrangement::AudioSourceObject>::get_children_view ();
  ASSERT_EQ (orig_sources.size (), 1u);
  ASSERT_EQ (dup_sources.size (), 1u);
  EXPECT_NE (
    dup_sources.front ()->get_uuid (), orig_sources.front ()->get_uuid ());
  undo_stack_->undo ();
  EXPECT_EQ (audio_lane->AudioClips::get_children_view ().size (), 1u);
  undo_stack_->redo ();
  EXPECT_EQ (audio_lane->AudioClips::get_children_view ().size (), 2u);

  // Zero-span timeline selection (single marker in 4/4) shifts by 1 bar (3840).
  auto * marker =
    add_marker_of_type (structure::arrangement::Marker::MarkerType::Custom);
  ASSERT_NE (marker, nullptr);
  marker->position ()->setTicks (1000.0);
  report = duplicate_objects (dispatcher, { marker });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto markers =
    singleton_tracks_->markerTrack ()->Markers::get_children_view ();
  EXPECT_NE (
    child_at_ticks<structure::arrangement::Marker> (markers, 4840.0), nullptr);

  // Zero-span editor selection uses the bar length at its clip's timeline
  // position (3/4 at bar 2 = 2880 ticks).
  tempo_map_wrapper_.addTimeSignatureEvent (3840, 3, 4);
  auto * auto_track =
    track_collection_->tracks ()
      .back ()
      .get ()
      ->automationTracklist ()
      ->automation_track_at (0);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        clip_add_automation_operation (),
        track_collection_->tracks ().back ().get (), auto_track, at (3840.0),
        units::ticks (4000.0), std::nullopt)
      .applied ());
  auto * auto_clip = auto_track->AutomationClips::get_children_view ().front ();
  ASSERT_TRUE (
    dispatcher
      .invoke (automation_add_point_operation (), auto_clip, inside (500.0), 0.5)
      .applied ());
  auto * point = auto_clip->AutomationPoints::get_children_view ().front ();
  report = duplicate_objects (dispatcher, { point });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto points = auto_clip->AutomationPoints::get_children_view ();
  ASSERT_EQ (points.size (), 2u);
  EXPECT_NE (
    child_at_ticks<structure::arrangement::AutomationPoint> (points, 3380.0),
    nullptr);
}

TEST_F (
  OperationsTest,
  ArrangerDuplicateExplicitTicksSupportsZeroMixedSpacesAndNegative)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              midi_clip = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 1000.0, 4000.0);
  ASSERT_NE (midi_clip, nullptr);
  auto * note = add_note (dispatcher, *midi_clip, 1000.0, 500.0);
  ASSERT_NE (note, nullptr);
  auto * marker =
    add_marker_of_type (structure::arrangement::Marker::MarkerType::Custom);
  ASSERT_NE (marker, nullptr);
  marker->position ()->setTicks (2000.0);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        tempo_add_operation (), at (1920.0), 140.0,
        dsp::TempoEventWrapper::CurveType::Constant)
      .applied ());
  auto * tempo =
    arranger_parts_->tempo_object_manager ()
      .structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::TempoObject>::get_children_view ()
      .back ();

  // Explicit ticks = 0 clones mixed timeline and editor objects in place
  // and needs no cooperation of the engine, also for a tempo object.
  const int requests_before = engine_request_count_;
  auto report = duplicate_objects (dispatcher, { marker, note, tempo }, 0.0);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (engine_request_count_, requests_before);
  ASSERT_EQ (report.result["duplicates"].size (), 3u);
  EXPECT_EQ (midi_clip->MidiNotes::get_children_view ().size (), 2u);
  EXPECT_EQ (
    arranger_parts_->tempo_object_manager ()
      .structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::TempoObject>::get_children_view ()
      .size (),
    2u);

  // Explicit negative ticks shifts each duplicate back in its own space.
  report = duplicate_objects (dispatcher, { marker, note }, -400.0);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_NE (
    child_at_ticks<structure::arrangement::Marker> (
      singleton_tracks_->markerTrack ()->Markers::get_children_view (), 1600.0),
    nullptr);
  EXPECT_NE (
    child_at_ticks<structure::arrangement::MidiNote> (
      midi_clip->MidiNotes::get_children_view (), 600.0),
    nullptr);

  // A note starting before clip tick 0 (while at or after timeline tick 0)
  // can be cloned in place and duplicated back within timeline bounds.
  auto * pre_start_note = add_note (dispatcher, *midi_clip, 0.0, 400.0);
  ASSERT_NE (pre_start_note, nullptr);
  pre_start_note->position ()->setTicks (-200.0);
  report = duplicate_objects (dispatcher, { pre_start_note }, 0.0);
  ASSERT_TRUE (report.applied ()) << report.message;
  report = duplicate_objects (dispatcher, { pre_start_note }, -100.0);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_NE (
    child_at_ticks<structure::arrangement::MidiNote> (
      midi_clip->MidiNotes::get_children_view (), -300.0),
    nullptr);

  // JSON dispatch with explicit positive ticks and without ticks.
  report = dispatch (
    {
      "arranger", "duplicate"
  },
    nlohmann::json{
      { "objects", nlohmann::json::array ({ id_of (*note) }) },
      { "ticks", 960 } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_NE (
    child_at_ticks<structure::arrangement::MidiNote> (
      midi_clip->MidiNotes::get_children_view (), 1960.0),
    nullptr);

  report = dispatch (
    {
      "arranger", "duplicate"
  },
    nlohmann::json{ { "objects", nlohmann::json::array ({ id_of (*note) }) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_NE (
    child_at_ticks<structure::arrangement::MidiNote> (
      midi_clip->MidiNotes::get_children_view (), 1500.0),
    nullptr);
}

TEST_F (OperationsTest, ArrangerDuplicateRefusesInvalidObjectsAndDestinations)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              clip = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 2000.0, 4000.0);
  ASSERT_NE (clip, nullptr);
  auto * lane = first_lane (*track_collection_->tracks ().back ().get ());
  auto * note = add_note (dispatcher, *clip, 500.0, 1000.0);
  ASSERT_NE (note, nullptr);
  auto * other_clip = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 7000.0, 4000.0);
  ASSERT_NE (other_clip, nullptr);
  auto * other_note = add_note (dispatcher, *other_clip, 500.0, 1000.0);
  ASSERT_NE (other_note, nullptr);
  auto * audio_clip =
    add_audio_clip (dispatcher, *track_factory_, *track_collection_);
  ASSERT_NE (audio_clip, nullptr);
  auto * audio_source =
    audio_clip
      ->structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::AudioSourceObject>::get_children_view ()
      .front ();
  auto * start_marker =
    add_marker_of_type (structure::arrangement::Marker::MarkerType::Start);
  ASSERT_NE (start_marker, nullptr);
  auto * custom_marker =
    add_marker_of_type (structure::arrangement::Marker::MarkerType::Custom);
  ASSERT_NE (custom_marker, nullptr);
  custom_marker->position ()->setTicks (100.0);
  ASSERT_TRUE (
    dispatcher.invoke (tempo_add_time_signature_operation (), at (0.0), 4, 4)
      .applied ());
  auto * time_sig =
    arranger_parts_->tempo_object_manager ()
      .structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::TimeSignatureObject>::get_children_view ()
      .back ();
  auto orphan_scale_ref = utils::create_object<
    structure::arrangement::ScaleObject> (registry_, tempo_map_wrapper_);
  auto * orphan_scale =
    orphan_scale_ref.get_object_as<structure::arrangement::ScaleObject> ();
  const auto scales_before =
    registry_.count_matching<structure::arrangement::ScaleObject> ();
  const int count = undo_stack_->count ();

  // Named twice.
  auto report = duplicate_objects (dispatcher, { clip, clip }, 0.0);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  // Both a clip and one of its children.
  report = duplicate_objects (dispatcher, { clip, note }, 0.0);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  // Mixed timeline and clip-content objects when ticks is absent.
  report = duplicate_objects (dispatcher, { custom_marker, note });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  // Clip-content objects from different clips when ticks is absent.
  report = duplicate_objects (dispatcher, { note, other_note });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  // Uncopyable song start marker.
  report = duplicate_objects (dispatcher, { start_marker }, 0.0);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);

  // Internal audio source object cannot be duplicated or removed directly.
  report = duplicate_objects (dispatcher, { audio_source }, 0.0);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  report = remove_objects (dispatcher, { audio_source });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);

  // Unowned object leaves no orphan clone in the registry.
  report = duplicate_objects (dispatcher, { orphan_scale }, 0.0);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
  EXPECT_EQ (
    registry_.count_matching<structure::arrangement::ScaleObject> (),
    scales_before);

  // Resulting position before timeline tick 0 (clip and clip child).
  report = duplicate_objects (dispatcher, { clip }, -3000.0);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  report = duplicate_objects (dispatcher, { note }, -3000.0);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  // Timeline end exceeding kMaxTicks (clip and clip child).
  report = duplicate_objects (dispatcher, { clip }, kMaxTicks);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  report = duplicate_objects (dispatcher, { note }, kMaxTicks - 2000.0);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  // Off-bar time signature (auto span 100 and explicit ticks 100).
  report = duplicate_objects (dispatcher, { time_sig, custom_marker });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  report = duplicate_objects (dispatcher, { time_sig }, 100.0);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  // Empty objects array over JSON.
  report = dispatch (
    {
      "arranger", "duplicate"
  },
    nlohmann::json{ { "objects", nlohmann::json::array () } });
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  EXPECT_EQ (lane->MidiClips::get_children_view ().size (), 1u);
  EXPECT_EQ (clip->MidiNotes::get_children_view ().size (), 1u);
  EXPECT_EQ (undo_stack_->count (), count);

  // Bar-aligned time signature duplication succeeds.
  report = duplicate_objects (dispatcher, { time_sig }, 3840.0);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_NE (
    child_at_ticks<structure::arrangement::TimeSignatureObject> (
      arranger_parts_->tempo_object_manager ()
        .structure::arrangement::ArrangerObjectOwner<
          structure::arrangement::TimeSignatureObject>::get_children_view (),
      3840.0),
    nullptr);
}

// A duplicate and a removal that include a tempo event apply while the
// engine refuses every request: they need none
TEST_F (
  OperationsTest,
  ArrangerDuplicateAndRemoveOfATempoEventNeedNoEngineCooperation)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              marker =
    add_marker_of_type (structure::arrangement::Marker::MarkerType::Custom);
  ASSERT_NE (marker, nullptr);
  marker->position ()->setTicks (1000.0);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        tempo_add_operation (), at (1920.0), 140.0,
        dsp::TempoEventWrapper::CurveType::Constant)
      .applied ());
  auto * tempo =
    arranger_parts_->tempo_object_manager ()
      .structure::arrangement::ArrangerObjectOwner<
        structure::arrangement::TempoObject>::get_children_view ()
      .back ();
  const auto markers_before =
    singleton_tracks_->markerTrack ()->Markers::get_children_view ().size ();
  const int count = undo_stack_->count ();

  // Drop every engine request starting at the next one.
  const int requests_before_drop = engine_request_count_;
  drop_push_requests_from_ = engine_request_count_ + 1;

  // A tempo object among the objects does not make the operations
  // depend on the engine
  auto report = duplicate_objects (dispatcher, { marker, tempo }, 0.0);
  EXPECT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (
    singleton_tracks_->markerTrack ()->Markers::get_children_view ().size (),
    markers_before + 1);

  report = remove_objects (dispatcher, { marker, tempo });
  EXPECT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (undo_stack_->count (), count + 2);
  EXPECT_EQ (
    singleton_tracks_->markerTrack ()->Markers::get_children_view ().size (),
    markers_before);
  EXPECT_EQ (engine_request_count_, requests_before_drop);
}

TEST_F (
  OperationsTest,
  ArrangerDuplicateAndMoveValidateClipChildBoundsThroughContentWarp)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);

  // Source BPM 120 under 60 BPM project tempo: 2 content ticks = 1 timeline
  // tick. Clip at 1920 ticks (2 s) puts timeline tick 0 at content tick -3840.
  tempo_map_wrapper_.setBaseBpm (60.0);
  auto * fast_clip = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 1920.0, 4000.0);
  ASSERT_NE (fast_clip, nullptr);
  fast_clip->set_source_bpm (units::bpm (120.0));
  fast_clip->timebaseProvider ()->setOverride (dsp::Timebase::Absolute);
  auto * fast_note = add_note (dispatcher, *fast_clip, 1000.0, 960.0);
  ASSERT_NE (fast_note, nullptr);

  // -3000 content ticks lands at content -2000 (timeline tick 920 >= 0).
  auto report = duplicate_objects (dispatcher, { fast_note }, -3000.0);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_NE (
    child_at_ticks<structure::arrangement::MidiNote> (
      fast_clip->MidiNotes::get_children_view (), -2000.0),
    nullptr);

  // -5000 content ticks lands at content -4000 (before timeline tick 0).
  report = duplicate_objects (dispatcher, { fast_note }, -5000.0);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  // Shifting by kMaxTicks - 2000 content ticks lands near kMaxTicks / 2 on the
  // timeline, well within the tick bound.
  report = duplicate_objects (dispatcher, { fast_note }, kMaxTicks - 2000.0);
  ASSERT_TRUE (report.applied ()) << report.message;

  // Source BPM 60 under 120 BPM project tempo: 1 content tick = 2 timeline
  // ticks. Clip at 1920 ticks (1 s) puts timeline tick 0 at content tick -960.
  tempo_map_wrapper_.setBaseBpm (120.0);
  auto * slow_clip = add_empty_midi_clip (
    dispatcher, *track_factory_, *track_collection_, 1920.0, 4000.0);
  ASSERT_NE (slow_clip, nullptr);
  slow_clip->set_source_bpm (units::bpm (60.0));
  slow_clip->timebaseProvider ()->setOverride (dsp::Timebase::Absolute);
  auto * slow_note = add_note (dispatcher, *slow_clip, 1000.0, 960.0);
  ASSERT_NE (slow_note, nullptr);

  // -2500 content ticks lands at content -1500 (timeline -1080 < 0).
  report = duplicate_objects (dispatcher, { slow_note }, -2500.0);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  report = move_objects (dispatcher, { slow_note }, units::ticks (-2500.0));
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  // 0.6 * kMaxTicks content ticks exceeds kMaxTicks on the timeline.
  report = duplicate_objects (dispatcher, { slow_note }, kMaxTicks * 0.6);
  EXPECT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
}

// ============================================================================
// plugin.list
// ============================================================================

namespace
{

/** A plugin as the plugin.list tests describe it: its format, where it is
 * installed and the identifier the format gives it. */
struct PluginEntry
{
  plugins::Protocol::ProtocolType protocol;
  std::string                     path_or_id;
  std::string                     unique_id;
};

/** A plugin bundled with Zrythm, of the key @p key. */
PluginEntry
bundled_plugin (std::string key)
{
  return PluginEntry{
    .protocol = plugins::Protocol::ProtocolType::Internal,
    .path_or_id = key,
    .unique_id = std::move (key)
  };
}

/**
 * Adds a descriptor of @p name for @p entry to the plugin catalog of the
 * fixture, and returns it. The catalog owns the descriptor.
 */
plugins::PluginDescriptor *
add_plugin_descriptor (
  plugins::discovery::PluginCatalog &catalog,
  const PluginEntry                 &entry,
  std::string                        name,
  int                                num_midi_outs = 0,
  int                                num_cv_outs = 0)
{
  auto descriptor = std::make_unique<plugins::PluginDescriptor> ();
  descriptor->name_ = utils::Utf8String::from_utf8_encoded_string (name);
  descriptor->protocol_ = entry.protocol;
  descriptor->path_or_id_ =
    utils::Utf8String::from_utf8_encoded_string (entry.path_or_id).to_path ();
  descriptor->unique_id_ =
    utils::Utf8String::from_utf8_encoded_string (entry.unique_id);
  descriptor->num_audio_ins_ = 2;
  descriptor->num_audio_outs_ = 2;
  descriptor->num_midi_outs_ = num_midi_outs;
  descriptor->num_cv_outs_ = num_cv_outs;
  auto * added = descriptor.get ();
  catalog.add_descriptor (std::move (descriptor));
  return added;
}

/** The names of the plugins of one page, in order. */
std::vector<std::string>
plugin_names_of (const nlohmann::json &page)
{
  return page.at ("items")
         | std::views::transform ([] (const nlohmann::json &plugin) {
             return plugin.at ("name").get<std::string> ();
           })
         | std::ranges::to<std::vector> ();
}

/** The expected names of a page, for a comparison with
 * plugin_names_of(). */
inline std::vector<std::string>
plugin_names (std::initializer_list<std::string> names)
{
  return names;
}

} // namespace

// An empty catalog gives an empty page, no next cursor and no change
TEST_F (OperationsTest, PluginListOfAnEmptyCatalogIsEmpty)
{
  const auto report = dispatch ({ "plugin", "list" });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (report.result.at ("items").empty ());
  EXPECT_TRUE (report.result.at ("next_cursor").is_null ());
  EXPECT_EQ (report.result.at ("total_count"), 0);
  EXPECT_FALSE (report.result.at ("revision_changed").get<bool> ());
}

// Each plugin is one entry in catalog order, with its identity, its
// install location and the fields that tell what it is
TEST_F (OperationsTest, PluginListDescribesEachPluginWithItsIdentityAndLocation)
{
  add_plugin_descriptor (
    *plugin_catalog_, bundled_plugin ("zrythm.faust.compressor"), "Compressor");
  add_plugin_descriptor (
    *plugin_catalog_,
    PluginEntry{
      .protocol = plugins::Protocol::ProtocolType::VST3,
      .path_or_id = "/lib/Synth.vst3",
      .unique_id = "4F3A2B1C9D8E7F605142434445464748" },
    "Synth");

  const auto report = dispatch ({ "plugin", "list" });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &items = report.result.at ("items");
  ASSERT_EQ (items.size (), 2u);
  EXPECT_EQ (items.at (0).at ("name"), "Compressor");
  EXPECT_EQ (items.at (0).at ("protocol"), "Internal");
  EXPECT_EQ (items.at (0).at ("path_or_id"), "zrythm.faust.compressor");
  EXPECT_EQ (items.at (0).at ("unique_id"), "zrythm.faust.compressor");
  EXPECT_EQ (items.at (1).at ("name"), "Synth");
  EXPECT_EQ (items.at (1).at ("protocol"), "VST3");
  EXPECT_EQ (items.at (1).at ("path_or_id"), "/lib/Synth.vst3");
  EXPECT_EQ (items.at (1).at ("unique_id"), "4F3A2B1C9D8E7F605142434445464748");
  EXPECT_EQ (report.result.at ("total_count"), 2);
}

// A plugin without an install location has no path_or_id in its
// entry, and the fields each entry carries are accepted by plugin.add
TEST_F (OperationsTest, PluginListLeavesOutTheLocationOfAPluginThatHasNone)
{
  use_plugin_factory ();
  add_plugin_descriptor (*plugin_catalog_, bundled_plugin ("test.here"), "Here");
  add_plugin_descriptor (
    *plugin_catalog_,
    PluginEntry{
      .protocol = plugins::Protocol::ProtocolType::Internal,
      .path_or_id = "",
      .unique_id = "test.nowhere" },
    "Nowhere");

  const auto listed = dispatch ({ "plugin", "list" });
  ASSERT_TRUE (listed.applied ()) << listed.message;
  const auto &items = listed.result.at ("items");
  ASSERT_EQ (items.size (), 2u);
  EXPECT_EQ (items.at (0).at ("path_or_id"), "test.here");
  EXPECT_FALSE (items.at (1).contains ("path_or_id"));

  for (const auto &item : items)
    {
      auto descriptor = nlohmann::json::object ();
      for (const auto * field : { "protocol", "unique_id", "path_or_id" })
        {
          if (item.contains (field))
            {
              descriptor[field] = item.at (field);
            }
        }
      const auto added = dispatch (
        {
          "plugin", "add"
      },
        { { "descriptor", std::move (descriptor) } });
      EXPECT_TRUE (added.applied ()) << added.message;
    }
}

// The identifier of each format is given as the format spells it: an
// LV2 URI and a CLAP id
TEST_F (OperationsTest, PluginListGivesTheIdentifierOfEachFormatVerbatim)
{
  add_plugin_descriptor (
    *plugin_catalog_,
    PluginEntry{
      .protocol = plugins::Protocol::ProtocolType::LV2,
      .path_or_id = "/lib/amp.lv2",
      .unique_id = "http://lv2plug.in/plugins/eg-amp" },
    "Amp");
  add_plugin_descriptor (
    *plugin_catalog_,
    PluginEntry{
      .protocol = plugins::Protocol::ProtocolType::CLAP,
      .path_or_id = "/lib/test.clap",
      .unique_id = "org.zrythm.test-plugin" },
    "Test");

  const auto report = dispatch ({ "plugin", "list" });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &items = report.result.at ("items");
  ASSERT_EQ (items.size (), 2u);
  EXPECT_EQ (items.at (0).at ("unique_id"), "http://lv2plug.in/plugins/eg-amp");
  EXPECT_EQ (items.at (1).at ("unique_id"), "org.zrythm.test-plugin");
}

// A plugin installed in two places is listed once per copy; both entries
// carry the same identity and their own path_or_id
TEST_F (OperationsTest, PluginListListsEachInstalledCopy)
{
  add_plugin_descriptor (
    *plugin_catalog_,
    PluginEntry{
      .protocol = plugins::Protocol::ProtocolType::VST3,
      .path_or_id = "/opt/plugins/Synth.vst3",
      .unique_id = "4F3A2B1C9D8E7F605142434445464748" },
    "Synth");
  add_plugin_descriptor (
    *plugin_catalog_,
    PluginEntry{
      .protocol = plugins::Protocol::ProtocolType::VST3,
      .path_or_id = "/usr/lib/vst3/Synth.vst3",
      .unique_id = "4F3A2B1C9D8E7F605142434445464748" },
    "Synth");

  const auto report = dispatch ({ "plugin", "list" });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &items = report.result.at ("items");
  ASSERT_EQ (items.size (), 2u);
  EXPECT_EQ (items.at (0).at ("protocol"), "VST3");
  EXPECT_EQ (items.at (0).at ("unique_id"), "4F3A2B1C9D8E7F605142434445464748");
  EXPECT_EQ (items.at (0).at ("path_or_id"), "/opt/plugins/Synth.vst3");
  EXPECT_EQ (items.at (1).at ("protocol"), "VST3");
  EXPECT_EQ (items.at (1).at ("unique_id"), "4F3A2B1C9D8E7F605142434445464748");
  EXPECT_EQ (items.at (1).at ("path_or_id"), "/usr/lib/vst3/Synth.vst3");
}

// The plugins of one shared library share path_or_id and differ in
// unique_id; each is its own entry
TEST_F (OperationsTest, PluginListGivesEachPluginOfASharedLibraryItsOwnEntry)
{
  const std::string library = "/lib/Bundle.vst3";
  const std::array<std::pair<const char *, const char *>, 3> plugins{
    { { "First", "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA" },
     { "Second", "BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB" },
     { "Third", "CCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCC" } }
  };
  for (const auto &[name, id] : plugins)
    {
      add_plugin_descriptor (
        *plugin_catalog_,
        PluginEntry{
          .protocol = plugins::Protocol::ProtocolType::VST3,
          .path_or_id = library,
          .unique_id = id },
        name);
    }

  const auto report = dispatch ({ "plugin", "list" });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &items = report.result.at ("items");
  ASSERT_EQ (items.size (), 3u);
  for (const auto &item : items)
    {
      EXPECT_EQ (item.at ("path_or_id"), library);
    }
  // The unique id names the plugin inside the shared library
  EXPECT_EQ (items.at (0).at ("unique_id"), "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA");
  EXPECT_EQ (items.at (1).at ("unique_id"), "BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB");
  EXPECT_EQ (items.at (2).at ("unique_id"), "CCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCC");
  EXPECT_EQ (
    plugin_names_of (report.result),
    plugin_names ({ "First", "Second", "Third" }));
}

// The flags tell what each plugin is
TEST_F (OperationsTest, PluginListTellsWhatEachPluginIs)
{
  // The instrument is marked by its category
  auto * const instrument = add_plugin_descriptor (
    *plugin_catalog_, bundled_plugin ("inst"), "Instrument");
  instrument->category_ = plugins::PluginCategory::Instrument;
  add_plugin_descriptor (*plugin_catalog_, bundled_plugin ("effect"), "Effect");
  // The MIDI modifier and the modulator have no audio ports, so each
  // has its own flag only
  auto * const midi_modifier = add_plugin_descriptor (
    *plugin_catalog_, bundled_plugin ("midi"), "Midi Modifier",
    /*num_midi_outs=*/1);
  midi_modifier->num_audio_ins_ = 0;
  midi_modifier->num_audio_outs_ = 0;
  auto * const modulator = add_plugin_descriptor (
    *plugin_catalog_, bundled_plugin ("mod"), "Modulator",
    /*num_midi_outs=*/0, /*num_cv_outs=*/1);
  modulator->num_audio_ins_ = 0;
  modulator->num_audio_outs_ = 0;
  // An effect with a MIDI output is a MIDI modifier too
  add_plugin_descriptor (
    *plugin_catalog_, bundled_plugin ("both"), "Effect With MIDI Out",
    /*num_midi_outs=*/1);

  const auto report = dispatch ({ "plugin", "list" });
  ASSERT_TRUE (report.applied ()) << report.message;
  const auto &items = report.result.at ("items");
  ASSERT_EQ (items.size (), 5u);
  const auto flag = [&items] (std::size_t index, const char * name) {
    return items.at (index).at (name).get<bool> ();
  };
  // Each of the first four plugins has the flag of its kind and no
  // other
  EXPECT_TRUE (flag (0, "is_instrument"));
  EXPECT_FALSE (flag (0, "is_effect"));
  EXPECT_FALSE (flag (0, "is_midi_modifier"));
  EXPECT_FALSE (flag (0, "is_modulator"));
  EXPECT_FALSE (flag (1, "is_instrument"));
  EXPECT_TRUE (flag (1, "is_effect"));
  EXPECT_FALSE (flag (1, "is_midi_modifier"));
  EXPECT_FALSE (flag (1, "is_modulator"));
  EXPECT_FALSE (flag (2, "is_instrument"));
  EXPECT_FALSE (flag (2, "is_effect"));
  EXPECT_TRUE (flag (2, "is_midi_modifier"));
  EXPECT_FALSE (flag (2, "is_modulator"));
  EXPECT_FALSE (flag (3, "is_instrument"));
  EXPECT_FALSE (flag (3, "is_effect"));
  EXPECT_FALSE (flag (3, "is_midi_modifier"));
  EXPECT_TRUE (flag (3, "is_modulator"));
  EXPECT_FALSE (flag (4, "is_instrument"));
  EXPECT_TRUE (flag (4, "is_effect"));
  EXPECT_TRUE (flag (4, "is_midi_modifier"));
  EXPECT_FALSE (flag (4, "is_modulator"));
}

// A page holds at most limit plugins, and the cursor of a page leads to
// the plugins after it
TEST_F (OperationsTest, PluginListPagesTheCatalog)
{
  for (const auto &name : std::array{ "A", "B", "C", "D", "E" })
    {
      add_plugin_descriptor (*plugin_catalog_, bundled_plugin (name), name);
    }

  const auto first = dispatch (
    {
      "plugin", "list"
  },
    nlohmann::json{ { "limit", 2 } });
  ASSERT_TRUE (first.applied ()) << first.message;
  EXPECT_EQ (plugin_names_of (first.result), plugin_names ({ "A", "B" }));
  EXPECT_EQ (first.result.at ("total_count"), 5);
  const auto cursor = first.result.at ("next_cursor").get<std::string> ();
  EXPECT_FALSE (cursor.empty ());

  const auto second = dispatch (
    {
      "plugin", "list"
  },
    nlohmann::json{ { "limit", 2 }, { "cursor", cursor } });
  ASSERT_TRUE (second.applied ()) << second.message;
  EXPECT_EQ (plugin_names_of (second.result), plugin_names ({ "C", "D" }));
  const auto cursor2 = second.result.at ("next_cursor").get<std::string> ();
  EXPECT_FALSE (cursor2.empty ());

  const auto third = dispatch (
    {
      "plugin", "list"
  },
    nlohmann::json{ { "limit", 2 }, { "cursor", cursor2 } });
  ASSERT_TRUE (third.applied ()) << third.message;
  EXPECT_EQ (plugin_names_of (third.result), plugin_names ({ "E" }));
  // The last page has no next cursor, and the catalog did not change
  EXPECT_TRUE (third.result.at ("next_cursor").is_null ());
  EXPECT_FALSE (third.result.at ("revision_changed").get<bool> ());
}

// The cursor stays short enough to be accepted however long the paths
// of the plugins are
TEST_F (OperationsTest, PluginListKeepsTheCursorShortForALongPath)
{
  const std::string long_path (200, 'p');
  const std::array<std::pair<const char *, const char *>, 3> plugins{
    { { "A", "1" }, { "B", "2" }, { "C", "3" } }
  };
  for (const auto &[name, id] : plugins)
    {
      add_plugin_descriptor (
        *plugin_catalog_,
        PluginEntry{
          .protocol = plugins::Protocol::ProtocolType::VST3,
          .path_or_id = long_path,
          .unique_id = id },
        name);
    }

  const auto first = dispatch (
    {
      "plugin", "list"
  },
    nlohmann::json{ { "limit", 2 } });
  ASSERT_TRUE (first.applied ()) << first.message;
  const auto cursor = first.result.at ("next_cursor").get<std::string> ();
  EXPECT_LE (cursor.size (), CursorParam::maximum_length);

  const auto second = dispatch (
    {
      "plugin", "list"
  },
    nlohmann::json{ { "limit", 2 }, { "cursor", cursor } });
  ASSERT_TRUE (second.applied ()) << second.message;
  EXPECT_EQ (plugin_names_of (second.result), plugin_names ({ "C" }));
}

// A catalog that changed between two pages is reported
TEST_F (OperationsTest, PluginListReportsACatalogThatChangedBetweenPages)
{
  for (const auto &name : std::array{ "A", "B", "C" })
    {
      add_plugin_descriptor (*plugin_catalog_, bundled_plugin (name), name);
    }
  const auto first = dispatch (
    {
      "plugin", "list"
  },
    nlohmann::json{ { "limit", 1 } });
  ASSERT_TRUE (first.applied ()) << first.message;
  const auto cursor = first.result.at ("next_cursor").get<std::string> ();

  add_plugin_descriptor (*plugin_catalog_, bundled_plugin ("D"), "D");

  const auto second = dispatch (
    {
      "plugin", "list"
  },
    nlohmann::json{ { "limit", 1 }, { "cursor", cursor } });
  ASSERT_TRUE (second.applied ()) << second.message;
  EXPECT_TRUE (second.result.at ("revision_changed").get<bool> ());
}

// A session without a plugin catalog refuses
TEST_F (OperationsTest, PluginListRefusesWithoutACatalog)
{
  environment_ = make_environment (nullptr, SessionHooks{}, nullptr, false);

  const auto report = dispatch ({ "plugin", "list" });
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unavailable);
}

// A cursor that is not one of ours is refused, and so is a limit out of
// range
TEST_F (OperationsTest, PluginListRefusesABadCursorAndALimitOutOfRange)
{
  auto report = dispatch (
    {
      "plugin", "list"
  },
    nlohmann::json{ { "cursor", "not-a-cursor" } });
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  report = dispatch (
    {
      "plugin", "list"
  },
    nlohmann::json{ { "limit", 0 } });
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
}

// ============================================================================
// plugin.add
// ============================================================================

namespace
{

/** The category a plugin of the plugin.add tests belongs to. */
enum class PluginKind
{
  Effect,
  Midi,
  Modulator,
  Instrument,
};

/**
 * Adds a bundled plugin of the kind @p kind, the key @p key and the
 * name @p name to @p catalog, installed at @p location when one is
 * given, and returns its descriptor. The factory of the fixture
 * instantiates it as a pass-through.
 */
const plugins::PluginDescriptor &
install_plugin (
  plugins::discovery::PluginCatalog &catalog,
  PluginKind                         kind,
  std::string                        key,
  std::string                        name = {},
  std::string_view                   location = {})
{
  auto descriptor = std::make_unique<plugins::PluginDescriptor> ();
  descriptor->name_ =
    utils::Utf8String::from_utf8_encoded_string (name.empty () ? key : name);
  descriptor->protocol_ = plugins::Protocol::ProtocolType::Internal;
  if (!location.empty ())
    {
      descriptor->path_or_id_ =
        utils::Utf8String::from_utf8_encoded_string (location).to_path ();
    }
  descriptor->unique_id_ = utils::Utf8String::from_utf8_encoded_string (key);
  descriptor->num_audio_ins_ = kind == PluginKind::Instrument ? 0 : 2;
  descriptor->num_audio_outs_ = 2;
  descriptor->num_midi_ins_ = 1;
  switch (kind)
    {
    case PluginKind::Effect:
      break;
    case PluginKind::Midi:
      descriptor->num_midi_outs_ = 1;
      break;
    case PluginKind::Modulator:
      descriptor->num_cv_outs_ = 1;
      break;
    case PluginKind::Instrument:
      descriptor->category_ = plugins::PluginCategory::Instrument;
      break;
    }
  const auto &added = *descriptor;
  catalog.add_descriptor (std::move (descriptor));
  return added;
}

/**
 * The arguments of plugin.add for the bundled plugin with the key @p
 * key, installed at @p location when one is given, with @p extra
 * arguments.
 */
nlohmann::json
plugin_add_args (
  std::string                key,
  std::optional<std::string> location = std::nullopt,
  nlohmann::json             extra = nlohmann::json::object ())
{
  auto descriptor = nlohmann::json{
    { "protocol",  "Internal"      },
    { "unique_id", std::move (key) }
  };
  if (location.has_value ())
    {
      descriptor["path_or_id"] = std::move (*location);
    }
  auto args = nlohmann::json{
    { "descriptor", std::move (descriptor) }
  };
  args.update (std::move (extra));
  return args;
}

/**
 * The arguments of plugin.add for the LADSPA plugin named @p name,
 * which TestPluginFactory::add_ladspa_plugin() installs, with @p extra
 * arguments.
 */
nlohmann::json
ladspa_plugin_add_args (
  std::string    name,
  nlohmann::json extra = nlohmann::json::object ())
{
  auto args = nlohmann::json{
    { "descriptor",
     { { "protocol", "LADSPA" },
        { "unique_id", "9123" },
        { "path_or_id", "/plugins/" + name } } }
  };
  args.update (std::move (extra));
  return args;
}

/** The plugin with the UUID string @p uuid, as reports carry it. */
plugins::Plugin *
plugin_with_uuid (const utils::IObjectRegistry &registry, std::string_view uuid)
{
  return qobject_cast<plugins::Plugin *> (
    registry.find_by_raw_uuid (*parse_uuid (uuid)));
}

/** The UUIDs of the plugins of @p group, in group order. */
std::vector<std::string>
plugin_uuids_of (const plugins::PluginGroup &group)
{
  return group.get_plugins (false)
         | std::views::transform ([] (const auto &plugin_ref) {
             return uuid_to_string (*plugin_ref.get ());
           })
         | std::ranges::to<std::vector> ();
}

/** The names of the plugins of @p group, in group order. */
std::vector<std::string>
plugin_names_in (const plugins::PluginGroup &group)
{
  return group.get_plugins (false)
         | std::views::transform ([] (const auto &plugin_ref) {
             return std::string (plugin_ref.get ()->get_name ().view ());
           })
         | std::ranges::to<std::vector> ();
}

/** The group of @p track that @p name names in the results. */
plugins::PluginGroup *
group_named (structure::tracks::Track &track, std::string_view name)
{
  if (name == "modulators")
    {
      return track.modulators ();
    }
  auto * channel = track.channel ();
  if (name == "instrument")
    {
      return channel->instruments ();
    }
  if (name == "midi_fx")
    {
      return channel->midiFx ();
    }
  return channel->inserts ();
}

} // namespace
// A session that has no plugin factory refuses with Unavailable
TEST_F (OperationsTest, PluginAddRefusesWithoutAPluginFactory)
{
  install_plugin (*plugin_catalog_, PluginKind::Effect, "test.effect");

  const auto report =
    dispatch ({ "plugin", "add" }, plugin_add_args ("test.effect"));
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unavailable);
}

// The plugin is named by an object with its format and identifier: a
// field that is missing, a field that is not known, a format that does
// not exist and an identifier out of its bounds are refused, and
// nothing is instantiated
TEST_F (OperationsTest, PluginAddRefusesAMalformedDescriptor)
{
  use_plugin_factory ();
  const auto dispatch_descriptor = [&] (nlohmann::json descriptor) {
    return dispatch (
      {
        "plugin", "add"
    },
      nlohmann::json{ { "descriptor", std::move (descriptor) } });
  };

  auto report = dispatch_descriptor (
    {
      { "protocol", "Internal" }
  });
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::MissingParameter);
  EXPECT_NE (report.message.find ("'unique_id'"), std::string::npos);

  report = dispatch_descriptor (
    {
      { "protocol",  "Internal"    },
      { "unique_id", "test.effect" },
      { "name",      "x"           }
  });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (report.message.find ("unknown field 'name'"), std::string::npos);

  report = dispatch_descriptor (
    {
      { "protocol",  "Rust"        },
      { "unique_id", "test.effect" }
  });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  report = dispatch_descriptor ("test.effect");
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  report = dispatch_descriptor (
    {
      { "protocol",  "Internal" },
      { "unique_id", ""         }
  });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  report = dispatch_descriptor (
    {
      { "protocol", "Internal" },
      { "unique_id", std::string (kMaxPluginIdentifierBytes + 1, 'x') }
  });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  EXPECT_EQ (environment_->jobs ().job_count (), 0u);
  EXPECT_EQ (undo_stack_->count (), 0);
}

// A plugin that is not installed is refused with NotFound, also when
// the location given is one where no copy of it is installed
TEST_F (OperationsTest, PluginAddRefusesAPluginThatIsNotInstalled)
{
  use_plugin_factory ();

  auto report = dispatch ({ "plugin", "add" }, plugin_add_args ("test.missing"));
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);
  EXPECT_NE (
    report.message.find (
      "no installed Internal plugin has the identifier 'test.missing'"),
    std::string::npos);

  install_plugin (*plugin_catalog_, PluginKind::Effect, "test.effect");
  report = dispatch (
    { "plugin", "add" }, plugin_add_args ("test.effect", "/elsewhere/test.so"));
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);
  EXPECT_NE (
    report.message.find ("is installed at '/elsewhere/test.so'"),
    std::string::npos);
}

// A plugin installed in more than one place is added from the first
// copy in catalog order, or from the copy at the location given
TEST_F (OperationsTest, PluginAddTakesTheCopyAtTheLocationItIsGiven)
{
  use_plugin_factory ();
  install_plugin (
    *plugin_catalog_, PluginKind::Effect, "test.twice", "First Copy", "/first");
  install_plugin (
    *plugin_catalog_, PluginKind::Effect, "test.twice", "Second Copy",
    "/second");

  const auto first =
    dispatch ({ "plugin", "add" }, plugin_add_args ("test.twice"));
  ASSERT_TRUE (first.applied ()) << first.message;
  auto * plugin = plugin_with_uuid (
    registry_, first.result.at ("plugin").get<std::string> ());
  ASSERT_NE (plugin, nullptr);
  EXPECT_EQ (
    plugin->get_name (),
    utils::Utf8String::from_utf8_encoded_string ("First Copy"));

  const auto second =
    dispatch ({ "plugin", "add" }, plugin_add_args ("test.twice", "/second"));
  ASSERT_TRUE (second.applied ()) << second.message;
  plugin = plugin_with_uuid (
    registry_, second.result.at ("plugin").get<std::string> ());
  ASSERT_NE (plugin, nullptr);
  EXPECT_EQ (
    plugin->get_name (),
    utils::Utf8String::from_utf8_encoded_string ("Second Copy"));
}

// Without a track, the plugin gets a new audio bus, the plugin is in
// the inserts of the bus, and the track and the plugin are one undo
// step
TEST_F (OperationsTest, PluginAddWithoutATrackCreatesATrackAndAddsThePlugin)
{
  use_plugin_factory ();
  install_plugin (*plugin_catalog_, PluginKind::Effect, "test.effect");
  const auto track_count = track_collection_->track_count ();
  const auto undo_count = undo_stack_->count ();

  const auto report =
    dispatch ({ "plugin", "add" }, plugin_add_args ("test.effect"));
  ASSERT_TRUE (report.applied ()) << report.message;
  // a bundled plugin instantiates in the call, so there is no job
  EXPECT_FALSE (report.job.has_value ());
  const auto plugin_uuid = report.result.at ("plugin").get<std::string> ();
  const auto track_uuid = report.result.at ("track").get<std::string> ();
  EXPECT_EQ (report.result.at ("group"), "inserts");
  EXPECT_EQ (track_collection_->track_count (), track_count + 1);
  auto * track = environment_->find_track (*parse_uuid (track_uuid));
  ASSERT_NE (track, nullptr);
  EXPECT_EQ (track->type (), structure::tracks::Track::Type::AudioBus);
  EXPECT_EQ (
    plugin_uuids_of (*track->channel ()->inserts ()),
    (std::vector<std::string>{ plugin_uuid }));
  auto * plugin = plugin_with_uuid (registry_, plugin_uuid);
  ASSERT_NE (plugin, nullptr);
  EXPECT_EQ (
    plugin->get_name (),
    utils::Utf8String::from_utf8_encoded_string ("test.effect"));
  EXPECT_EQ (
    report.command_texts,
    (std::vector<std::string>{ "Add Track", "Route Track", "Add Plugin" }));
  ASSERT_EQ (report.affected_objects.size (), 2);
  EXPECT_EQ (report.affected_objects[0].uuid, track_uuid);
  EXPECT_EQ (report.affected_objects[0].kind, "track");
  EXPECT_EQ (report.affected_objects[1].uuid, plugin_uuid);
  EXPECT_EQ (report.affected_objects[1].kind, "plugin");
  EXPECT_GT (report.revision_after, report.revision_before);
  EXPECT_EQ (undo_stack_->count (), undo_count + 1);

  // one undo removes the plugin and the track
  ASSERT_TRUE (dispatch ({ "history", "undo" }).applied ());
  EXPECT_EQ (track_collection_->track_count (), track_count);
  EXPECT_FALSE (undo_stack_->canUndo ());
}

// Without a track, each kind of plugin gets a track of its type: an
// instrument an instrument track, a MIDI modifier a MIDI bus and an
// effect an audio bus, and the plugin is in the group of its category
TEST_F (OperationsTest, PluginAddGivesEachKindOfPluginItsTrackAndGroup)
{
  use_plugin_factory ();
  struct Expected
  {
    PluginKind                     kind;
    const char *                   key;
    structure::tracks::Track::Type type;
    std::string_view               group;
  };
  for (
    const auto &[kind, key, type, group] : std::array{
      Expected{
               PluginKind::Instrument, "test.instrument",
               structure::tracks::Track::Type::Instrument,                                         "instrument" },
      Expected{
               PluginKind::Midi,       "test.midi",       structure::tracks::Track::Type::MidiBus,
               "midi_fx"                                                                                        },
      Expected{
               PluginKind::Effect,     "test.effect",
               structure::tracks::Track::Type::AudioBus,                                           "inserts"    },
  })
    {
      install_plugin (*plugin_catalog_, kind, key);
      const auto report = dispatch ({ "plugin", "add" }, plugin_add_args (key));
      ASSERT_TRUE (report.applied ()) << report.message;
      EXPECT_EQ (report.result.at ("group").get<std::string> (), group);
      auto * track = environment_->find_track (
        *parse_uuid (report.result.at ("track").get<std::string> ()));
      ASSERT_NE (track, nullptr);
      EXPECT_EQ (track->type (), type);
      EXPECT_EQ (
        plugin_uuids_of (*group_named (*track, group)),
        (std::vector<std::string>{
          report.result.at ("plugin").get<std::string> () }));
    }
}

// A modulator without a track goes to the rack of the modulators that
// belong to no track, and the result carries no track
TEST_F (OperationsTest, PluginAddPutsAModulatorWithoutATrackInTheRackOfNoTrack)
{
  use_plugin_factory ();
  install_plugin (*plugin_catalog_, PluginKind::Modulator, "test.modulator");
  const auto track_count = track_collection_->track_count ();

  const auto report =
    dispatch ({ "plugin", "add" }, plugin_add_args ("test.modulator"));
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (report.result.at ("track").is_null ());
  EXPECT_EQ (report.result.at ("group"), "modulators");
  EXPECT_EQ (track_collection_->track_count (), track_count);
  EXPECT_EQ (
    plugin_uuids_of (*global_modulators_),
    (std::vector<std::string>{
      report.result.at ("plugin").get<std::string> () }));
  EXPECT_EQ (report.command_texts, (std::vector<std::string>{ "Add Plugin" }));
}

// A plugin added to a track goes to the end of the group of its
// category, or to the position given; the end of the group is a valid
// position and a position past it is refused
TEST_F (OperationsTest, PluginAddToATrackPutsThePluginAtThePositionGiven)
{
  use_plugin_factory ();
  for (const auto &key : std::array{ "a", "b", "c" })
    {
      install_plugin (*plugin_catalog_, PluginKind::Effect, key);
    }
  install_plugin (*plugin_catalog_, PluginKind::Modulator, "test.modulator");
  const auto bus_uuid = add_audio_bus ();
  auto *     track = environment_->find_track (*parse_uuid (bus_uuid));
  ASSERT_NE (track, nullptr);
  auto      &inserts = *track->channel ()->inserts ();
  const auto add_to_bus = [&] (std::string key, std::optional<int> index) {
    nlohmann::json extra{
      { "track", bus_uuid }
    };
    if (index.has_value ())
      {
        extra["index"] = *index;
      }
    return dispatch (
      { "plugin", "add" },
      plugin_add_args (std::move (key), std::nullopt, std::move (extra)));
  };

  ASSERT_TRUE (add_to_bus ("c", std::nullopt).applied ());
  ASSERT_TRUE (add_to_bus ("a", 0).applied ());
  ASSERT_TRUE (add_to_bus ("b", 2).applied ());
  EXPECT_EQ (plugin_names_in (inserts), plugin_names ({ "a", "c", "b" }));
  // a modulator goes to the modulators of the track
  ASSERT_TRUE (add_to_bus ("test.modulator", std::nullopt).applied ());
  EXPECT_EQ (
    plugin_names_in (*track->modulators ()),
    plugin_names ({ "test.modulator" }));

  const auto past_the_end = add_to_bus ("a", 4);
  ASSERT_TRUE (past_the_end.refused ());
  EXPECT_EQ (past_the_end.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_NE (
    past_the_end.message.find ("index must be at most 3"), std::string::npos);
  EXPECT_EQ (plugin_names_in (inserts), plugin_names ({ "a", "c", "b" }));
}

// A track that cannot host a plugin of the category of the plugin is
// refused with Unsupported, and nothing is instantiated
TEST_F (OperationsTest, PluginAddRefusesATrackThatCannotHostThePlugin)
{
  use_plugin_factory ();
  install_plugin (*plugin_catalog_, PluginKind::Instrument, "test.instrument");
  const auto bus_uuid = add_audio_bus ();
  const auto undo_count = undo_stack_->count ();

  const auto report = dispatch (
    {
      "plugin", "add"
  },
    plugin_add_args ("test.instrument", std::nullopt, { { "track", bus_uuid } }));
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  EXPECT_NE (
    report.message.find ("cannot host the plugin 'test.instrument'"),
    std::string::npos);
  EXPECT_EQ (undo_stack_->count (), undo_count);
  EXPECT_EQ (environment_->jobs ().job_count (), 0u);
}

// An index with no track is refused unless it is 0, since the new
// track has an empty group
TEST_F (OperationsTest, PluginAddRefusesAnIndexForANewTrack)
{
  use_plugin_factory ();
  install_plugin (*plugin_catalog_, PluginKind::Effect, "test.effect");

  const auto refused = dispatch (
    {
      "plugin", "add"
  },
    plugin_add_args ("test.effect", std::nullopt, { { "index", 1 } }));
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_NE (refused.message.find ("index must be 0"), std::string::npos);

  const auto applied = dispatch (
    {
      "plugin", "add"
  },
    plugin_add_args ("test.effect", std::nullopt, { { "index", 0 } }));
  ASSERT_TRUE (applied.applied ()) << applied.message;
}

// A plugin that a JUCE format hosts joins its group when its
// instantiation ended: the report carries the job with the UUID of the
// plugin, and a plugin that failed to instantiate fails the job with
// the error of the format and changes nothing
TEST_F (OperationsTest, PluginAddOfAPluginThatInstantiatesLaterCarriesAJob)
{
  use_plugin_factory ();
  plugin_factory_->add_ladspa_plugin ("test.slow");
  const auto track_count = track_collection_->track_count ();

  const auto report = dispatch (
    {
      "plugin", "add"
  },
    nlohmann::json{
      { "descriptor", { { "protocol", "LADSPA" }, { "unique_id", "9123" } } } });
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (report.job.has_value ());
  EXPECT_EQ (report.job->kind, "plugin.add");
  EXPECT_EQ (report.job->state, JobState::Running);
  EXPECT_EQ (report.result.at ("group"), "inserts");
  EXPECT_TRUE (report.result.at ("track").is_null ());
  const auto plugin_uuid = report.result.at ("plugin").get<std::string> ();
  EXPECT_NE (plugin_with_uuid (registry_, plugin_uuid), nullptr);
  EXPECT_EQ (track_collection_->track_count (), track_count);
  EXPECT_EQ (undo_stack_->count (), 0);
  EXPECT_EQ (plugin_factory_->pending_count (), 1u);

  plugin_factory_->fail_next ("the format could not load the plugin");
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (environment_->jobs (), report.job->id));

  const auto job = environment_->jobs ().find (report.job->id);
  ASSERT_TRUE (job.has_value ());
  EXPECT_EQ (job->state, JobState::Failed);
  EXPECT_EQ (
    job->error,
    "the plugin 'test.slow' failed to instantiate: the format could not load "
    "the plugin");
  const auto ended = environment_->jobs ().report_of (report.job->id);
  ASSERT_TRUE (ended.has_value ());
  EXPECT_TRUE (ended->failed ());
  EXPECT_EQ (ended->message, job->error);
  EXPECT_TRUE (ended->result.is_null ());
  EXPECT_EQ (track_collection_->track_count (), track_count);
  EXPECT_EQ (undo_stack_->count (), 0);
}

// A plugin that a JUCE format hosts gets its new track and joins its
// group when its instantiation ended: the job succeeds, the report of
// the job carries the edit, and one undo removes the plugin with its
// track
TEST_F (
  OperationsTest,
  PluginAddOfAPluginThatInstantiatesLaterJoinsItsNewTrackWhenTheJobEnded)
{
  use_plugin_factory ();
  plugin_factory_->add_ladspa_plugin ("test.slow");
  const auto track_count = track_collection_->track_count ();
  const auto undo_count = undo_stack_->count ();

  const auto report =
    dispatch ({ "plugin", "add" }, ladspa_plugin_add_args ("test.slow"));
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (report.job.has_value ());
  ASSERT_EQ (plugin_factory_->pending_count (), 1u);

  plugin_factory_->finish_next ();
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (environment_->jobs (), report.job->id));

  const auto job = environment_->jobs ().find (report.job->id);
  ASSERT_TRUE (job.has_value ());
  EXPECT_EQ (job->state, JobState::Succeeded);
  const auto ended = environment_->jobs ().report_of (report.job->id);
  ASSERT_TRUE (ended.has_value ());
  ASSERT_TRUE (ended->applied ()) << ended->message;
  const auto plugin_uuid = ended->result.at ("plugin").get<std::string> ();
  EXPECT_EQ (report.result.at ("plugin").get<std::string> (), plugin_uuid);
  EXPECT_EQ (ended->result.at ("group"), "inserts");
  const auto track_uuid = ended->result.at ("track").get<std::string> ();
  auto *     track = environment_->find_track (*parse_uuid (track_uuid));
  ASSERT_NE (track, nullptr);
  EXPECT_EQ (track->type (), structure::tracks::Track::Type::AudioBus);
  EXPECT_EQ (
    plugin_uuids_of (*track->channel ()->inserts ()),
    (std::vector<std::string>{ plugin_uuid }));
  EXPECT_EQ (
    ended->command_texts,
    (std::vector<std::string>{ "Add Track", "Route Track", "Add Plugin" }));
  ASSERT_EQ (ended->affected_objects.size (), 2);
  EXPECT_EQ (ended->affected_objects[0].uuid, track_uuid);
  EXPECT_EQ (ended->affected_objects[0].kind, "track");
  EXPECT_EQ (ended->affected_objects[1].uuid, plugin_uuid);
  EXPECT_EQ (ended->affected_objects[1].kind, "plugin");
  EXPECT_EQ (ended->revision_before, report.revision_before);
  EXPECT_EQ (ended->revision_after, undo_stack_->revision ());
  EXPECT_GT (ended->revision_after, report.revision_after);
  EXPECT_EQ (undo_stack_->count (), undo_count + 1);

  // one undo removes the plugin and the track
  ASSERT_TRUE (dispatch ({ "history", "undo" }).applied ());
  EXPECT_EQ (track_collection_->track_count (), track_count);
}

// A plugin that a JUCE format hosts joins the group of the track it
// was given when its instantiation ended, and no track is created
TEST_F (
  OperationsTest,
  PluginAddToATrackWhosePluginInstantiatesLaterJoinsTheTrackWhenTheJobEnded)
{
  use_plugin_factory ();
  plugin_factory_->add_ladspa_plugin ("test.slow");
  const auto bus_uuid = add_audio_bus ();
  auto *     track = environment_->find_track (*parse_uuid (bus_uuid));
  ASSERT_NE (track, nullptr);
  const auto track_count = track_collection_->track_count ();

  const auto report = dispatch (
    {
      "plugin", "add"
  },
    ladspa_plugin_add_args ("test.slow", { { "track", bus_uuid } }));
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (report.job.has_value ());
  EXPECT_EQ (track->channel ()->inserts ()->rowCount (), 0);

  plugin_factory_->finish_next ();
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (environment_->jobs (), report.job->id));

  const auto job = environment_->jobs ().find (report.job->id);
  ASSERT_TRUE (job.has_value ());
  EXPECT_EQ (job->state, JobState::Succeeded);
  const auto ended = environment_->jobs ().report_of (report.job->id);
  ASSERT_TRUE (ended.has_value ());
  ASSERT_TRUE (ended->applied ()) << ended->message;
  EXPECT_EQ (ended->result.at ("track"), bus_uuid);
  EXPECT_EQ (ended->result.at ("group"), "inserts");
  EXPECT_EQ (
    plugin_uuids_of (*track->channel ()->inserts ()),
    (std::vector<std::string>{
      ended->result.at ("plugin").get<std::string> () }));
  EXPECT_EQ (track_collection_->track_count (), track_count);
  EXPECT_EQ (ended->command_texts, (std::vector<std::string>{ "Add Plugin" }));
}

// The track a plugin was to join is gone when its instantiation
// ended: the job fails with a message that says so, and nothing is
// added
TEST_F (
  OperationsTest,
  PluginAddWhoseTrackIsRemovedWhileThePluginInstantiatesFailsTheJob)
{
  use_plugin_factory ();
  plugin_factory_->add_ladspa_plugin ("test.slow");
  const auto bus_uuid = add_audio_bus ();
  auto *     track = environment_->find_track (*parse_uuid (bus_uuid));
  ASSERT_NE (track, nullptr);
  const auto track_id = track->get_uuid ();
  const auto undo_count = undo_stack_->count ();

  const auto report = dispatch (
    {
      "plugin", "add"
  },
    ladspa_plugin_add_args ("test.slow", { { "track", bus_uuid } }));
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (report.job.has_value ());
  track_collection_->remove_track (track_id);

  plugin_factory_->finish_next ();
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (environment_->jobs (), report.job->id));

  const auto job = environment_->jobs ().find (report.job->id);
  ASSERT_TRUE (job.has_value ());
  EXPECT_EQ (job->state, JobState::Failed);
  EXPECT_EQ (
    job->error,
    "the track that was to hold the plugin 'test.slow' was removed during "
    "the instantiation");
  const auto ended = environment_->jobs ().report_of (report.job->id);
  ASSERT_TRUE (ended.has_value ());
  EXPECT_TRUE (ended->failed ());
  EXPECT_TRUE (ended->result.is_null ());
  EXPECT_TRUE (ended->command_texts.empty ());
  EXPECT_EQ (undo_stack_->count (), undo_count);
}

// track.get lists the plugins of each group of the track, each with
// its UUID and its name
TEST_F (OperationsTest, TrackGetListsThePluginsOfEachGroup)
{
  use_plugin_factory ();
  install_plugin (*plugin_catalog_, PluginKind::Effect, "test.effect");
  install_plugin (*plugin_catalog_, PluginKind::Modulator, "test.modulator");
  const auto bus_uuid = add_audio_bus ();
  const auto describe_bus = [&] {
    return dispatch (
      {
        "track", "get"
    },
      { { "track", bus_uuid } });
  };
  auto described = describe_bus ();
  ASSERT_TRUE (described.applied ()) << described.message;
  EXPECT_EQ (
    described.result.at ("plugins"),
    (nlohmann::json{
      { "instrument", nlohmann::json::array () },
      { "midi_fx",    nlohmann::json::array () },
      { "inserts",    nlohmann::json::array () },
      { "modulators", nlohmann::json::array () },
  }));

  const auto add_to_bus = [&] (std::string key) {
    return dispatch (
      {
        "plugin", "add"
    },
      plugin_add_args (std::move (key), std::nullopt, { { "track", bus_uuid } }));
  };
  const auto effect = add_to_bus ("test.effect");
  const auto modulator = add_to_bus ("test.modulator");
  ASSERT_TRUE (effect.applied ()) << effect.message;
  ASSERT_TRUE (modulator.applied ()) << modulator.message;

  described = describe_bus ();
  ASSERT_TRUE (described.applied ()) << described.message;
  const auto &plugins = described.result.at ("plugins");
  EXPECT_EQ (
    plugins.at ("inserts"),
    (nlohmann::json::array (
      {
        nlohmann::json{
                       { "uuid", effect.result.at ("plugin") },
                       { "name", "test.effect" } }
  })));
  EXPECT_EQ (
    plugins.at ("modulators"),
    (nlohmann::json::array (
      {
        nlohmann::json{
                       { "uuid", modulator.result.at ("plugin") },
                       { "name", "test.modulator" } }
  })));
  EXPECT_TRUE (plugins.at ("instrument").empty ());
  EXPECT_TRUE (plugins.at ("midi_fx").empty ());
}

// ============================================================================
// Plugins in the project
// ============================================================================

namespace
{

/** The arguments that name the plugins with the UUID strings @p uuids. */
nlohmann::json
plugins_arg (std::vector<std::string> uuids)
{
  return {
    { "plugins", std::move (uuids) }
  };
}

/**
 * The arguments of plugin.move and plugin.paste for the group @p group
 * of the track with the UUID string @p track_uuid, with @p extra
 * arguments. An empty @p track_uuid leaves the track out.
 */
nlohmann::json
target_args (
  std::string    track_uuid,
  std::string    group,
  nlohmann::json extra = nlohmann::json::object ())
{
  nlohmann::json args = nlohmann::json::object ();
  if (!track_uuid.empty ())
    {
      args["track"] = std::move (track_uuid);
    }
  args["group"] = std::move (group);
  args.update (std::move (extra));
  return args;
}

/**
 * The arguments of plugin.move for the plugins with the UUID strings
 * @p uuids, to the group @p group of the track with the UUID string
 * @p track_uuid, with @p extra arguments.
 */
nlohmann::json
plugin_move_args (
  std::vector<std::string> uuids,
  std::string              track_uuid,
  std::string              group,
  nlohmann::json           extra = nlohmann::json::object ())
{
  auto args =
    target_args (std::move (track_uuid), std::move (group), std::move (extra));
  args["plugins"] = std::move (uuids);
  return args;
}

/** The arguments of plugin.replace that puts @p key in place of @p plugin. */
nlohmann::json
plugin_replace_args (std::string plugin, std::string key)
{
  return {
    { "plugin",     std::move (plugin)                                },
    { "descriptor",
     { { "protocol", "Internal" }, { "unique_id", std::move (key) } } }
  };
}

/** The UUID string of the parameter of @p plugin with the label @p label. */
std::string
parameter_uuid_with_label (const plugins::Plugin &plugin, const QString &label)
{
  for (const auto &parameter_ref : plugin.get_parameters ())
    {
      if (parameter_ref->label () == label)
        {
          return uuid_to_string (*parameter_ref);
        }
    }
  return {};
}

} // namespace

// plugin.get describes a plugin: its identity, the track and the group
// that hold it, its position, its bypass, its instantiation state and
// its parameters
TEST_F (OperationsTest, PluginGetDescribesAPlugin)
{
  use_plugin_factory ();
  install_plugin (*plugin_catalog_, PluginKind::Effect, "test.effect");
  install_plugin (*plugin_catalog_, PluginKind::Modulator, "test.modulator");
  const auto bus_uuid = add_audio_bus ();
  add_plugin ("test.effect", bus_uuid);
  const auto second = add_plugin ("test.effect", bus_uuid);
  const auto rack_modulator = add_plugin ("test.modulator");

  auto report = dispatch (
    {
      "plugin", "get"
  },
    { { "plugin", second } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (report.result.at ("uuid"), second);
  EXPECT_EQ (report.result.at ("name"), "test.effect");
  EXPECT_EQ (
    report.result.at ("identity"),
    (nlohmann::json{
      { "protocol",  "Internal"    },
      { "unique_id", "test.effect" }
  }));
  EXPECT_TRUE (report.result.at ("category").is_string ());
  EXPECT_EQ (report.result.at ("track"), bus_uuid);
  EXPECT_EQ (report.result.at ("group"), "inserts");
  EXPECT_EQ (report.result.at ("index"), 1);
  EXPECT_FALSE (report.result.at ("bypassed").get<bool> ());
  EXPECT_EQ (report.result.at ("instantiation_status"), "successful");
  auto * plugin = plugin_with_uuid (registry_, second);
  ASSERT_NE (plugin, nullptr);
  const auto bypass_uuid = parameter_uuid_with_label (*plugin, "Bypass");
  ASSERT_FALSE (bypass_uuid.empty ());
  EXPECT_TRUE (
    std::ranges::contains (
      report.result.at ("parameters"),
      nlohmann::json{
        { "uuid",  bypass_uuid },
        { "label", "Bypass"    }
  }));

  report = dispatch (
    {
      "plugin", "get"
  },
    { { "plugin", rack_modulator } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (report.result.at ("track").is_null ());
  EXPECT_EQ (report.result.at ("group"), "modulators");
  EXPECT_EQ (report.result.at ("index"), 0);
}

// A plugin that is registered but in no group, as one whose
// instantiation is pending, is not found, and neither is an unknown UUID
TEST_F (OperationsTest, PluginGetRefusesAPluginThatIsInNoGroup)
{
  use_plugin_factory ();
  plugin_factory_->add_ladspa_plugin ("test.slow");
  const auto added =
    dispatch ({ "plugin", "add" }, ladspa_plugin_add_args ("test.slow"));
  ASSERT_TRUE (added.applied ()) << added.message;
  const auto pending_uuid = added.result.at ("plugin").get<std::string> ();

  auto report = dispatch (
    {
      "plugin", "get"
  },
    { { "plugin", pending_uuid } });
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);
  EXPECT_NE (report.message.find ("is in no plugin group"), std::string::npos);

  report = dispatch (
    {
      "plugin", "get"
  },
    { { "plugin", "00000000-0000-0000-0000-000000000001" } });
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);

  plugin_factory_->finish_next ();
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (environment_->jobs (), added.job->id));
}

// modulator.list lists the modulators that belong to no track, with
// their UUIDs and their names; a session without the rack refuses
TEST_F (OperationsTest, ModulatorListListsTheModulatorsOfNoTrack)
{
  auto report = dispatch ({ "modulator", "list" });
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unavailable);

  use_plugin_factory ();
  install_plugin (*plugin_catalog_, PluginKind::Modulator, "test.modulator");
  report = dispatch ({ "modulator", "list" });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (report.result.at ("modulators"), nlohmann::json::array ());

  const auto first = add_plugin ("test.modulator");
  const auto second = add_plugin ("test.modulator");
  // a modulator of a track stays out of the list
  const auto bus_uuid = add_audio_bus ();
  add_plugin ("test.modulator", bus_uuid);
  report = dispatch ({ "modulator", "list" });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (
    report.result.at ("modulators"),
    (nlohmann::json::array (
      {
        nlohmann::json{ { "uuid", first },  { "name", "test.modulator" } },
        nlohmann::json{ { "uuid", second }, { "name", "test.modulator" } }
  })));
}

// plugin.remove removes plugins of several groups in one undo step,
// and one undo puts each plugin back at its position
TEST_F (OperationsTest, PluginRemoveRemovesThePluginsInOneUndoStep)
{
  use_plugin_factory ();
  install_plugin (*plugin_catalog_, PluginKind::Effect, "test.effect");
  install_plugin (*plugin_catalog_, PluginKind::Modulator, "test.modulator");
  const auto bus_uuid = add_audio_bus ();
  const auto first = add_plugin ("test.effect", bus_uuid);
  const auto second = add_plugin ("test.effect", bus_uuid);
  const auto third = add_plugin ("test.effect", bus_uuid);
  const auto modulator = add_plugin ("test.modulator", bus_uuid);
  auto *     track = environment_->find_track (*parse_uuid (bus_uuid));
  ASSERT_NE (track, nullptr);
  const auto undo_count = undo_stack_->count ();

  const auto report = dispatch (
    { "plugin", "remove" }, plugins_arg ({ first, third, modulator }));
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (
    report.result.at ("plugins"),
    (nlohmann::json::array ({ first, third, modulator })));
  EXPECT_EQ (
    plugin_uuids_of (*track->channel ()->inserts ()),
    (std::vector<std::string>{ second }));
  EXPECT_EQ (track->modulators ()->rowCount (), 0);
  EXPECT_EQ (
    report.command_texts, (std::vector<std::string>{ "Remove 3 Plugin(s)" }));
  ASSERT_EQ (report.affected_objects.size (), 3);
  EXPECT_EQ (undo_stack_->count (), undo_count + 1);

  // one undo puts each plugin back at its position
  ASSERT_TRUE (dispatch ({ "history", "undo" }).applied ());
  EXPECT_EQ (
    plugin_uuids_of (*track->channel ()->inserts ()),
    (std::vector<std::string>{ first, second, third }));
  EXPECT_EQ (
    plugin_uuids_of (*track->modulators ()),
    (std::vector<std::string>{ modulator }));
  ASSERT_TRUE (dispatch ({ "history", "redo" }).applied ());
  EXPECT_EQ (
    plugin_uuids_of (*track->channel ()->inserts ()),
    (std::vector<std::string>{ second }));
  EXPECT_EQ (track->modulators ()->rowCount (), 0);
}

// A plugin that is in no group, a plugin that is named twice and an
// unknown UUID are refused, and nothing is removed
TEST_F (OperationsTest, PluginRemoveRefusesWhatItCannotRemove)
{
  use_plugin_factory ();
  install_plugin (*plugin_catalog_, PluginKind::Effect, "test.effect");
  plugin_factory_->add_ladspa_plugin ("test.slow");
  const auto bus_uuid = add_audio_bus ();
  const auto effect = add_plugin ("test.effect", bus_uuid);
  const auto added =
    dispatch ({ "plugin", "add" }, ladspa_plugin_add_args ("test.slow"));
  ASSERT_TRUE (added.applied ()) << added.message;
  const auto pending_uuid = added.result.at ("plugin").get<std::string> ();
  const auto undo_count = undo_stack_->count ();

  auto report =
    dispatch ({ "plugin", "remove" }, plugins_arg ({ pending_uuid }));
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);
  EXPECT_NE (report.message.find ("is in no plugin group"), std::string::npos);

  report = dispatch ({ "plugin", "remove" }, plugins_arg ({ effect, effect }));
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (report.message.find ("is named twice"), std::string::npos);

  report = dispatch (
    { "plugin", "remove" },
    plugins_arg ({ "00000000-0000-0000-0000-000000000001" }));
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);

  auto * track = environment_->find_track (*parse_uuid (bus_uuid));
  ASSERT_NE (track, nullptr);
  EXPECT_EQ (
    plugin_uuids_of (*track->channel ()->inserts ()),
    (std::vector<std::string>{ effect }));
  EXPECT_EQ (undo_stack_->count (), undo_count);

  plugin_factory_->finish_next ();
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (environment_->jobs (), added.job->id));
}

// plugin.move moves plugins to another track, to another position of
// their group and to the rack of the modulators that belong to no
// track, each move being one undo step
TEST_F (OperationsTest, PluginMoveMovesPluginsToAnotherGroupOrPosition)
{
  use_plugin_factory ();
  install_plugin (*plugin_catalog_, PluginKind::Effect, "test.effect");
  install_plugin (*plugin_catalog_, PluginKind::Modulator, "test.modulator");
  const auto first_bus = add_audio_bus ();
  const auto second_bus = add_audio_bus ();
  const auto a = add_plugin ("test.effect", first_bus);
  const auto b = add_plugin ("test.effect", first_bus);
  const auto c = add_plugin ("test.effect", first_bus);
  const auto modulator = add_plugin ("test.modulator", first_bus);
  auto *     first_track = environment_->find_track (*parse_uuid (first_bus));
  auto *     second_track = environment_->find_track (*parse_uuid (second_bus));
  ASSERT_NE (first_track, nullptr);
  ASSERT_NE (second_track, nullptr);
  const auto first_inserts =
    plugin_uuids_of (*first_track->channel ()->inserts ());
  const auto undo_count = undo_stack_->count ();

  // to another track
  auto report = dispatch (
    { "plugin", "move" }, plugin_move_args ({ a }, second_bus, "inserts"));
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (report.result.at ("plugins"), (nlohmann::json::array ({ a })));
  EXPECT_EQ (report.result.at ("track"), second_bus);
  EXPECT_EQ (report.result.at ("group"), "inserts");
  EXPECT_EQ (
    plugin_uuids_of (*first_track->channel ()->inserts ()),
    (std::vector<std::string>{ b, c }));
  EXPECT_EQ (
    plugin_uuids_of (*second_track->channel ()->inserts ()),
    (std::vector<std::string>{ a }));
  EXPECT_EQ (report.command_texts, (std::vector<std::string>{ "Move Plugin" }));
  ASSERT_EQ (report.affected_objects.size (), 1);
  EXPECT_EQ (report.affected_objects[0].uuid, a);
  EXPECT_EQ (report.affected_objects[0].kind, "plugin");
  EXPECT_EQ (undo_stack_->count (), undo_count + 1);

  // to another position of the same group
  report = dispatch (
    {
      "plugin", "move"
  },
    plugin_move_args ({ c }, first_bus, "inserts", { { "index", 0 } }));
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (
    plugin_uuids_of (*first_track->channel ()->inserts ()),
    (std::vector<std::string>{ c, b }));

  // two plugins at a given position of another track; they keep the
  // order of their group
  report = dispatch (
    {
      "plugin", "move"
  },
    plugin_move_args ({ b, c }, second_bus, "inserts", { { "index", 1 } }));
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (
    plugin_uuids_of (*second_track->channel ()->inserts ()),
    (std::vector<std::string>{ a, c, b }));
  EXPECT_EQ (first_track->channel ()->inserts ()->rowCount (), 0);
  EXPECT_EQ (
    report.command_texts, (std::vector<std::string>{ "Move 2 Plugin(s)" }));

  // to the rack of the modulators that belong to no track
  report = dispatch (
    { "plugin", "move" }, plugin_move_args ({ modulator }, "", "modulators"));
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_TRUE (report.result.at ("track").is_null ());
  EXPECT_EQ (first_track->modulators ()->rowCount (), 0);
  EXPECT_EQ (
    plugin_uuids_of (*global_modulators_),
    (std::vector<std::string>{ modulator }));

  // one undo each puts the plugins back
  ASSERT_TRUE (dispatch ({ "history", "undo" }).applied ());
  EXPECT_EQ (
    plugin_uuids_of (*first_track->modulators ()),
    (std::vector<std::string>{ modulator }));
  ASSERT_TRUE (dispatch ({ "history", "undo" }).applied ());
  ASSERT_TRUE (dispatch ({ "history", "undo" }).applied ());
  ASSERT_TRUE (dispatch ({ "history", "undo" }).applied ());
  EXPECT_EQ (
    plugin_uuids_of (*first_track->channel ()->inserts ()), first_inserts);
  EXPECT_EQ (second_track->channel ()->inserts ()->rowCount (), 0);
  // the four moves are the steps a redo takes
  EXPECT_EQ (undo_stack_->count (), undo_count + 4);
}

// plugin.move refuses a plugin that the target cannot take: a group of
// another kind, a track without the target group, an instrument group
// that holds one and a position past the end
TEST_F (OperationsTest, PluginMoveRefusesWhatTheTargetCannotTake)
{
  use_plugin_factory ();
  install_plugin (*plugin_catalog_, PluginKind::Effect, "test.effect");
  install_plugin (*plugin_catalog_, PluginKind::Instrument, "test.instrument");
  const auto bus_uuid = add_audio_bus ();
  const auto midi_bus_uuid =
    dispatch (
      {
        "track", "add"
  },
      { { "type", "MidiBus" } })
      .result.at ("track")
      .get<std::string> ();
  const auto effect = add_plugin ("test.effect", bus_uuid);
  const auto first_instrument = add_plugin ("test.instrument");
  const auto second_instrument = add_plugin ("test.instrument");
  auto *     bus = environment_->find_track (*parse_uuid (bus_uuid));
  auto *     midi_bus = environment_->find_track (*parse_uuid (midi_bus_uuid));
  auto *     marker_track = environment_->singleton_tracks ().markerTrack ();
  ASSERT_NE (bus, nullptr);
  ASSERT_NE (midi_bus, nullptr);
  ASSERT_NE (marker_track, nullptr);
  const auto marker_uuid = uuid_to_string (*marker_track);
  const auto undo_count = undo_stack_->count ();
  const auto refuse_move =
    [&] (nlohmann::json args, utils::RefusalKind kind, std::string_view part) {
      const auto refused_report =
        dispatch ({ "plugin", "move" }, std::move (args));
      EXPECT_FALSE (refused_report.applied ()) << refused_report.message;
      EXPECT_EQ (refused_report.refusal_kind, kind) << refused_report.message;
      EXPECT_NE (refused_report.message.find (part), std::string::npos)
        << refused_report.message;
    };
  const auto second_track_uuid =
    dispatch (
      {
        "plugin", "get"
  },
      { { "plugin", second_instrument } })
      .result.at ("track")
      .get<std::string> ();

  // a MIDI effect group takes no audio effect
  refuse_move (
    plugin_move_args ({ effect }, midi_bus_uuid, "midi_fx"),
    utils::RefusalKind::Unsupported,
    "cannot join the midi_fx group, which takes MIDI effects");
  // a track without a channel has no inserts
  refuse_move (
    plugin_move_args ({ effect }, marker_uuid, "inserts"),
    utils::RefusalKind::Unsupported, "cannot host plugins of the inserts kind");
  // an instrument group holds one plugin
  refuse_move (
    plugin_move_args ({ first_instrument }, second_track_uuid, "instrument"),
    utils::RefusalKind::Unsupported, "an instrument group holds one plugin");
  // without a track, the rack of the modulators of no track is the target
  refuse_move (
    plugin_move_args ({ effect }, "", "inserts"),
    utils::RefusalKind::Unsupported, "which takes modulators only");
  // a group that does not exist
  refuse_move (
    plugin_move_args ({ effect }, bus_uuid, "middle"),
    utils::RefusalKind::InvalidParameter, {});
  // a position past the end of the group
  refuse_move (
    plugin_move_args (
      {
        effect
  },
      bus_uuid, "inserts", { { "index", 2 } }),
    utils::RefusalKind::OutOfRange, "index must be at most 1");
  // a plugin that is named twice
  refuse_move (
    plugin_move_args ({ effect, effect }, bus_uuid, "inserts"),
    utils::RefusalKind::InvalidParameter, "is named twice");
  // an unknown UUID
  refuse_move (
    plugin_move_args (
      { "00000000-0000-0000-0000-000000000001" }, bus_uuid, "inserts"),
    utils::RefusalKind::NotFound, {});

  EXPECT_EQ (
    plugin_uuids_of (*bus->channel ()->inserts ()),
    (std::vector<std::string>{ effect }));
  EXPECT_EQ (undo_stack_->count (), undo_count);
}
// plugin.add refuses an instrument for the instrument group of a track
// that holds one, before anything is instantiated
TEST_F (OperationsTest, PluginAddRefusesASecondInstrumentForATrack)
{
  use_plugin_factory ();
  install_plugin (*plugin_catalog_, PluginKind::Instrument, "test.instrument");
  const auto first = add_plugin ("test.instrument");
  const auto track_uuid =
    dispatch (
      {
        "plugin", "get"
  },
      { { "plugin", first } })
      .result.at ("track")
      .get<std::string> ();
  const auto undo_count = undo_stack_->count ();

  const auto report = dispatch (
    {
      "plugin", "add"
  },
    { { "descriptor",
        { { "protocol", "Internal" }, { "unique_id", "test.instrument" } } },
      { "track", track_uuid } });
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  EXPECT_NE (
    report.message.find ("an instrument group holds one plugin"),
    std::string::npos)
    << report.message;
  EXPECT_EQ (undo_stack_->count (), undo_count);
  EXPECT_FALSE (report.job.has_value ());
}

// plugin.replace puts the new plugin at the position of the old one in
// one undo step, and one undo brings the old plugin back
TEST_F (OperationsTest, PluginReplacePutsTheNewPluginAtThePositionOfTheOldOne)
{
  use_plugin_factory ();
  install_plugin (*plugin_catalog_, PluginKind::Effect, "test.a");
  install_plugin (*plugin_catalog_, PluginKind::Effect, "test.b");
  install_plugin (*plugin_catalog_, PluginKind::Effect, "test.c");
  install_plugin (*plugin_catalog_, PluginKind::Effect, "test.d");
  const auto bus_uuid = add_audio_bus ();
  const auto a = add_plugin ("test.a", bus_uuid);
  const auto b = add_plugin ("test.b", bus_uuid);
  const auto c = add_plugin ("test.c", bus_uuid);
  auto *     track = environment_->find_track (*parse_uuid (bus_uuid));
  ASSERT_NE (track, nullptr);
  const auto undo_count = undo_stack_->count ();

  const auto report =
    dispatch ({ "plugin", "replace" }, plugin_replace_args (b, "test.d"));
  ASSERT_TRUE (report.applied ()) << report.message;
  // a bundled plugin instantiates in the call, so there is no job
  EXPECT_FALSE (report.job.has_value ());
  const auto d = report.result.at ("plugin").get<std::string> ();
  EXPECT_NE (d, b);
  EXPECT_EQ (report.result.at ("replaced"), b);
  EXPECT_EQ (report.result.at ("track"), bus_uuid);
  EXPECT_EQ (report.result.at ("group"), "inserts");
  EXPECT_EQ (report.result.at ("index"), 1);
  EXPECT_EQ (
    plugin_uuids_of (*track->channel ()->inserts ()),
    (std::vector<std::string>{ a, d, c }));
  EXPECT_EQ (
    plugin_names_in (*track->channel ()->inserts ()),
    (std::vector<std::string>{ "test.a", "test.d", "test.c" }));
  EXPECT_EQ (
    report.command_texts,
    (std::vector<std::string>{ "Remove Plugin", "Add Plugin" }));
  ASSERT_EQ (report.affected_objects.size (), 2);
  EXPECT_EQ (undo_stack_->count (), undo_count + 1);
  EXPECT_EQ (undo_stack_->text (undo_count), QStringLiteral ("Replace test.b"));

  // one undo brings the old plugin back at its position
  ASSERT_TRUE (dispatch ({ "history", "undo" }).applied ());
  EXPECT_EQ (
    plugin_uuids_of (*track->channel ()->inserts ()),
    (std::vector<std::string>{ a, b, c }));
  ASSERT_TRUE (dispatch ({ "history", "redo" }).applied ());
  EXPECT_EQ (
    plugin_uuids_of (*track->channel ()->inserts ()),
    (std::vector<std::string>{ a, d, c }));
}

// plugin.replace refuses a plugin of another kind, a plugin that is
// not installed, an unknown plugin and a plugin that is in no group
TEST_F (OperationsTest, PluginReplaceRefusesWhatItCannotReplace)
{
  use_plugin_factory ();
  install_plugin (*plugin_catalog_, PluginKind::Effect, "test.effect");
  install_plugin (*plugin_catalog_, PluginKind::Instrument, "test.instrument");
  plugin_factory_->add_ladspa_plugin ("test.slow");
  const auto bus_uuid = add_audio_bus ();
  const auto effect = add_plugin ("test.effect", bus_uuid);
  const auto added =
    dispatch ({ "plugin", "add" }, ladspa_plugin_add_args ("test.slow"));
  ASSERT_TRUE (added.applied ()) << added.message;
  const auto pending_uuid = added.result.at ("plugin").get<std::string> ();
  const auto undo_count = undo_stack_->count ();
  const auto refuse_replace = [&] (nlohmann::json args) {
    const auto report = dispatch ({ "plugin", "replace" }, std::move (args));
    EXPECT_TRUE (report.refused ()) << report.message;
    return report;
  };

  // a plugin of another kind
  auto report = refuse_replace (plugin_replace_args (effect, "test.instrument"));
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  EXPECT_NE (
    report.message.find (
      "the plugin 'test.instrument' cannot replace the plugin 'test.effect': "
      "the inserts group takes audio effects"),
    std::string::npos)
    << report.message;

  // a plugin that is not installed
  report = refuse_replace (plugin_replace_args (effect, "test.missing"));
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);

  // an unknown plugin
  report = refuse_replace (plugin_replace_args (
    "00000000-0000-0000-0000-000000000001", "test.effect"));
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);

  // a plugin that is in no group
  report = refuse_replace (plugin_replace_args (pending_uuid, "test.effect"));
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);
  EXPECT_NE (report.message.find ("is in no plugin group"), std::string::npos);

  auto * track = environment_->find_track (*parse_uuid (bus_uuid));
  ASSERT_NE (track, nullptr);
  EXPECT_EQ (
    plugin_uuids_of (*track->channel ()->inserts ()),
    (std::vector<std::string>{ effect }));
  EXPECT_EQ (undo_stack_->count (), undo_count);

  plugin_factory_->finish_next ();
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (environment_->jobs (), added.job->id));
}

// A replacement by a plugin that a JUCE format hosts is a job: the new
// plugin takes the position of the old one when its instantiation
// ended, and one undo brings the old plugin back
TEST_F (
  OperationsTest,
  PluginReplaceOfAPluginThatInstantiatesLaterTakesThePositionWhenTheJobEnded)
{
  use_plugin_factory ();
  install_plugin (*plugin_catalog_, PluginKind::Effect, "test.a");
  install_plugin (*plugin_catalog_, PluginKind::Effect, "test.b");
  plugin_factory_->add_ladspa_plugin ("test.slow");
  const auto bus_uuid = add_audio_bus ();
  const auto a = add_plugin ("test.a", bus_uuid);
  const auto b = add_plugin ("test.b", bus_uuid);
  auto *     track = environment_->find_track (*parse_uuid (bus_uuid));
  ASSERT_NE (track, nullptr);
  const auto undo_count = undo_stack_->count ();
  const auto replace_args = nlohmann::json{
    { "plugin",     b                            },
    { "descriptor",
     { { "protocol", "LADSPA" },
        { "unique_id", "9123" },
        { "path_or_id", "/plugins/test.slow" } } }
  };

  const auto report = dispatch ({ "plugin", "replace" }, replace_args);
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (report.job.has_value ());
  EXPECT_EQ (plugin_factory_->pending_count (), 1u);
  // the old plugin stays in its group while the new one instantiates
  EXPECT_EQ (
    plugin_uuids_of (*track->channel ()->inserts ()),
    (std::vector<std::string>{ a, b }));

  plugin_factory_->finish_next ();
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (environment_->jobs (), report.job->id));

  const auto job = environment_->jobs ().find (report.job->id);
  ASSERT_TRUE (job.has_value ());
  EXPECT_EQ (job->state, JobState::Succeeded);
  const auto ended = environment_->jobs ().report_of (report.job->id);
  ASSERT_TRUE (ended.has_value ());
  ASSERT_TRUE (ended->applied ()) << ended->message;
  const auto slow_uuid = ended->result.at ("plugin").get<std::string> ();
  EXPECT_EQ (ended->result.at ("replaced"), b);
  EXPECT_EQ (ended->result.at ("track"), bus_uuid);
  EXPECT_EQ (ended->result.at ("group"), "inserts");
  EXPECT_EQ (ended->result.at ("index"), 1);
  EXPECT_EQ (report.result.at ("plugin"), slow_uuid);
  EXPECT_EQ (report.result.at ("replaced"), b);
  EXPECT_EQ (
    plugin_uuids_of (*track->channel ()->inserts ()),
    (std::vector<std::string>{ a, slow_uuid }));
  EXPECT_EQ (
    ended->command_texts,
    (std::vector<std::string>{ "Remove Plugin", "Add Plugin" }));
  EXPECT_EQ (undo_stack_->count (), undo_count + 1);

  ASSERT_TRUE (dispatch ({ "history", "undo" }).applied ());
  EXPECT_EQ (
    plugin_uuids_of (*track->channel ()->inserts ()),
    (std::vector<std::string>{ a, b }));
}

// A replacement whose instantiation fails fails the job and leaves the
// old plugin in its group
TEST_F (
  OperationsTest,
  PluginReplaceWhoseInstantiationFailsLeavesTheOldPluginInPlace)
{
  use_plugin_factory ();
  install_plugin (*plugin_catalog_, PluginKind::Effect, "test.a");
  plugin_factory_->add_ladspa_plugin ("test.slow");
  const auto bus_uuid = add_audio_bus ();
  const auto a = add_plugin ("test.a", bus_uuid);
  const auto undo_count = undo_stack_->count ();

  const auto report = dispatch (
    {
      "plugin", "replace"
  },
    nlohmann::json{
      { "plugin", a },
      { "descriptor",
        { { "protocol", "LADSPA" },
          { "unique_id", "9123" },
          { "path_or_id", "/plugins/test.slow" } } } });
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_TRUE (report.job.has_value ());
  plugin_factory_->fail_next ("the format could not load the plugin");
  ASSERT_TRUE (
    test_helpers::wait_for_job_end (environment_->jobs (), report.job->id));

  const auto job = environment_->jobs ().find (report.job->id);
  ASSERT_TRUE (job.has_value ());
  EXPECT_EQ (job->state, JobState::Failed);
  EXPECT_EQ (
    job->error,
    "the plugin 'test.slow' failed to instantiate: the format could not load "
    "the plugin");
  auto * track = environment_->find_track (*parse_uuid (bus_uuid));
  ASSERT_NE (track, nullptr);
  EXPECT_EQ (
    plugin_uuids_of (*track->channel ()->inserts ()),
    (std::vector<std::string>{ a }));
  EXPECT_EQ (undo_stack_->count (), undo_count);
}

// A session without a clipboard refuses plugin.copy, plugin.cut,
// plugin.paste and plugin.duplicate with Unavailable
TEST_F (OperationsTest, PluginClipboardOperationsRefuseWithoutAClipboard)
{
  use_plugin_factory ();
  install_plugin (*plugin_catalog_, PluginKind::Effect, "test.effect");
  const auto bus_uuid = add_audio_bus ();
  const auto effect = add_plugin ("test.effect", bus_uuid);
  const auto undo_count = undo_stack_->count ();
  const auto refused_by = [&] (OperationId id, nlohmann::json args) {
    const auto report = dispatch (std::move (id), std::move (args));
    EXPECT_TRUE (report.refused ()) << report.message;
    EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unavailable)
      << report.message;
    return report;
  };

  refused_by ({ "plugin", "copy" }, plugins_arg ({ effect }));
  refused_by ({ "plugin", "cut" }, plugins_arg ({ effect }));
  refused_by ({ "plugin", "paste" }, target_args (bus_uuid, "inserts"));
  const auto duplicated =
    refused_by ({ "plugin", "duplicate" }, plugins_arg ({ effect }));
  EXPECT_NE (
    duplicated.message.find ("cannot import plugins"), std::string::npos);
  EXPECT_EQ (undo_stack_->count (), undo_count);
}

// ============================================================================
// track.move, track.remove, track.remove_lane and the bulk resets
// ============================================================================

// Moving a track moves it to the requested position and one undo
// restores the order
TEST_F (OperationsTest, TrackMoveReordersAndUndoes)
{
  auto *     a = add_audio_track_directly ();
  auto *     b = add_audio_track_directly ();
  auto *     c = add_audio_track_directly ();
  const auto track_count = track_collection_->track_count ();
  const auto undo_count = undo_stack_->count ();

  const auto report = dispatch (
    {
      "track", "move"
  },
    nlohmann::json{
      { "tracks", { uuid_of (*a) } },
      { "target_position", track_count },
      { "target_folder", nullptr } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (track_collection_->get_track_index (b->get_uuid ()), 3);
  EXPECT_EQ (track_collection_->get_track_index (c->get_uuid ()), 4);
  EXPECT_EQ (track_collection_->get_track_index (a->get_uuid ()), 5);
  ASSERT_EQ (report.result.at ("tracks").size (), 1u);
  EXPECT_EQ (report.result.at ("tracks").at (0), uuid_of (*a));
  EXPECT_EQ (undo_stack_->count (), undo_count + 1);
  EXPECT_EQ (undo_stack_->text (undo_count), "Move Tracks");

  undo_stack_->undo ();
  EXPECT_EQ (track_collection_->get_track_index (a->get_uuid ()), 3);
  EXPECT_EQ (track_collection_->get_track_index (b->get_uuid ()), 4);
  EXPECT_EQ (track_collection_->get_track_index (c->get_uuid ()), 5);

  undo_stack_->redo ();
  EXPECT_EQ (track_collection_->get_track_index (a->get_uuid ()), 5);
}

// A foldable track brings its descendants, and a target position inside
// an expanded folder nests the moved tracks in it
TEST_F (OperationsTest, TrackMoveBringsDescendantsAndNestsInFolders)
{
  auto folder_ref =
    track_factory_->create_empty_track<structure::tracks::FolderTrack> ();
  auto * folder = folder_ref.get ();
  track_collection_->add_track (folder_ref);
  auto * child = add_audio_track_directly ();
  auto * loose = add_audio_track_directly ();
  track_collection_->set_folder_parent (child->get_uuid (), folder->get_uuid ());
  track_collection_->set_track_expanded (folder->get_uuid (), true);

  const auto report = dispatch (
    {
      "track", "move"
  },
    nlohmann::json{
      { "tracks", { uuid_of (*folder) } },
      { "target_position", track_collection_->track_count () },
      { "target_folder", nullptr } });
  ASSERT_TRUE (report.applied ()) << report.message;
  ASSERT_EQ (report.result.at ("tracks").size (), 2u);
  EXPECT_EQ (report.result.at ("tracks").at (0), uuid_of (*folder));
  EXPECT_EQ (report.result.at ("tracks").at (1), uuid_of (*child));
  EXPECT_EQ (track_collection_->get_track_index (loose->get_uuid ()), 3);
  EXPECT_EQ (track_collection_->get_track_index (folder->get_uuid ()), 4);
  EXPECT_EQ (track_collection_->get_track_index (child->get_uuid ()), 5);
  ASSERT_TRUE (
    track_collection_->get_folder_parent (child->get_uuid ()).has_value ());
  EXPECT_EQ (
    track_collection_->get_folder_parent (child->get_uuid ()).value (),
    folder->get_uuid ());

  // dropping the loose track inside the expanded folder nests it
  const auto nest = dispatch (
    {
      "track", "move"
  },
    nlohmann::json{
      { "tracks", { uuid_of (*loose) } },
      { "target_position", 5 },
      { "target_folder", nullptr } });
  ASSERT_TRUE (nest.applied ()) << nest.message;
  ASSERT_TRUE (
    track_collection_->get_folder_parent (loose->get_uuid ()).has_value ());
  EXPECT_EQ (
    track_collection_->get_folder_parent (loose->get_uuid ()).value (),
    folder->get_uuid ());

  // track.get reports the folder parent
  const auto described = dispatch (
    {
      "track", "get"
  },
    nlohmann::json{ { "track", uuid_of (*loose) } });
  ASSERT_TRUE (described.applied ()) << described.message;
  EXPECT_EQ (
    described.result.at ("track").at ("folder_parent").get<std::string> (),
    uuid_of (*folder));
}

// track.move refuses a duplicate track, a position past the end and a
// target folder that is not a folder
TEST_F (OperationsTest, TrackMoveRefusesInvalidInput)
{
  auto *     track = add_audio_track_directly ();
  const auto undo_count = undo_stack_->count ();

  auto report = dispatch (
    {
      "track", "move"
  },
    nlohmann::json{
      { "tracks", { uuid_of (*track), uuid_of (*track) } },
      { "target_position", 0 } });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);

  report = dispatch (
    {
      "track", "move"
  },
    nlohmann::json{
      { "tracks", { uuid_of (*track) } },
      { "target_position", track_collection_->track_count () + 1 } });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);

  report = dispatch (
    {
      "track", "move"
  },
    nlohmann::json{
      { "tracks", { uuid_of (*track) } },
      { "target_position", 3 },
      { "target_folder", uuid_of (*track) } });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unsupported);
  EXPECT_EQ (undo_stack_->count (), undo_count);
}

// Removing a folder removes its descendants in one undo step, and
// removing a singleton or a duplicate track is refused
TEST_F (OperationsTest, TrackRemoveRemovesDescendantsAndUndoes)
{
  auto folder_ref =
    track_factory_->create_empty_track<structure::tracks::FolderTrack> ();
  auto * folder = folder_ref.get ();
  track_collection_->add_track (folder_ref);
  auto * child = add_audio_track_directly ();
  track_collection_->set_folder_parent (child->get_uuid (), folder->get_uuid ());
  const auto undo_count = undo_stack_->count ();

  auto report = dispatch (
    {
      "track", "remove"
  },
    nlohmann::json{ { "tracks", { uuid_of (*folder) } } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_FALSE (track_collection_->contains (folder->get_uuid ()));
  EXPECT_FALSE (track_collection_->contains (child->get_uuid ()));
  ASSERT_EQ (report.result.at ("tracks").size (), 2u);
  EXPECT_EQ (undo_stack_->count (), undo_count + 1);

  undo_stack_->undo ();
  EXPECT_TRUE (track_collection_->contains (folder->get_uuid ()));
  EXPECT_TRUE (track_collection_->contains (child->get_uuid ()));
  ASSERT_TRUE (
    track_collection_->get_folder_parent (child->get_uuid ()).has_value ());
  EXPECT_EQ (
    track_collection_->get_folder_parent (child->get_uuid ()).value (),
    folder->get_uuid ());

  const auto refused_singleton = dispatch (
    {
      "track", "remove"
  },
    nlohmann::json{
      { "tracks", { uuid_of (*singleton_tracks_->markerTrack ()) } } });
  ASSERT_TRUE (refused_singleton.refused ());
  EXPECT_EQ (refused_singleton.refusal_kind, utils::RefusalKind::Unsupported);

  const auto refused_duplicate = dispatch (
    {
      "track", "remove"
  },
    nlohmann::json{ { "tracks", { uuid_of (*folder), uuid_of (*folder) } } });
  ASSERT_TRUE (refused_duplicate.refused ());
  EXPECT_EQ (
    refused_duplicate.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_EQ (undo_stack_->count (), undo_count + 1);
}

// Deleting a lane removes it, undo puts the same lane back, and the
// track's last lane cannot be deleted
TEST_F (OperationsTest, TrackRemoveLaneDeletesAndUndoes)
{
  const auto keep_only_first_lane = [] (structure::tracks::Track &track) {
    auto *     lanes = track.lanes ();
    const auto count = lanes->size ();
    for (
      const auto idx :
      std::views::iota (size_t{ 1 }, count) | std::views::reverse)
      {
        lanes->removeLane (idx);
      }
    EXPECT_EQ (lanes->size (), 1u);
  };

  auto * track = add_audio_track_directly ();
  keep_only_first_lane (*track);
  auto *     lanes = track->lanes ();
  auto *     second_lane = lanes->addLane ();
  const auto undo_count = undo_stack_->count ();

  const auto report = dispatch (
    {
      "track", "remove_lane"
  },
    nlohmann::json{ { "lane", uuid_to_string (*second_lane) } });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (lanes->size (), 1u);
  EXPECT_EQ (report.result.at ("lane"), uuid_to_string (*second_lane));
  EXPECT_EQ (report.result.at ("track"), uuid_of (*track));
  ASSERT_EQ (report.affected_objects.size (), 2u);
  EXPECT_EQ (undo_stack_->count (), undo_count + 1);
  EXPECT_EQ (undo_stack_->text (undo_count), "Delete Lane");

  undo_stack_->undo ();
  EXPECT_EQ (lanes->size (), 2u);
  EXPECT_EQ (lanes->at (1), second_lane);

  auto * single_lane_track = add_audio_track_directly ();
  keep_only_first_lane (*single_lane_track);
  const auto refused = dispatch (
    {
      "track", "remove_lane"
  },
    nlohmann::json{
      { "lane",
        uuid_to_string (*single_lane_track->lanes ()->getFirstLane ()) } });
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::InvalidState);
  EXPECT_EQ (lanes->size (), 2u);
  EXPECT_EQ (single_lane_track->lanes ()->size (), 1u);
}

// The bulk resets clear one fader toggle on every track in one undo
// step, report the changed parameters, and do nothing when no track has
// the toggle set
TEST_F (OperationsTest, TrackBulkResetsClearOneToggleAndUndo)
{
  const auto first_bus = add_audio_bus ();
  const auto second_bus = add_audio_bus ();
  auto *     first = environment_->find_track (*parse_uuid (first_bus));
  auto *     second = environment_->find_track (*parse_uuid (second_bus));
  ASSERT_NE (first, nullptr);
  ASSERT_NE (second, nullptr);
  first->channel ()->fader ()->get_solo_param ().setBaseValue (1.f);
  second->channel ()->fader ()->get_solo_param ().setBaseValue (1.f);
  first->channel ()->fader ()->get_mute_param ().setBaseValue (1.f);
  first->channel ()->fader ()->get_listen_param ().setBaseValue (1.f);
  const auto undo_count = undo_stack_->count ();

  const auto report = dispatch ({ "track", "unsolo_all" });
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_EQ (track_collection_->numSoloedTracks (), 0);
  EXPECT_EQ (track_collection_->numMutedTracks (), 1);
  EXPECT_EQ (track_collection_->numListenedTracks (), 1);
  ASSERT_EQ (report.result.at ("parameters").size (), 2u);
  EXPECT_EQ (report.affected_objects.size (), 2u);
  EXPECT_EQ (undo_stack_->count (), undo_count + 1);
  EXPECT_EQ (undo_stack_->text (undo_count), "Unsolo All Tracks");

  undo_stack_->undo ();
  EXPECT_EQ (track_collection_->numSoloedTracks (), 2);
  undo_stack_->redo ();
  EXPECT_EQ (track_collection_->numSoloedTracks (), 0);

  // no soloed track: the operation applies without a command
  const auto noop = dispatch ({ "track", "unsolo_all" });
  ASSERT_TRUE (noop.applied ()) << noop.message;
  EXPECT_TRUE (noop.result.at ("parameters").empty ());
  EXPECT_EQ (undo_stack_->count (), undo_count + 1);

  const auto unmuted = dispatch ({ "track", "unmute_all" });
  ASSERT_TRUE (unmuted.applied ()) << unmuted.message;
  EXPECT_EQ (track_collection_->numMutedTracks (), 0);
  const auto unlistened = dispatch ({ "track", "unlisten_all" });
  ASSERT_TRUE (unlistened.applied ()) << unlistened.message;
  EXPECT_EQ (track_collection_->numListenedTracks (), 0);
}

// A session without a clipboard refuses track.copy, track.cut,
// track.paste and track.duplicate with Unavailable
TEST_F (OperationsTest, TrackClipboardOperationsRefuseWithoutAClipboard)
{
  auto *     track = add_audio_track_directly ();
  const auto undo_count = undo_stack_->count ();
  const auto tracks_arg = nlohmann::json{
    { "tracks", { uuid_of (*track) } }
  };
  const auto refused_by = [&] (OperationId id, nlohmann::json args) {
    const auto report = dispatch (std::move (id), std::move (args));
    EXPECT_TRUE (report.refused ()) << report.message;
    EXPECT_EQ (report.refusal_kind, utils::RefusalKind::Unavailable)
      << report.message;
  };

  refused_by ({ "track", "copy" }, tracks_arg);
  refused_by ({ "track", "cut" }, tracks_arg);
  refused_by ({ "track", "paste" }, nlohmann::json::object ());
  refused_by ({ "track", "duplicate" }, tracks_arg);
  EXPECT_EQ (undo_stack_->count (), undo_count);
}

// track.get lists the fader parameters of a track and null for a track
// without a channel
TEST_F (OperationsTest, TrackGetListsFaderParameters)
{
  auto *     bus = add_audio_track_directly ();
  const auto described = dispatch (
    {
      "track", "get"
  },
    nlohmann::json{ { "track", uuid_of (*bus) } });
  ASSERT_TRUE (described.applied ()) << described.message;
  const auto &parameters = described.result.at ("fader_parameters");
  ASSERT_TRUE (parameters.is_object ());
  EXPECT_EQ (
    parameters.at ("solo").get<std::string> (),
    uuid_to_string (bus->channel ()->fader ()->get_solo_param ()));
  EXPECT_EQ (
    parameters.at ("mute").get<std::string> (),
    uuid_to_string (bus->channel ()->fader ()->get_mute_param ()));
  EXPECT_EQ (
    parameters.at ("listen").get<std::string> (),
    uuid_to_string (bus->channel ()->fader ()->get_listen_param ()));

  const auto marker = dispatch (
    {
      "track", "get"
  },
    nlohmann::json{ { "track", uuid_of (*singleton_tracks_->markerTrack ()) } });
  ASSERT_TRUE (marker.applied ()) << marker.message;
  EXPECT_TRUE (marker.result.at ("fader_parameters").is_null ());
}

// ============================================================================
// Property edits: tempo.set_base_bpm, tempo.set_base_time_signature,
// tempo.set_tempo, tempo.set_curve, tempo.set_time_signature,
// scale.set, clip.set_fade_curve, automation.set_curve
// ============================================================================

namespace
{

/** The curve options of the fade @p fade_in of @p clip. */
dsp::CurveOptionsQmlAdapter &
fade_opts (structure::arrangement::AudioClip &clip, bool fade_in)
{
  return fade_in ? *clip.fadeRange ()->fadeInCurveOpts ()
                 : *clip.fadeRange ()->fadeOutCurveOpts ();
}

} // namespace

// tempo.set_base_bpm changes the base tempo as one undo step and merges
// with the change before it; the engine keeps processing
TEST_F (OperationsTest, TempoSetBaseBpmChangesTheBaseTempo)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  const double        before = tempo_map_wrapper_.baseBpm ();
  const int           count = undo_stack_->count ();

  int requests = engine_request_count_;
  const auto report = dispatcher.invoke (tempo_set_base_bpm_operation (), 140.0);
  ASSERT_TRUE (report.applied ()) << report.message;
  EXPECT_DOUBLE_EQ (tempo_map_wrapper_.baseBpm (), 140.0);
  EXPECT_TRUE (report.affected_objects.empty ());
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (newest_history_text (*undo_stack_), "Change Base Tempo");
  EXPECT_EQ (engine_request_count_, requests);

  undo_stack_->undo ();
  EXPECT_DOUBLE_EQ (tempo_map_wrapper_.baseBpm (), before);
  undo_stack_->redo ();
  EXPECT_DOUBLE_EQ (tempo_map_wrapper_.baseBpm (), 140.0);

  // The tempo the map already has pushes no command
  const auto same = dispatcher.invoke (tempo_set_base_bpm_operation (), 140.0);
  ASSERT_TRUE (same.applied ()) << same.message;
  EXPECT_TRUE (same.command_texts.empty ());
  EXPECT_EQ (undo_stack_->count (), count + 1);

  // Two changes in a row form one history entry
  undo_stack_->undo ();
  const int before_changes = undo_stack_->count ();
  for (const auto bpm : { 130.0, 150.0 })
    {
      ASSERT_TRUE (
        dispatcher.invoke (tempo_set_base_bpm_operation (), bpm).applied ());
    }
  EXPECT_DOUBLE_EQ (tempo_map_wrapper_.baseBpm (), 150.0);
  EXPECT_EQ (undo_stack_->count (), before_changes);
  undo_stack_->undo ();
  EXPECT_DOUBLE_EQ (tempo_map_wrapper_.baseBpm (), before);
}

TEST_F (OperationsTest, TempoSetBaseBpmRefusesABpmOutsideItsRange)
{
  const auto report = dispatch (
    {
      "tempo", "set_base_bpm"
  },
    nlohmann::json{ { "bpm", 0.5 } });
  ASSERT_TRUE (report.refused ());
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_NE (report.message.find ("bpm"), std::string::npos);
}

// tempo.set_base_time_signature changes the parts it is given, one
// command per changed part, and gives no command for the parts that
// stay
TEST_F (OperationsTest, TempoSetBaseTimeSignatureChangesThePartsItIsGiven)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  const auto before_num = tempo_map_wrapper_.baseTimeSignatureNumerator ();
  const auto before_den = tempo_map_wrapper_.baseTimeSignatureDenominator ();
  ASSERT_EQ (before_num, 4);
  ASSERT_EQ (before_den, 4);
  const int count = undo_stack_->count ();

  // Both parts change: one undo step
  int        requests = engine_request_count_;
  const auto both = dispatcher.invoke (
    tempo_set_base_time_signature_operation (), std::optional{ 6 },
    std::optional{ 8 });
  ASSERT_TRUE (both.applied ()) << both.message;
  EXPECT_EQ (tempo_map_wrapper_.baseTimeSignatureNumerator (), 6);
  EXPECT_EQ (tempo_map_wrapper_.baseTimeSignatureDenominator (), 8);
  EXPECT_TRUE (both.affected_objects.empty ());
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (newest_history_text (*undo_stack_), "Change Base Time Signature");
  EXPECT_EQ (engine_request_count_, requests);
  undo_stack_->undo ();
  EXPECT_EQ (tempo_map_wrapper_.baseTimeSignatureNumerator (), before_num);
  EXPECT_EQ (tempo_map_wrapper_.baseTimeSignatureDenominator (), before_den);
  undo_stack_->redo ();
  EXPECT_EQ (tempo_map_wrapper_.baseTimeSignatureNumerator (), 6);
  EXPECT_EQ (tempo_map_wrapper_.baseTimeSignatureDenominator (), 8);

  // The parts the map already has push no command
  const auto kept = dispatcher.invoke (
    tempo_set_base_time_signature_operation (), std::optional{ 6 },
    std::optional{ 8 });
  ASSERT_TRUE (kept.applied ()) << kept.message;
  EXPECT_TRUE (kept.command_texts.empty ());

  // One part changes; the other keeps its value
  undo_stack_->undo ();
  const auto numerator_only = dispatcher.invoke (
    tempo_set_base_time_signature_operation (), std::optional{ 5 },
    std::nullopt);
  ASSERT_TRUE (numerator_only.applied ()) << numerator_only.message;
  EXPECT_EQ (tempo_map_wrapper_.baseTimeSignatureNumerator (), 5);
  EXPECT_EQ (tempo_map_wrapper_.baseTimeSignatureDenominator (), before_den);
  EXPECT_EQ (numerator_only.command_texts.size (), 1u);
  undo_stack_->undo ();
  const auto denominator_only = dispatcher.invoke (
    tempo_set_base_time_signature_operation (), std::nullopt,
    std::optional{ 16 });
  ASSERT_TRUE (denominator_only.applied ()) << denominator_only.message;
  EXPECT_EQ (tempo_map_wrapper_.baseTimeSignatureNumerator (), before_num);
  EXPECT_EQ (tempo_map_wrapper_.baseTimeSignatureDenominator (), 16);
  EXPECT_EQ (denominator_only.command_texts.size (), 1u);
  undo_stack_->undo ();
  EXPECT_EQ (tempo_map_wrapper_.baseTimeSignatureNumerator (), before_num);
  EXPECT_EQ (tempo_map_wrapper_.baseTimeSignatureDenominator (), before_den);
}

TEST_F (OperationsTest, TempoSetBaseTimeSignatureRefusesInvalidParts)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  const auto before_num = tempo_map_wrapper_.baseTimeSignatureNumerator ();
  const auto before_den = tempo_map_wrapper_.baseTimeSignatureDenominator ();
  const int  count = undo_stack_->count ();

  // Neither part
  const auto none = dispatcher.invoke (
    tempo_set_base_time_signature_operation (), std::nullopt, std::nullopt);
  ASSERT_TRUE (none.refused ()) << none.message;
  EXPECT_EQ (none.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (none.message.find ("numerator"), std::string::npos);

  // A denominator that is not a power of two
  const auto bad_den = dispatch (
    {
      "tempo", "set_base_time_signature"
  },
    nlohmann::json{ { "denominator", 5 } });
  ASSERT_TRUE (bad_den.refused ()) << bad_den.message;
  EXPECT_EQ (bad_den.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (bad_den.message.find ("power of two"), std::string::npos);

  // A numerator out of range
  const auto bad_num = dispatch (
    {
      "tempo", "set_base_time_signature"
  },
    nlohmann::json{ { "numerator", 0 } });
  ASSERT_TRUE (bad_num.refused ()) << bad_num.message;
  EXPECT_EQ (bad_num.refusal_kind, utils::RefusalKind::OutOfRange);

  EXPECT_EQ (tempo_map_wrapper_.baseTimeSignatureNumerator (), before_num);
  EXPECT_EQ (tempo_map_wrapper_.baseTimeSignatureDenominator (), before_den);
  EXPECT_EQ (undo_stack_->count (), count);
}

// tempo.set_tempo and tempo.set_curve edit the event they name as one
// undo step each; the engine keeps processing
TEST_F (OperationsTest, TempoSetTempoAndCurveEditTheTempoEvent)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  ASSERT_TRUE (
    dispatcher
      .invoke (
        tempo_add_operation (), at (1920.0), 140.0,
        dsp::TempoEventWrapper::CurveType::Linear)
      .applied ());
  auto * tempo =
    arranger_parts_->tempo_object_manager ()
      .TempoObjects::get_children_view ()
      .front ();
  ASSERT_DOUBLE_EQ (tempo->tempo (), 140.0);
  ASSERT_EQ (tempo->curve (), dsp::TempoEventWrapper::CurveType::Linear);
  const int                    count = undo_stack_->count ();
  const std::vector<ObjectRef> expected_affected{
    { id_of (*tempo), "tempo" }
  };

  int        requests = engine_request_count_;
  const auto tempo_report =
    dispatcher.invoke (tempo_set_tempo_operation (), tempo, 120.0);
  ASSERT_TRUE (tempo_report.applied ()) << tempo_report.message;
  EXPECT_DOUBLE_EQ (tempo->tempo (), 120.0);
  EXPECT_EQ (tempo_report.affected_objects, expected_affected);
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (newest_history_text (*undo_stack_), "Change Tempo");
  EXPECT_EQ (engine_request_count_, requests);
  undo_stack_->undo ();
  EXPECT_DOUBLE_EQ (tempo->tempo (), 140.0);
  undo_stack_->redo ();
  EXPECT_DOUBLE_EQ (tempo->tempo (), 120.0);

  const auto same_tempo =
    dispatcher.invoke (tempo_set_tempo_operation (), tempo, 120.0);
  ASSERT_TRUE (same_tempo.applied ()) << same_tempo.message;
  EXPECT_TRUE (same_tempo.command_texts.empty ());

  requests = engine_request_count_;
  const auto curve_report = dispatcher.invoke (
    tempo_set_curve_operation (), tempo,
    dsp::TempoEventWrapper::CurveType::Constant);
  ASSERT_TRUE (curve_report.applied ()) << curve_report.message;
  EXPECT_EQ (tempo->curve (), dsp::TempoEventWrapper::CurveType::Constant);
  EXPECT_EQ (curve_report.affected_objects, expected_affected);
  EXPECT_EQ (undo_stack_->count (), count + 2);
  EXPECT_EQ (newest_history_text (*undo_stack_), "Change Tempo Curve");
  EXPECT_EQ (engine_request_count_, requests);
  undo_stack_->undo ();
  EXPECT_EQ (tempo->curve (), dsp::TempoEventWrapper::CurveType::Linear);
  undo_stack_->redo ();
  EXPECT_EQ (tempo->curve (), dsp::TempoEventWrapper::CurveType::Constant);

  const auto same_curve = dispatcher.invoke (
    tempo_set_curve_operation (), tempo,
    dsp::TempoEventWrapper::CurveType::Constant);
  ASSERT_TRUE (same_curve.applied ()) << same_curve.message;
  EXPECT_TRUE (same_curve.command_texts.empty ());
}

// tempo.set_tempo, tempo.set_curve and tempo.set_time_signature refuse
// a UUID of another kind, an event that no manager holds and
// parameters outside their ranges
TEST_F (OperationsTest, TempoEventEditsRefuseObjectsOutsideTheProject)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  using MarkerType = structure::arrangement::Marker::MarkerType;
  auto * marker = add_marker_of_type (MarkerType::Custom);
  auto   unowned_tempo_ref = utils::create_object<
    structure::arrangement::TempoObject> (registry_, tempo_map_wrapper_);
  auto * unowned_tempo = unowned_tempo_ref.get ();
  auto   unowned_ts_ref = utils::create_object<
    structure::arrangement::TimeSignatureObject> (registry_, tempo_map_wrapper_);
  auto * unowned_ts = unowned_ts_ref.get ();

  // A UUID that names no tempo event
  auto report = dispatch (
    {
      "tempo", "set_tempo"
  },
    nlohmann::json{ { "tempo_event", id_of (*marker) }, { "bpm", 140 } });
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);
  EXPECT_NE (
    report.message.find ("no tempo event with UUID"), std::string::npos);

  // A UUID that names no time signature event
  report = dispatch (
    {
      "tempo", "set_time_signature"
  },
    nlohmann::json{
      { "time_signature_event", id_of (*marker) }, { "numerator", 6 } });
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);
  EXPECT_NE (
    report.message.find ("no time signature event with UUID"),
    std::string::npos);

  // A tempo event that no manager holds
  report =
    dispatcher.invoke (tempo_set_tempo_operation (), unowned_tempo, 140.0);
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
  report = dispatcher.invoke (
    tempo_set_curve_operation (), unowned_tempo,
    dsp::TempoEventWrapper::CurveType::Linear);
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);

  // A time signature event that no manager holds
  report = dispatcher.invoke (
    tempo_set_time_signature_operation (), unowned_ts, 6, std::nullopt);
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);

  // A tempo outside its range
  report = dispatch (
    {
      "tempo", "set_tempo"
  },
    nlohmann::json{ { "tempo_event", id_of (*unowned_tempo) }, { "bpm", 0.5 } });
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::OutOfRange);
}

// tempo.set_time_signature changes the parts it is given as one undo
// step and refuses invalid parts
TEST_F (OperationsTest, TempoSetTimeSignatureEditsTheEvent)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  ASSERT_TRUE (
    dispatcher.invoke (tempo_add_time_signature_operation (), at (3840.0), 4, 4)
      .applied ());
  auto * event =
    arranger_parts_->tempo_object_manager ()
      .TimeSignatureObjects::get_children_view ()
      .front ();
  const int                    count = undo_stack_->count ();
  const std::vector<ObjectRef> expected_affected{
    { id_of (*event), "time_signature" }
  };

  // Both parts change: one undo step
  int        requests = engine_request_count_;
  const auto both = dispatcher.invoke (
    tempo_set_time_signature_operation (), event, std::optional{ 6 },
    std::optional{ 8 });
  ASSERT_TRUE (both.applied ()) << both.message;
  EXPECT_EQ (event->numerator (), 6);
  EXPECT_EQ (event->denominator (), 8);
  EXPECT_EQ (both.affected_objects, expected_affected);
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (newest_history_text (*undo_stack_), "Change Time Signature");
  EXPECT_EQ (engine_request_count_, requests);
  undo_stack_->undo ();
  EXPECT_EQ (event->numerator (), 4);
  EXPECT_EQ (event->denominator (), 4);
  undo_stack_->redo ();
  EXPECT_EQ (event->numerator (), 6);
  EXPECT_EQ (event->denominator (), 8);

  // The parts the event already has push no command
  const auto kept = dispatcher.invoke (
    tempo_set_time_signature_operation (), event, std::optional{ 6 },
    std::optional{ 8 });
  ASSERT_TRUE (kept.applied ()) << kept.message;
  EXPECT_TRUE (kept.command_texts.empty ());

  // One part changes; the other keeps its value
  undo_stack_->undo ();
  const auto numerator_only = dispatcher.invoke (
    tempo_set_time_signature_operation (), event, std::optional{ 5 },
    std::nullopt);
  ASSERT_TRUE (numerator_only.applied ()) << numerator_only.message;
  EXPECT_EQ (event->numerator (), 5);
  EXPECT_EQ (event->denominator (), 4);
  EXPECT_EQ (numerator_only.command_texts.size (), 1u);
  undo_stack_->undo ();
  const auto denominator_only = dispatcher.invoke (
    tempo_set_time_signature_operation (), event, std::nullopt,
    std::optional{ 16 });
  ASSERT_TRUE (denominator_only.applied ()) << denominator_only.message;
  EXPECT_EQ (event->numerator (), 4);
  EXPECT_EQ (event->denominator (), 16);
  EXPECT_EQ (denominator_only.command_texts.size (), 1u);
  undo_stack_->undo ();
  EXPECT_EQ (event->numerator (), 4);
  EXPECT_EQ (event->denominator (), 4);

  // Neither part, a bad denominator and an out-of-range numerator
  auto refused = dispatcher.invoke (
    tempo_set_time_signature_operation (), event, std::nullopt, std::nullopt);
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::InvalidParameter);
  refused = dispatcher.invoke (
    tempo_set_time_signature_operation (), event, std::nullopt,
    std::optional{ 5 });
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::InvalidParameter);
  refused = dispatch (
    {
      "tempo", "set_time_signature"
  },
    nlohmann::json{
      { "time_signature_event", id_of (*event) }, { "numerator", 256 } });
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::OutOfRange);
  EXPECT_EQ (event->numerator (), 4);
  EXPECT_EQ (event->denominator (), 4);
}

// scale.set changes each part of the scale of the object it names, and
// both parts in one undo step, without pausing the engine
TEST_F (OperationsTest, ScaleSetChangesEachPartAndBothAsOneUndoStep)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              chord_track = singleton_tracks_->chordTrack ();
  ASSERT_TRUE (
    dispatcher
      .invoke (
        scale_add_operation (), chord_track, at (1920.0), dsp::MusicalNote::D,
        dsp::MusicalScale::ScaleType::Dorian)
      .applied ());
  auto * scale_object = chord_track->ScaleObjects::get_children_view ().front ();
  auto * scale = scale_object->scale ();
  ASSERT_EQ (scale->rootKey (), dsp::MusicalNote::D);
  ASSERT_EQ (scale->scaleType (), dsp::MusicalScale::ScaleType::Dorian);
  const int                    count = undo_stack_->count ();
  const std::vector<ObjectRef> expected_affected{
    { id_of (*scale_object), "scale" }
  };

  int        requests = engine_request_count_;
  const auto root_report = dispatcher.invoke (
    scale_set_operation (), scale_object, std::optional{ dsp::MusicalNote::A },
    std::nullopt);
  ASSERT_TRUE (root_report.applied ()) << root_report.message;
  EXPECT_EQ (scale->rootKey (), dsp::MusicalNote::A);
  EXPECT_EQ (scale->scaleType (), dsp::MusicalScale::ScaleType::Dorian);
  EXPECT_EQ (root_report.affected_objects, expected_affected);
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (newest_history_text (*undo_stack_), "Edit Scale");
  EXPECT_EQ (engine_request_count_, requests);
  undo_stack_->undo ();
  EXPECT_EQ (scale->rootKey (), dsp::MusicalNote::D);
  undo_stack_->redo ();
  EXPECT_EQ (scale->rootKey (), dsp::MusicalNote::A);

  const auto same_root = dispatcher.invoke (
    scale_set_operation (), scale_object, std::optional{ dsp::MusicalNote::A },
    std::nullopt);
  ASSERT_TRUE (same_root.applied ()) << same_root.message;
  EXPECT_TRUE (same_root.command_texts.empty ());

  const auto type_report = dispatcher.invoke (
    scale_set_operation (), scale_object, std::nullopt,
    std::optional{ dsp::MusicalScale::ScaleType::Aeolian });
  ASSERT_TRUE (type_report.applied ()) << type_report.message;
  EXPECT_EQ (scale->scaleType (), dsp::MusicalScale::ScaleType::Aeolian);
  EXPECT_EQ (scale->rootKey (), dsp::MusicalNote::A);
  EXPECT_EQ (type_report.affected_objects, expected_affected);
  EXPECT_EQ (undo_stack_->count (), count + 2);
  EXPECT_EQ (newest_history_text (*undo_stack_), "Edit Scale");
  undo_stack_->undo ();
  EXPECT_EQ (scale->scaleType (), dsp::MusicalScale::ScaleType::Dorian);
  undo_stack_->redo ();
  EXPECT_EQ (scale->scaleType (), dsp::MusicalScale::ScaleType::Aeolian);

  const auto same_type = dispatcher.invoke (
    scale_set_operation (), scale_object, std::nullopt,
    std::optional{ dsp::MusicalScale::ScaleType::Aeolian });
  ASSERT_TRUE (same_type.applied ()) << same_type.message;
  EXPECT_TRUE (same_type.command_texts.empty ());

  // Both parts change in one call: one undo step reverts both
  const auto both_report = dispatcher.invoke (
    scale_set_operation (), scale_object, std::optional{ dsp::MusicalNote::F },
    std::optional{ dsp::MusicalScale::ScaleType::Phrygian });
  ASSERT_TRUE (both_report.applied ()) << both_report.message;
  EXPECT_EQ (scale->rootKey (), dsp::MusicalNote::F);
  EXPECT_EQ (scale->scaleType (), dsp::MusicalScale::ScaleType::Phrygian);
  EXPECT_EQ (both_report.affected_objects, expected_affected);
  EXPECT_EQ (undo_stack_->count (), count + 3);
  EXPECT_EQ (newest_history_text (*undo_stack_), "Edit Scale");
  undo_stack_->undo ();
  EXPECT_EQ (scale->rootKey (), dsp::MusicalNote::A);
  EXPECT_EQ (scale->scaleType (), dsp::MusicalScale::ScaleType::Aeolian);
  undo_stack_->redo ();
  EXPECT_EQ (scale->rootKey (), dsp::MusicalNote::F);
  EXPECT_EQ (scale->scaleType (), dsp::MusicalScale::ScaleType::Phrygian);

  // A call that gives neither part is refused and changes nothing
  const auto neither_report = dispatcher.invoke (
    scale_set_operation (), scale_object, std::nullopt, std::nullopt);
  ASSERT_TRUE (neither_report.refused ()) << neither_report.message;
  EXPECT_EQ (neither_report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (neither_report.message.find ("root_note"), std::string::npos);
  EXPECT_NE (neither_report.message.find ("scale_type"), std::string::npos);
  EXPECT_EQ (undo_stack_->count (), count + 3);
}

TEST_F (OperationsTest, ScaleSetRefusesObjectsOutsideTheProject)
{
  using MarkerType = structure::arrangement::Marker::MarkerType;
  auto * marker = add_marker_of_type (MarkerType::Custom);
  auto unowned_ref = utils::create_object<structure::arrangement::ScaleObject> (
    registry_, tempo_map_wrapper_);
  auto * unowned = unowned_ref.get ();

  // A UUID that names no scale object
  auto report = dispatch (
    {
      "scale", "set"
  },
    nlohmann::json{ { "scale_object", id_of (*marker) }, { "root_note", "A" } });
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::NotFound);
  EXPECT_NE (
    report.message.find ("no scale object with UUID"), std::string::npos);

  // A root note that is not a note
  report = dispatch (
    {
      "scale", "set"
  },
    nlohmann::json{ { "scale_object", id_of (*unowned) }, { "root_note", "H" } });
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (report.message.find ("root_note"), std::string::npos);

  // A scale object that no track holds
  report = dispatch (
    {
      "scale", "set"
  },
    nlohmann::json{ { "scale_object", id_of (*unowned) }, { "root_note", "A" } });
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
  report = dispatch (
    {
      "scale", "set"
  },
    nlohmann::json{
      { "scale_object", id_of (*unowned) }, { "scale_type", "Major" } });
  ASSERT_TRUE (report.refused ()) << report.message;
  EXPECT_EQ (report.refusal_kind, utils::RefusalKind::InvalidState);
}

// clip.set_fade_curve sets the curve of the fade at the edge it names
// and leaves the other fade alone
TEST_F (OperationsTest, ClipSetFadeCurveSetsTheFadeCurveAtTheEdge)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * clip = add_audio_clip (dispatcher, *track_factory_, *track_collection_);
  ASSERT_NE (clip, nullptr);
  auto &fade_in = fade_opts (*clip, true);
  auto &fade_out = fade_opts (*clip, false);
  ASSERT_EQ (fade_in.algorithm (), dsp::CurveOptions::Algorithm::Exponent);
  ASSERT_DOUBLE_EQ (fade_in.curviness (), 0.0);
  ASSERT_EQ (fade_out.algorithm (), dsp::CurveOptions::Algorithm::Exponent);
  ASSERT_DOUBLE_EQ (fade_out.curviness (), 0.0);
  const int                    count = undo_stack_->count ();
  const std::vector<ObjectRef> expected_affected{
    { id_of (*clip), "audio_clip" }
  };

  // Both the algorithm and the curviness of the fade-in change: one step
  const auto both = dispatcher.invoke (
    clip_set_fade_curve_operation (), std::vector{ clip }, ResizeEdge::Start,
    std::optional{ dsp::CurveOptions::Algorithm::SuperEllipse },
    std::optional{ 0.5 });
  ASSERT_TRUE (both.applied ()) << both.message;
  EXPECT_EQ (fade_in.algorithm (), dsp::CurveOptions::Algorithm::SuperEllipse);
  EXPECT_DOUBLE_EQ (fade_in.curviness (), 0.5);
  EXPECT_EQ (fade_out.algorithm (), dsp::CurveOptions::Algorithm::Exponent);
  EXPECT_DOUBLE_EQ (fade_out.curviness (), 0.0);
  EXPECT_EQ (both.affected_objects, expected_affected);
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (newest_history_text (*undo_stack_), "Change Fade-in Curve");
  undo_stack_->undo ();
  EXPECT_EQ (fade_in.algorithm (), dsp::CurveOptions::Algorithm::Exponent);
  EXPECT_DOUBLE_EQ (fade_in.curviness (), 0.0);
  undo_stack_->redo ();
  EXPECT_EQ (fade_in.algorithm (), dsp::CurveOptions::Algorithm::SuperEllipse);
  EXPECT_DOUBLE_EQ (fade_in.curviness (), 0.5);

  // The fade-out with a curviness only
  const auto curviness_only = dispatcher.invoke (
    clip_set_fade_curve_operation (), std::vector{ clip }, ResizeEdge::End,
    std::nullopt, std::optional{ -0.25 });
  ASSERT_TRUE (curviness_only.applied ()) << curviness_only.message;
  EXPECT_DOUBLE_EQ (fade_out.curviness (), -0.25);
  EXPECT_EQ (fade_out.algorithm (), dsp::CurveOptions::Algorithm::Exponent);
  EXPECT_DOUBLE_EQ (fade_in.curviness (), 0.5);
  EXPECT_EQ (newest_history_text (*undo_stack_), "Change Fade-out Curve");
  undo_stack_->undo ();
  EXPECT_DOUBLE_EQ (fade_out.curviness (), 0.0);

  // The curve algorithm only, by its wire name
  const auto algorithm_only = dispatch (
    {
      "clip", "set_fade_curve"
  },
    nlohmann::json{
      { "clips", nlohmann::json::array ({ id_of (*clip) }) },
      { "edge", "Start" },
      { "curve_algorithm", "Vital" } });
  ASSERT_TRUE (algorithm_only.applied ()) << algorithm_only.message;
  EXPECT_EQ (fade_in.algorithm (), dsp::CurveOptions::Algorithm::Vital);
  EXPECT_DOUBLE_EQ (fade_in.curviness (), 0.5);
  undo_stack_->undo ();

  // Values the fades already have push no command
  const auto kept = dispatcher.invoke (
    clip_set_fade_curve_operation (), std::vector{ clip }, ResizeEdge::Start,
    std::optional{ dsp::CurveOptions::Algorithm::SuperEllipse },
    std::optional{ 0.5 });
  ASSERT_TRUE (kept.applied ()) << kept.message;
  EXPECT_TRUE (kept.command_texts.empty ());

  // Two clips change at one edge: one undo step that names both
  auto * other =
    add_audio_clip (dispatcher, *track_factory_, *track_collection_);
  ASSERT_NE (other, nullptr);
  const int  before_two = undo_stack_->count ();
  const auto two = dispatcher.invoke (
    clip_set_fade_curve_operation (), std::vector{ clip, other },
    ResizeEdge::End, std::nullopt, std::optional{ 0.75 });
  ASSERT_TRUE (two.applied ()) << two.message;
  const std::vector<ObjectRef> expected_two{
    { id_of (*clip),  "audio_clip" },
    { id_of (*other), "audio_clip" }
  };
  EXPECT_EQ (two.affected_objects, expected_two);
  EXPECT_EQ (undo_stack_->count (), before_two + 1);
  EXPECT_DOUBLE_EQ (fade_out.curviness (), 0.75);
  EXPECT_DOUBLE_EQ (fade_opts (*other, false).curviness (), 0.75);
  undo_stack_->undo ();
  EXPECT_DOUBLE_EQ (fade_out.curviness (), 0.0);
  EXPECT_DOUBLE_EQ (fade_opts (*other, false).curviness (), 0.0);
}

// automation.set_curve sets the curves of the points it names and
// leaves the other points alone
TEST_F (OperationsTest, AutomationSetCurveSetsThePointCurves)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto *              clip = add_clip_with_points (
    dispatcher, *track_factory_, *track_collection_, { 0.5, 0.25 });
  ASSERT_NE (clip, nullptr);
  const auto points = clip->AutomationPoints::get_children_view ();
  ASSERT_EQ (points.size (), 2u);
  auto * first = points[0];
  auto * second = points[1];
  ASSERT_EQ (
    first->curveOpts ()->algorithm (), dsp::CurveOptions::Algorithm::Exponent);
  ASSERT_DOUBLE_EQ (first->curveOpts ()->curviness (), 0.0);
  const int count = undo_stack_->count ();

  // One point changes its algorithm and curviness: one undo step
  const auto one = dispatcher.invoke (
    automation_set_curve_operation (), std::vector{ first },
    std::optional{ dsp::CurveOptions::Algorithm::Vital }, std::optional{ 0.6 });
  ASSERT_TRUE (one.applied ()) << one.message;
  EXPECT_EQ (
    first->curveOpts ()->algorithm (), dsp::CurveOptions::Algorithm::Vital);
  EXPECT_DOUBLE_EQ (first->curveOpts ()->curviness (), 0.6);
  EXPECT_DOUBLE_EQ (second->curveOpts ()->curviness (), 0.0);
  const std::vector<ObjectRef> expected_affected{
    { id_of (*first), "automation_point" }
  };
  EXPECT_EQ (one.affected_objects, expected_affected);
  EXPECT_EQ (undo_stack_->count (), count + 1);
  EXPECT_EQ (newest_history_text (*undo_stack_), "Change Automation Curve");
  undo_stack_->undo ();
  EXPECT_EQ (
    first->curveOpts ()->algorithm (), dsp::CurveOptions::Algorithm::Exponent);
  EXPECT_DOUBLE_EQ (first->curveOpts ()->curviness (), 0.0);
  undo_stack_->redo ();
  EXPECT_DOUBLE_EQ (first->curveOpts ()->curviness (), 0.6);

  // Two points change their curviness: one undo step that names both
  const int  before_two = undo_stack_->count ();
  const auto two = dispatcher.invoke (
    automation_set_curve_operation (), std::vector{ first, second },
    std::nullopt, std::optional{ -0.5 });
  ASSERT_TRUE (two.applied ()) << two.message;
  EXPECT_DOUBLE_EQ (first->curveOpts ()->curviness (), -0.5);
  EXPECT_DOUBLE_EQ (second->curveOpts ()->curviness (), -0.5);
  const std::vector<ObjectRef> expected_two{
    { id_of (*first),  "automation_point" },
    { id_of (*second), "automation_point" }
  };
  EXPECT_EQ (two.affected_objects, expected_two);
  EXPECT_EQ (undo_stack_->count (), before_two + 1);
  undo_stack_->undo ();
  EXPECT_DOUBLE_EQ (first->curveOpts ()->curviness (), 0.6);
  EXPECT_DOUBLE_EQ (second->curveOpts ()->curviness (), 0.0);

  // Values the points already have push no command
  const auto kept = dispatcher.invoke (
    automation_set_curve_operation (), std::vector{ first },
    std::optional{ dsp::CurveOptions::Algorithm::Vital }, std::optional{ 0.6 });
  ASSERT_TRUE (kept.applied ()) << kept.message;
  EXPECT_TRUE (kept.command_texts.empty ());
}

// clip.set_fade_curve and automation.set_curve refuse a call with
// neither a curve algorithm nor a curviness, a curviness outside its
// range, a duplicated object and an object without an owner
TEST_F (OperationsTest, CurveEditsRefuseInvalidArguments)
{
  OperationDispatcher dispatcher (operation_registry_, *environment_);
  auto * clip = add_audio_clip (dispatcher, *track_factory_, *track_collection_);
  ASSERT_NE (clip, nullptr);
  auto * automation_clip = add_clip_with_points (
    dispatcher, *track_factory_, *track_collection_, { 0.5 });
  ASSERT_NE (automation_clip, nullptr);
  auto * point =
    automation_clip->AutomationPoints::get_children_view ().front ();
  auto unowned_clip_ref =
    utils::create_object<structure::arrangement::AudioClip> (
      registry_, tempo_map_wrapper_, registry_);
  auto * unowned_clip = unowned_clip_ref.get ();
  auto   unowned_point_ref = utils::create_object<
    structure::arrangement::AutomationPoint> (registry_, tempo_map_wrapper_);
  auto *    unowned_point = unowned_point_ref.get ();
  const int count = undo_stack_->count ();

  // Neither an algorithm nor a curviness
  auto refused = dispatcher.invoke (
    clip_set_fade_curve_operation (), std::vector{ clip }, ResizeEdge::Start,
    std::nullopt, std::nullopt);
  ASSERT_TRUE (refused.refused ()) << refused.message;
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (
    refused.message.find ("curve_algorithm or curviness"), std::string::npos);
  refused = dispatcher.invoke (
    automation_set_curve_operation (), std::vector{ point }, std::nullopt,
    std::nullopt);
  ASSERT_TRUE (refused.refused ()) << refused.message;
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (
    refused.message.find ("curve_algorithm or curviness"), std::string::npos);

  // A curviness outside -1 to 1
  refused = dispatch (
    {
      "clip", "set_fade_curve"
  },
    nlohmann::json{
      { "clips", nlohmann::json::array ({ id_of (*clip) }) },
      { "edge", "Start" },
      { "curviness", 1.5 } });
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::OutOfRange);
  refused = dispatch (
    {
      "automation", "set_curve"
  },
    nlohmann::json{
      { "automation_points", nlohmann::json::array ({ id_of (*point) }) },
      { "curviness", -1.5 } });
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::OutOfRange);

  // A clip and a point that no owner holds
  refused = dispatcher.invoke (
    clip_set_fade_curve_operation (), std::vector{ unowned_clip },
    ResizeEdge::Start, std::nullopt, std::optional{ 0.5 });
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::InvalidState);
  refused = dispatcher.invoke (
    automation_set_curve_operation (), std::vector{ unowned_point },
    std::nullopt, std::optional{ 0.5 });
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::InvalidState);

  // A UUID of another kind names no audio clip or automation point
  refused = dispatch (
    {
      "clip", "set_fade_curve"
  },
    nlohmann::json{
      { "clips", nlohmann::json::array ({ id_of (*point) }) },
      { "edge", "Start" },
      { "curviness", 0.5 } });
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::NotFound);
  EXPECT_NE (
    refused.message.find ("no audio clip with UUID"), std::string::npos);
  refused = dispatch (
    {
      "automation", "set_curve"
  },
    nlohmann::json{
      { "automation_points", nlohmann::json::array ({ id_of (*clip) }) },
      { "curviness", 0.5 } });
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::NotFound);
  EXPECT_NE (
    refused.message.find ("no automation point with UUID"), std::string::npos);

  // A list that names the same object twice
  refused = dispatcher.invoke (
    clip_set_fade_curve_operation (), std::vector{ clip, clip },
    ResizeEdge::Start, std::nullopt, std::optional{ 0.5 });
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (
    refused.message.find ("clips names an object twice"), std::string::npos);
  refused = dispatcher.invoke (
    automation_set_curve_operation (), std::vector{ point, point },
    std::nullopt, std::optional{ 0.5 });
  ASSERT_TRUE (refused.refused ());
  EXPECT_EQ (refused.refusal_kind, utils::RefusalKind::InvalidParameter);
  EXPECT_NE (
    refused.message.find ("points names an object twice"), std::string::npos);

  EXPECT_EQ (undo_stack_->count (), count);
  EXPECT_DOUBLE_EQ (fade_opts (*clip, true).curviness (), 0.0);
  EXPECT_DOUBLE_EQ (point->curveOpts ()->curviness (), 0.0);
}

} // namespace zrythm::operations
