// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "dsp/dummy_hardware_midi_interface.h"

namespace zrythm::dsp
{

void
DummyHardwareMidiInterface::set_device_change_callback (
  std::optional<DeviceChangeCallback>)
{
}

IHardwareMidiInterface::BufferMap
DummyHardwareMidiInterface::device_buffers () const
{
  return {};
}

} // namespace zrythm::dsp
