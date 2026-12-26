// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <QMetaType>

#include <au/au.hh>
#include <au/units/minutes.hh>
#include <fmt/format.h>

namespace zrythm::units
{

// Define base dimensions using unique indices based on Unix epoch timestamps
// for uniqueness
struct SampleBaseDim : au::base_dim::BaseDimension<1737814550>
{
};
struct TickBaseDim : au::base_dim::BaseDimension<1737814551>
{
};
struct ChannelBaseDim : au::base_dim::BaseDimension<1777738085>
{
};

// Define sample unit with its own dimension
struct Sample : au::UnitImpl<au::Dimension<SampleBaseDim>>
{
  static constexpr const char label[] = "sample";
};
constexpr auto sample = au::SingularNameFor<Sample>{};
constexpr auto samples = au::QuantityMaker<Sample>{};

// Define sample quantity types
using sample_t = au::QuantityI64<Sample>;
using sample_u32_t = au::QuantityU32<Sample>;
using sample_u64_t = au::QuantityU64<Sample>;
using precise_sample_t = au::QuantityD<Sample>;

// Define tick unit with its own dimension
struct Tick : au::UnitImpl<au::Dimension<TickBaseDim>>
{
  static constexpr const char label[] = "tick";
};
constexpr auto tick = au::SingularNameFor<Tick>{};
constexpr auto ticks = au::QuantityMaker<Tick>{};

// Define tick quantity types
using tick_t = au::QuantityI64<Tick>;
using precise_tick_t = au::QuantityD<Tick>;

// Define channel count unit with its own dimension
struct ChannelCount : au::UnitImpl<au::Dimension<ChannelBaseDim>>
{
  static constexpr const char label[] = "channel";
};
constexpr auto channel = au::SingularNameFor<ChannelCount>{};
constexpr auto channels = au::QuantityMaker<ChannelCount>{};

// Define channel count quantity types
using channel_count_t = au::Quantity<ChannelCount, uint8_t>;

// Define PPQ constant (960 ticks per quarter note)
constexpr tick_t PPQ = ticks (960);

// Define quarter_note unit as 960 ticks using unit expression
struct QuarterNote : decltype (Tick{} * au::mag<PPQ.in (units::ticks)> ())
{
  static constexpr const char label[] = "quarterNote";
};
constexpr auto quarter_note = au::SingularNameFor<QuarterNote>{};
constexpr auto quarter_notes = au::QuantityMaker<QuarterNote>{};
using quarter_note_t = au::QuantityD<QuarterNote>;

// Define BPM as quarter notes per minute (compound unit in TickDim × TimeDim⁻¹).
//
// In MIDI and virtually all DAWs, "BPM" means quarter notes per minute,
// independent of time signature. The time signature's denominator only affects
// the bar:beat grid (e.g. 4/4 → 4 quarter-note beats per bar, 6/8 → 2
// dotted-quarter beats per bar) but never changes the wall-clock tempo. So a
// single "quarter note" beat unit covers all practical cases without needing a
// separate beat_type parameter.
struct BPM : decltype (QuarterNote{} / au::Minutes{})
{
  static constexpr const char label[] = "bpm";
};
constexpr auto bpm = au::QuantityMaker<BPM>{};
using bpm_t = au::QuantityD<BPM>;

// Define sample rate as a compound unit (samples per second)
using SampleRate = decltype (Sample{} / au::Seconds{});
constexpr auto sample_rate = samples / au::second;
using sample_rate_t = au::QuantityI<SampleRate>;
using precise_sample_rate_t = au::QuantityD<SampleRate>;

// Define precise second using Au's built-in seconds
constexpr auto seconds = au::seconds;
using precise_second_t = au::QuantityD<au::Seconds>;
} // namespace zrythm::units

Q_DECLARE_METATYPE (zrythm::units::sample_t)

// Formatter for Au quantities
template <typename U, typename R>
struct fmt::formatter<::au::Quantity<U, R>>
    : ::au::QuantityFormatter<U, R, ::fmt::formatter>
{
};
