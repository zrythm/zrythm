// SPDX-FileCopyrightText: © 2018-2022, 2024-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "dsp/timebase.h"
#include "structure/arrangement/audio_render_worker.h"
#include "structure/tracks/automation_tracklist.h"
#include "structure/tracks/channel.h"
#include "structure/tracks/piano_roll_track.h"
#include "structure/tracks/playback_cache_activity_tracker.h"
#include "structure/tracks/track_fwd.h"
#include "structure/tracks/track_lane_list.h"
#include "structure/tracks/track_processor.h"
#include "utils/iobject_registry.h"
#include "utils/object_registry.h"
#include "utils/playback_cache_scheduler.h"
#include "utils/typed_uuid_reference.h"

#include <QColor>
#include <QtQmlIntegration/qqmlintegration.h>

#include <magic_enum/magic_enum_bitwise.hpp>

namespace zrythm::dsp
{
class MidiPlaybackCache;
class TempoMapWrapper;
}

namespace zrythm::structure::tracks
{
using TrackRecordingCallback = std::function<void (
  const TrackUuid &,
  units::sample_t,
  const dsp::ITransport &,
  const dsp::MidiEventBuffer *,
  std::optional<TrackProcessor::ConstStereoPortPair>,
  units::sample_u32_t)>;

struct BaseTrackDependencies
{
  const dsp::TempoMapWrapper &tempo_map_;
  utils::IObjectRegistry     &registry_;
  TrackRecordingCallback      track_recording_callback;
  /** The registry that owns the track processors and the faders. */
  utils::ObjectRegistry &processing_registry_;
  /** Finishes the renders of the timeline audio clips of the track that
   * stretch audio. */
  std::shared_ptr<arrangement::AudioRenderWorker> audio_render_worker =
    arrangement::make_inline_audio_render_worker ();
};

/**
 * @brief Represents a track in the project.
 *
 * The `Track` class is the base class for all types of tracks in the
 * project. It provides common functionality and properties shared by
 * all track types, such as the track's position in the tracklist, its label,
 * and whether it is muted.
 *
 * Subclasses of `Track` represent specific types of tracks, such as
 * MIDI tracks, instrument tracks, and audio tracks.
 */
class Track : public utils::UuidIdentifiableObject
{
  Q_OBJECT
  Q_PROPERTY (Type type READ type CONSTANT)
  Q_PROPERTY (
    zrythm::structure::tracks::AutomationTracklist * automationTracklist READ
      automationTracklist CONSTANT)
  Q_PROPERTY (QString name READ name WRITE setName NOTIFY nameChanged)
  Q_PROPERTY (QColor color READ color WRITE setColor NOTIFY colorChanged)
  Q_PROPERTY (bool useColor READ useColor NOTIFY useColorChanged)
  Q_PROPERTY (
    QString comment READ comment WRITE setComment NOTIFY commentChanged)
  Q_PROPERTY (QString icon READ icon WRITE setIcon NOTIFY iconChanged)
  Q_PROPERTY (bool visible READ visible WRITE setVisible NOTIFY visibleChanged)
  Q_PROPERTY (bool enabled READ enabled WRITE setEnabled NOTIFY enabledChanged)
  Q_PROPERTY (bool isDeletable READ is_deletable CONSTANT)
  Q_PROPERTY (double height READ height WRITE setHeight NOTIFY heightChanged)
  Q_PROPERTY (
    double fullVisibleHeight READ fullVisibleHeight NOTIFY
      fullVisibleHeightChanged)
  Q_PROPERTY (zrythm::structure::tracks::Channel * channel READ channel CONSTANT)
  Q_PROPERTY (zrythm::plugins::PluginGroup * modulators READ modulators CONSTANT)
  Q_PROPERTY (
    zrythm::structure::tracks::TrackLaneList * lanes READ lanes CONSTANT)
  Q_PROPERTY (
    zrythm::dsp::ProcessorParameter * recordingParam READ recordingParam CONSTANT)
  Q_PROPERTY (
    zrythm::dsp::ProcessorParameter * monitorParam READ monitorParam CONSTANT)
  Q_PROPERTY (
    zrythm::structure::tracks::PianoRollTrackMixin * pianoRollTrackMixin READ
      pianoRollTrackMixin CONSTANT)
  Q_PROPERTY (
    bool clipLauncherMode READ clipLauncherMode WRITE setClipLauncherMode NOTIFY
      clipLauncherModeChanged)
  Q_PROPERTY (
    zrythm::dsp::timebase::TimebaseProvider * timebaseProvider READ
      timebaseProvider CONSTANT)
  Q_PROPERTY (
    zrythm::structure::tracks::PlaybackCacheActivityTracker *
      playbackCacheActivityTracker READ playbackCacheActivityTracker CONSTANT)
  Q_PROPERTY (
    zrythm::dsp::MidiPort * trackProcessorMidiOut READ trackProcessorMidiOut
      CONSTANT)
  QML_ELEMENT
  QML_UNCREATABLE ("")
public:
  DEFINE_UUID_IDENTITY (TrackUuid)
  using PluginUuid = plugins::Plugin::Uuid;
  using PortType = dsp::PortType;
  using ArrangerObject = structure::arrangement::ArrangerObject;
  using ArrangerObjectPtrVariant =
    structure::arrangement::ArrangerObjectPtrVariant;
  using Color = utils::Color;

  enum class Type
  {
    /**
     * Instrument tracks must have an Instrument plugin at the first slot and
     * they produce audio output.
     */
    Instrument,

    /**
     * Audio tracks can record and contain audio clips. Other than that their
     * channel strips are similar to buses.
     */
    Audio,

    /**
     * The master track is a special type of group track.
     */
    Master,

    /**
     * The chord track contains chords that can be used to modify midi in real
     * time or to color the piano roll.
     */
    Chord,

    /**
     * Marker Track's contain named markers at specific Position's in the song.
     */
    Marker,

    /**
     * Buses are channels that receive audio input and have effects on their
     * channel strip. They are similar to Group Tracks, except that they
     * cannot be routed to directly. Buses are used for send effects.
     */
    AudioBus,

    /**
     * Group Tracks are used for grouping audio signals, for example routing
     * multiple drum tracks to a "Drums" group track. Like buses, they only
     * contain effects but unlike buses they can be routed to.
     */
    AudioGroup,

    /**
     * Midi tracks can only have MIDI effects in the strip and produce MIDI
     * output that can be routed to instrument channels or hardware.
     */
    Midi,

    /** Same with audio bus but for MIDI signals. */
    MidiBus,

    /** Same with audio group but for MIDI signals. */
    MidiGroup,

    /** Foldable track used for visual grouping. */
    Folder,
  };
  Q_ENUM (Type)

  static constexpr int MIN_HEIGHT = 26;
  static constexpr int DEF_HEIGHT = 52;

  static bool
  type_can_have_clip_type (Type type, ArrangerObject::Type clip_type)
  {
    switch (clip_type)
      {
      case ArrangerObject::Type::AudioClip:
        return type == Type::Audio;
      case ArrangerObject::Type::MidiClip:
        return type == Type::Midi || type == Type::Instrument;
      case ArrangerObject::Type::ChordClip:
        return type == Type::Chord;
      case ArrangerObject::Type::AutomationClip:
        return true;
      default:
        throw std::runtime_error ("Invalid clip type");
      }
  }

  static constexpr bool type_is_foldable (Type type)
  {
    return type == Type::Folder || type == Type::AudioGroup
           || type == Type::MidiGroup;
  }

  static constexpr bool type_is_copyable (Type type)
  {
    return type != Type::Master && type != Type::Chord && type != Type::Marker;
  }

  /**
   * Returns whether a track of the given type should be deletable by the user.
   */
  static constexpr bool type_is_deletable (Type type)
  {
    return type_is_copyable (type);
  }

  static Type type_get_from_plugin_descriptor (
    const zrythm::plugins::PluginDescriptor &descr);

  static consteval bool type_has_mono_compat_switch (const Type tt)
  {
    return tt == Type::AudioGroup || tt == Type::Master;
  }

  /**
   * Returns if clips in tracks from @p type1 can be moved to @p type2.
   */
  static constexpr bool
  type_is_compatible_for_moving (const Type type1, const Type type2)
  {
    return type1 == type2 || (type1 == Type::Midi && type2 == Type::Instrument)
           || (type1 == Type::Instrument && type2 == Type::Midi);
  }

  /**
   * Returns if the Track should have a piano roll.
   */
  [[gnu::const]]
  static constexpr bool type_has_piano_roll (const Type type)
  {
    return type == Type::Midi || type == Type::Instrument;
  }

  /**
   * Returns if the Track should have an inputs selector.
   */
  static constexpr bool type_has_inputs (const Type type)
  {
    return type == Type::Midi || type == Type::Instrument || type == Type::Audio;
  }

  /**
   * @brief Returns if the Track can be a direct route target.
   *
   * @param type
   * @return true
   * @return false
   */
  static constexpr bool type_can_be_group_target (const Type type)
  {
    return type == Type::AudioGroup || type == Type::MidiGroup
           || type == Type::Instrument || type == Type::Master;
  }

  /**
   * @brief Returns if the Track can be a channel send destination.
   *
   * This is the group target set plus the bus tracks: bus tracks cannot
   * be direct route targets but can receive sends.
   */
  static constexpr bool type_can_be_send_target (const Type type)
  {
    return type_can_be_group_target (type) || type == Type::AudioBus
           || type == Type::MidiBus;
  }

  static constexpr bool type_can_have_automation (const Type type)
  {
    return type == Type::Instrument || type == Type::Audio || type == Type::Master
           || type == Type::Chord || type == Type::AudioBus
           || type == Type::AudioGroup || type == Type::Midi
           || type == Type::MidiBus || type == Type::MidiGroup;
  }

  static constexpr bool type_can_have_lanes (const Type type)
  {
    return type == Type::Instrument || type == Type::Audio || type == Type::Midi;
  }

  template <typename T> static consteval Type get_type_for_class ()
  {
    if constexpr (std::is_same_v<T, MidiTrack>)
      {
        return Type::Midi;
      }
    else if constexpr (std::is_same_v<T, AudioTrack>)
      {
        return Type::Audio;
      }
    else if constexpr (std::is_same_v<T, ChordTrack>)
      {
        return Type::Chord;
      }
    else if constexpr (std::is_same_v<T, InstrumentTrack>)
      {
        return Type::Instrument;
      }
    else if constexpr (std::is_same_v<T, AudioBusTrack>)
      {
        return Type::AudioBus;
      }
    else if constexpr (std::is_same_v<T, MidiBusTrack>)
      {
        return Type::MidiBus;
      }
    else if constexpr (std::is_same_v<T, MasterTrack>)
      {
        return Type::Master;
      }
    else if constexpr (std::is_same_v<T, MarkerTrack>)
      {
        return Type::Marker;
      }
    else if constexpr (std::is_same_v<T, FolderTrack>)
      {
        return Type::Folder;
      }
    else if constexpr (std::is_same_v<T, AudioGroupTrack>)
      {
        return Type::AudioGroup;
      }
    else if constexpr (std::is_same_v<T, MidiGroupTrack>)
      {
        return Type::MidiGroup;
      }
    else
      {
        static_assert (utils::dependent_false_v<T>, "Unknown track type");
      }
  }

public:
  ~Track () override;
  Q_DISABLE_COPY_MOVE (Track)

protected:
  enum class TrackFeatures : std::uint8_t
  {
    Modulators = 1 << 0,
    Automation = 1 << 1,
    Lanes = 1 << 2,
    Recording = 1 << 3,
    PianoRoll = 1 << 4,
  };
  MAGIC_ENUM_DEFINE_FRIEND_BITWISE_OPERATORS (TrackFeatures);

  /**
   * Constructor to be used by subclasses.
   */
  Track (
    Type                    type,
    std::optional<PortType> in_signal_type,
    std::optional<PortType> out_signal_type,
    TrackFeatures           enabled_features,
    BaseTrackDependencies   dependencies);

public:
  bool has_piano_roll () const { return type_has_piano_roll (type_); }

  bool is_folder () const { return type_ == Type::Folder; }
  bool is_audio_group () const { return type_ == Type::AudioGroup; }
  bool is_midi_group () const { return type_ == Type::MidiGroup; }
  bool is_audio_bus () const { return type_ == Type::AudioBus; }
  bool is_midi_bus () const { return type_ == Type::MidiBus; }
  bool is_chord () const { return type_ == Type::Chord; }
  bool is_marker () const { return type_ == Type::Marker; }
  bool is_audio () const { return type_ == Type::Audio; }
  bool is_instrument () const { return type_ == Type::Instrument; }
  bool is_midi () const { return type_ == Type::Midi; }
  bool is_master () const { return type_ == Type::Master; }

  // ========================================================================
  // QML Interface
  // ========================================================================

  Type type () const { return type_; }

  AutomationTracklist * automationTracklist () const
  {
    return automation_tracklist_.get ();
  }

  QString name () const { return name_.to_qstring (); }
  void    setName (const QString &name)
  {
    const auto name_str = utils::Utf8String::from_qstring (name);
    if (name_ == name_str)
      return;

    set_name (name_str);
    Q_EMIT nameChanged (name);
  }
  Q_SIGNAL void nameChanged (const QString &name);

  /**
   * @brief Returns the user-set color, or an invalid color when none is
   * set.
   */
  QColor color () const { return color_ ? color_->to_qcolor () : QColor (); }
  void   setColor (const QColor &color);

  /** True when the user set a color overriding the type default. */
  bool useColor () const { return color_.has_value (); }

  Q_INVOKABLE void unsetColor ();

  /**
   * @brief Returns the stored color state used by undo commands.
   *
   * A nullopt means the track uses its type default color.
   */
  std::optional<Color> stored_color () const { return color_; }
  void                 set_stored_color (std::optional<Color> color);
  Q_SIGNAL void        colorChanged (const QColor &color);
  Q_SIGNAL void        useColorChanged (bool use_color);

  QString comment () const { return comment_.to_qstring (); }
  void    setComment (const QString &comment)
  {
    const auto comment_str = utils::Utf8String::from_qstring (comment);
    if (comment_ == comment_str)
      return;

    comment_ = comment_str;
    Q_EMIT commentChanged (comment);
  }
  Q_SIGNAL void commentChanged (const QString &comment);

  bool visible () const { return visible_; }
  void setVisible (bool visible)
  {
    if (visible_ == visible)
      return;

    visible_ = visible;
    Q_EMIT visibleChanged (visible);
  }
  Q_SIGNAL void visibleChanged (bool visible);

  bool enabled () const { return enabled_; }
  void setEnabled (bool enabled)
  {
    if (enabled_ == enabled)
      return;
    set_enabled (enabled);
    Q_EMIT enabledChanged (enabled);
  }
  Q_SIGNAL void enabledChanged (bool enabled);

  double height () const { return main_height_; }
  void   setHeight (double height)
  {
    if (utils::values_equal_for_qproperty_type (height, main_height_))
      return;

    height = std::max (static_cast<double> (Track::MIN_HEIGHT), height);
    main_height_ = height;
    Q_EMIT heightChanged (height);
  }
  Q_SIGNAL void heightChanged (double height);

  double fullVisibleHeight () const { return get_full_visible_height (); }
  Q_SIGNAL void fullVisibleHeightChanged ();

  QString icon () const { return icon_name_.to_qstring (); }
  void    setIcon (const QString &icon)
  {
    const auto icon_str = utils::Utf8String::from_qstring (icon);
    if (icon_name_ == icon_str)
      {
        return;
      }
    icon_name_ = icon_str;
    Q_EMIT iconChanged (icon);
  }
  Q_SIGNAL void iconChanged (const QString &icon);

  Channel * channel () const { return channel_.get (); }

  plugins::PluginGroup * modulators () const { return modulators_.get (); }

  /**
   * @brief Returns whether a plugin matching @p descriptor can be added
   * directly to this track.
   *
   * Instruments are only hosted by instrument tracks, MIDI modifiers by
   * channels with MIDI input, audio effects by channels with audio output,
   * and modulators by tracks that own a modulator rack. Returns false for a
   * null descriptor.
   */
  Q_INVOKABLE bool
  canHostPlugin (const plugins::PluginDescriptor * descriptor) const;

  /**
   * @brief Returns whether this track can hold plugins of the kind @p
   * type in the group of that kind, as canHostPlugin() states per
   * descriptor.
   */
  [[nodiscard]] bool
  can_host_plugin_of_type (plugins::PluginGroup::DeviceGroupType type) const;

  /**
   * @brief Returns the plugin groups holding the track's plugins: the
   * channel's groups (MIDI FX, instruments, inserts) followed by the
   * modulator rack.
   *
   * Groups the track does not own are omitted.
   */
  std::vector<plugins::PluginGroup *> plugin_groups () const;

  TrackLaneList * lanes () const { return lanes_.get (); }

  dsp::ProcessorParameter * recordingParam () const;
  dsp::ProcessorParameter * monitorParam () const;

  PianoRollTrackMixin * pianoRollTrackMixin () const
  {
    return piano_roll_track_mixin_.get ();
  }

  bool          clipLauncherMode () const { return clip_launcher_mode_; }
  void          setClipLauncherMode (bool mode);
  Q_SIGNAL void clipLauncherModeChanged (bool mode);

  dsp::TimebaseProvider * timebaseProvider ()
  {
    return timebase_provider_.get ();
  }

  // cache activity tracking
  [[nodiscard]] PlaybackCacheActivityTracker *
  playbackCacheActivityTracker () const
  {
    return playback_cache_activity_tracker_.get ();
  }

  dsp::MidiPort * trackProcessorMidiOut () const;

  /**
   * @brief To be connected to to notify of any changes to the playable content,
   * like MIDI or audio events.
   *
   * This will request new caches to be generated for the track processor.
   */
  Q_INVOKABLE void
  regeneratePlaybackCaches (utils::ExpandableTickRange affectedRange);

  // ========================================================================

  // bool has_lanes () const { return type_has_lanes (type_); }

  bool is_deletable () const { return type_is_deletable (type_); }
  bool is_copyable () const { return type_is_copyable (type_); }
  bool has_automation () const { return automationTracklist () != nullptr; }

  /**
   * Returns the full visible height (main height + height of all visible
   * automation tracks + height of all visible lanes).
   */
  double get_full_visible_height () const;

  bool multiply_heights (double multiplier, bool visible_only, bool check_only);

  bool can_be_group_target () const { return type_can_be_group_target (type_); }

  /**
   * @brief Sets a default name for this track (based on its type).
   */
  void set_default_name ();

  template <arrangement::ClipObject ClipT>
  auto generate_name_for_clip (
    const ClipT      &clip,
    AutomationTrack * automation_track = nullptr)
  {
    auto ret = get_name ();
    if constexpr (std::is_same_v<ClipT, arrangement::AutomationClip>)
      {
        assert (automation_track != nullptr);
        ret = utils::Utf8String::from_utf8_encoded_string (
          fmt::format (
            "{} - {}", get_name (),
            utils::Utf8String::from_qstring (
              automation_track->parameter ()->label ())));
      }
    return ret;
  }

  /**
   * @brief Appends all the timeine objects in the track to @p objects.
   */
  void collect_timeline_objects (
    std::vector<ArrangerObjectPtrVariant> &objects) const;

  bool contains_uninstantiated_plugin () const;

  /**
   * Getter for the track name.
   */
  utils::Utf8String get_name () const { return name_; };

  auto input_signal_type () const { return in_signal_type_; }
  auto output_signal_type () const { return out_signal_type_; }

  /**
   * Returns the MIDI channel that this clip should be played on, starting
   * from 1.
   */
  uint8_t get_midi_ch (const arrangement::MidiClip &midi_clip) const;

  /**
   * Fills in the given array with all plugins in the track.
   */
  void
  collect_plugins (std::vector<plugins::PluginUuidReference> &plugins) const;

  utils::Utf8String get_full_designation_for_port (const dsp::Port &port) const;

  /**
   * @brief Adds basic automation tracks.
   *
   * This only adds automation tracks for a few commonly used parameters. When
   * the user selects an automatable parameter to automate that does not have
   * automation tracks yet, automation tracks should be created lazily.
   */
  void generate_basic_automation_tracks ();

  auto &get_registry () const { return base_dependencies_.registry_; }
  auto &get_registry () { return base_dependencies_.registry_; }

  TrackProcessor * get_track_processor () const { return processor_.get (); }

  auto get_icon_name () const { return icon_name_; }

protected:
  friend void
  init_from (Track &obj, const Track &other, utils::ObjectCloneType clone_type);

  void generate_automation_tracks_for_processor (
    std::vector<AutomationTrackUuidReference> &ats,
    const dsp::ProcessorBase                  &processor)
  {
    structure::tracks::generate_automation_tracks_for_processor (
      ats, processor, base_dependencies_.tempo_map_,
      base_dependencies_.registry_, timebaseProvider ());
  }

  /**
   * @brief Implementations with a processor must call this in their constructor.
   *
   * The processor gets the capabilities that match the track, and the current
   * name, enabled state and MIDI input settings of the track.
   */
  [[nodiscard]] utils::TypedUuidReference<TrackProcessor>
  make_track_processor ();

  /**
   * @brief Called by @ref collect_timeline_objects to collect any additional
   * objects not handled by this class (such as markers and scales).
   */
  virtual void collect_additional_timeline_objects (
    std::vector<ArrangerObjectPtrVariant> &objects) const
  {
  }

private:
  static constexpr auto kNameKey = "name"sv;
  static constexpr auto kIconNameKey = "iconName"sv;
  static constexpr auto kVisibleKey = "visible"sv;
  static constexpr auto kMainHeightKey = "mainHeight"sv;
  static constexpr auto kEnabledKey = "enabled"sv;
  static constexpr auto kColorKey = "color"sv;
  static constexpr auto kInputSignalTypeKey = "inSignalType"sv;
  static constexpr auto kOutputSignalTypeKey = "outSignalType"sv;
  static constexpr auto kCommentKey = "comment"sv;
  static constexpr auto kFrozenClipIdKey = "frozenClipId"sv;
  static constexpr auto kProcessorKey = "processor"sv;
  static constexpr auto kAutomationTracklistKey = "automationTracklist"sv;
  static constexpr auto kChannelKey = "channel"sv;
  static constexpr auto kModulatorsKey = "modulators"sv;
  static constexpr auto kPianoRollKey = "pianoRoll"sv;
  static constexpr auto kClipLauncherModeKey = "clipLauncherMode"sv;
  static constexpr auto kTimebaseKey = "timebase"sv;
  friend void           to_json (nlohmann::json &j, const Track &track);
  friend void           from_json (const nlohmann::json &j, Track &track);

  /** Assigns the name of the track and of its channel and processor. */
  void set_name (const utils::Utf8String &name);

  /** Assigns the enabled state of the track and of its processor. */
  void set_enabled (bool enabled);

  [[nodiscard]] utils::QObjectUniquePtr<AutomationTracklist>
                                                 make_automation_tracklist ();
  [[nodiscard]] utils::QObjectUniquePtr<Channel> make_channel ();
  [[nodiscard]] utils::QObjectUniquePtr<plugins::PluginGroup>
                                                       make_modulators ();
  [[nodiscard]] utils::QObjectUniquePtr<TrackLaneList> make_lanes ();
  [[nodiscard]] utils::QObjectUniquePtr<PianoRollTrackMixin>
  make_piano_roll_track_mixin ();

  /**
   * @brief Creates the cache request scheduler and connects its signals.
   *
   * Called automatically by make_track_processor(). Must be called exactly once.
   */
  void init_cache_scheduler ();

  /**
   * @brief Initializes the playback cache activity tracker.
   *
   * Called automatically by make_track_processor() after the scheduler is
   * created. The processor is passed directly since it hasn't been assigned
   * to processor_ yet at this point.
   */
  void init_playback_cache_activity_tracker (TrackProcessor &proc);

protected:
  BaseTrackDependencies base_dependencies_;

  /** The type of track this is. */
  Type type_{};

  TrackFeatures features_{};

  /** Track name, used in channel too. */
  utils::Utf8String name_;

  /** Icon name of the track. */
  utils::Utf8String icon_name_;

  /** Whole Track is visible or not. */
  bool visible_ = true;

  /** Height of the main part (without lanes). */
  double main_height_{ DEF_HEIGHT };

  /**
   * Active (enabled) or not.
   *
   * Disabled tracks should be ignored in routing.
   * Similar to Plugin.enabled (bypass).
   */
  bool enabled_ = true;

  /**
   * User-set track color.
   *
   * When unset, the track is drawn with its type-derived default color.
   */
  std::optional<Color> color_;

  /**
   * The input signal type (eg audio bus tracks have audio input signals).
   */
  std::optional<PortType> in_signal_type_;

  /**
   * The output signal type (eg midi tracks have MIDI output signals).
   */
  std::optional<PortType> out_signal_type_;

  /** User comments. */
  utils::Utf8String comment_;

  /**
   * @brief Pool ID of the clip if track is frozen (unset if not frozen).
   *
   * Currently unused.
   */
  std::optional<dsp::FileAudioSourceUuidReference> frozen_clip_id_;

  /**
   * @brief Automation tracks, if track is automatable.
   */
  utils::QObjectUniquePtr<AutomationTracklist> automation_tracklist_;

  /**
   * The TrackProcessor, used for processing.
   *
   * This is the starting point when processing a Track. Tracks that want to be
   * part of the DSP graph as signal producers must have this.
   *
   * It is registered in the processing registry of the dependencies of the
   * track, which owns it.
   *
   * @see Channel for additional DSP graph functionality.
   */
  utils::TypedUuidReference<TrackProcessor> processor_;

  /**
   * @brief Channel for this track, if any.
   */
  utils::QObjectUniquePtr<Channel> channel_;

  /** Modulators. */
  utils::QObjectUniquePtr<plugins::PluginGroup> modulators_;

  utils::QObjectUniquePtr<TrackLaneList> lanes_;

  utils::QObjectUniquePtr<PianoRollTrackMixin> piano_roll_track_mixin_;

  /**
   * @brief Debouncer/scheduler of audio/MIDI cache requests.
   */
  utils::QObjectUniquePtr<utils::PlaybackCacheScheduler>
    playable_content_cache_request_debouncer_;

  bool clip_launcher_mode_{};
  utils::QObjectUniquePtr<PlaybackCacheActivityTracker>
    playback_cache_activity_tracker_;

  utils::QObjectUniquePtr<dsp::TimebaseProvider> timebase_provider_;

  BOOST_DESCRIBE_CLASS (
    Track,
    (utils::UuidIdentifiableObject),
    (),
    (type_,
     name_,
     visible_,
     main_height_,
     enabled_,
     color_,
     in_signal_type_,
     out_signal_type_,
     comment_,
     automation_tracklist_,
     processor_,
     channel_,
     modulators_,
     lanes_,
     piano_roll_track_mixin_,
     clip_launcher_mode_),
    ())
};

using TrackUuidReference = utils::TypedUuidReference<Track>;

struct FinalTrackDependencies : public BaseTrackDependencies
{
  /**
   * @brief Creates the dependencies of a track.
   *
   * @param render_worker Finishes the renders of the timeline audio clips
   * of the track that stretch audio. The default worker finishes them on
   * the thread that requests the cache.
   */
  FinalTrackDependencies (
    const dsp::TempoMapWrapper                     &tempo_map,
    utils::IObjectRegistry                         &registry,
    TrackRecordingCallback                          recording_callback,
    utils::ObjectRegistry                          &processing_registry,
    std::shared_ptr<arrangement::AudioRenderWorker> render_worker =
      arrangement::make_inline_audio_render_worker ())
      : BaseTrackDependencies{
          tempo_map, registry, std::move (recording_callback),
          processing_registry, std::move (render_worker)
        }
  {
  }

  BaseTrackDependencies to_base_dependencies ()
  {
    return static_cast<BaseTrackDependencies> (*this); // NOLINT
  }
};

} // namespace zrythm::structure::tracks
