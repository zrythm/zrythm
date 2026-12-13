// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

namespace zrythm::dsp
{

/**
 * @brief Audio geometry of a single pool block.
 */
struct AudioBlockFormat
{
  uint16_t channels{};
  uint32_t sample_rate{};
  uint32_t frame_count{};
};

/**
 * @brief Losslessly compresses planar float32 samples with WavPack.
 *
 * @param planar_samples Planar float32 samples, one plane of @c frame_count
 * samples per channel. Must contain @c channels * frame_count elements.
 * @param format Block channel count, sample rate, and frame count. All fields
 * must be positive.
 * @return Compressed WavPack byte stream, or an error message on failure.
 */
[[nodiscard]] std::expected<std::vector<unsigned char>, std::string>
compress_audio_block_wavpack (
  std::span<const float> planar_samples,
  AudioBlockFormat       format);

/**
 * @brief Losslessly decompresses a WavPack byte stream into planar float32
 * samples.
 *
 * Verifies block checksums, lossless float32 mode, stream geometry, decoded
 * frame count, zero decoder errors, and full consumption of the input bytes.
 *
 * @param encoded Compressed WavPack byte stream.
 * @param expected_format Expected channel count, sample rate, and frame count.
 * All fields must be positive.
 * @return Decompressed planar float32 samples (@c channels * frame_count
 * elements), or an error message on failure.
 */
[[nodiscard]] std::expected<std::vector<float>, std::string>
decompress_audio_block_wavpack (
  std::span<const unsigned char> encoded,
  AudioBlockFormat               expected_format);

} // namespace zrythm::dsp
