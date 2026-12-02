// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <optional>

#include "dsp/hardware_midi_interface.h"

namespace zrythm::dsp
{

/**
 * @brief A MIDI interface without devices.
 *
 * device_buffers() is always empty and the device change callback
 * never runs, so the engine opens no MIDI hardware.
 */
class DummyHardwareMidiInterface final : public IHardwareMidiInterface
{
public:
  void
  set_device_change_callback (std::optional<DeviceChangeCallback> cb) override;

  [[nodiscard]] BufferMap device_buffers () const override;
};

} // namespace zrythm::dsp
