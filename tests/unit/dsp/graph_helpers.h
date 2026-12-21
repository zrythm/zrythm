// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cassert>
#include <functional>

#include "dsp/graph_node.h"
#include "dsp/graph_scheduler.h"
#include "dsp/itransport.h"
#include "dsp/tempo_map.h"
#include "utils/typed_uuid_reference.h"
#include "utils/utf8_string.h"
#include "utils/uuid_identifiable_object.h"
#include "utils/uuid_reference.h"

#include <gmock/gmock.h>

namespace zrythm::dsp::graph_test
{
class MockProcessable : public zrythm::dsp::graph::IProcessable
{
public:
  MOCK_METHOD (utils::Utf8String, get_node_name, (), (const, override));
  MOCK_METHOD (
    units::sample_u32_t,
    get_single_playback_latency,
    (),
    (const, override));
  MOCK_METHOD (
    void,
    prepare_for_processing_impl,
    (units::sample_rate_t, units::sample_u32_t),
    (override));
  MOCK_METHOD (
    void,
    process_block,
    (const graph::NodeWiring &,
     dsp::graph::ProcessBlockInfo,
     const dsp::ITransport &,
     const dsp::TempoMap &),
    (noexcept, override));
  MOCK_METHOD (void, release_resources, (), (override));
};

class MockTransport : public zrythm::dsp::ITransport
{
public:
  MOCK_METHOD (
    (std::pair<units::sample_t, units::sample_t>),
    loop_range_positions,
    (),
    (const, noexcept, override));
  MOCK_METHOD (
    (std::pair<units::sample_t, units::sample_t>),
    punch_range_positions,
    (),
    (const, noexcept, override));
  MOCK_METHOD (PlayState, play_state, (), (const, noexcept, override));
  MOCK_METHOD (
    units::sample_t,
    playhead_position_in_audio_thread,
    (),
    (const, noexcept, override));
  MOCK_METHOD (bool, loop_enabled, (), (const, noexcept, override));
  MOCK_METHOD (bool, punch_enabled, (), (const, noexcept, override));
  MOCK_METHOD (bool, recording_enabled, (), (const, noexcept, override));
  MOCK_METHOD (
    units::sample_t,
    recording_preroll_frames_remaining,
    (),
    (const, noexcept, override));
  MOCK_METHOD (
    units::sample_t,
    metronome_countin_frames_remaining,
    (),
    (const, noexcept, override));
};

DEFINE_UUID_TYPE (RegisteredProcessableUuid)

/** A processable that is a registered object, as the processables of a
 * project are. */
class RegisteredProcessable final
    : public utils::UuidIdentifiableObject,
      public graph::IProcessable
{
public:
  DEFINE_UUID_IDENTITY (RegisteredProcessableUuid)

  utils::Utf8String get_node_name () const override
  {
    return utils::Utf8String (u8"registered");
  }

  void process_block (
    const graph::NodeWiring &,
    dsp::graph::ProcessBlockInfo,
    const dsp::ITransport &,
    const dsp::TempoMap &) noexcept override
  {
    if (on_process_)
      {
        on_process_ ();
      }
  }

  /** Called by every process call while set. */
  std::function<void ()> on_process_;
};

/** Returns the processable that @p reference points to. */
inline RegisteredProcessable &
get_registered_processable (
  const utils::TypedUuidReference<RegisteredProcessable> &reference)
{
  auto * processable =
    dynamic_cast<RegisteredProcessable *> (reference.get_object_base ());
  assert (processable != nullptr);
  return *processable;
}

/**
 * @brief A take function for a graph whose processables are not
 * registered objects: it takes no reference.
 *
 * @param registry A registry that outlives the returned function.
 */
inline graph::GraphScheduler::TakeReferenceFunc
take_no_reference (utils::IObjectRegistry &registry)
{
  return [&registry] (graph::IProcessable &) {
    return utils::UuidReference (registry);
  };
}
}
