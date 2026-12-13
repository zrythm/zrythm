// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <numbers>
#include <random>
#include <ranges>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "dsp/audio_block_store.h"
#include "dsp/audio_pool.h"
#include "dsp/file_audio_source.h"
#include "utils/audio.h"
#include "utils/io_utils.h"
#include "utils/object_registry.h"
#include "utils/qt.h"
#include "utils/registry_utils.h"
#include "utils/units.h"
#include "utils/utf8_string.h"

#include <benchmark/benchmark.h>
#include <fmt/format.h>
#include <nlohmann/json.hpp>

namespace zrythm::dsp
{

namespace
{

constexpr auto kSourceRate = units::sample_rate (44100);
constexpr auto kTargetRate = units::sample_rate (48000);
constexpr int  kChannels = 2;

/**
 * Isolated per-iteration state for a cold AudioPool::init_loaded() run.
 *
 * Members are ordered so the pool and source references release before the
 * registry, and the temporary directory is removed last.
 */
struct RunState
{
  std::unique_ptr<QTemporaryDir>            temp_dir;
  std::filesystem::path                     pool_dir;
  utils::ObjectRegistry                     registry;
  std::vector<FileAudioSourceUuidReference> refs;
  std::unique_ptr<AudioPool>                pool;
};

/**
 * Generates deterministic stereo tones with low-level noise unique to
 * @p source_index, so blocks have distinct content hashes and WavPack
 * compresses realistic audio.
 */
utils::audio::AudioBuffer
make_source_audio (int num_frames, size_t source_index)
{
  utils::audio::AudioBuffer buf (kChannels, num_frames);
  std::mt19937              rng (
    static_cast<uint32_t> (0x9E3779B9U + source_index * 2654435761U));
  std::uniform_real_distribution<float> noise (-0.015f, 0.015f);

  const float sample_rate =
    static_cast<float> (kSourceRate.in (units::sample_rate));
  const float base_freq =
    110.0f + static_cast<float> (source_index % 16) * 37.5f;
  const float two_pi = 2.0f * std::numbers::pi_v<float>;
  const float step_l = two_pi * base_freq / sample_rate;
  const float step_r = two_pi * (base_freq * 1.003f) / sample_rate;
  const float mod_step = two_pi * 1.7f / sample_rate;

  auto * left = buf.getWritePointer (0);
  auto * right = buf.getWritePointer (1);
  float  phase_l = 0.0f;
  float  phase_r = 0.3f;
  float  mod_phase = 0.0f;
  for (const auto frame : std::views::iota (0, num_frames))
    {
      const float env = 0.45f + 0.35f * std::sin (mod_phase);
      const float sample_l =
        env * (0.6f * std::sin (phase_l) + 0.25f * std::sin (2.0f * phase_l))
        + noise (rng);
      const float sample_r =
        env * (0.6f * std::sin (phase_r) + 0.25f * std::sin (3.0f * phase_r))
        + noise (rng);
      left[frame] = sample_l;
      right[frame] = sample_r;

      phase_l += step_l;
      phase_r += step_r;
      mod_phase += mod_step;
      if (phase_l > two_pi)
        phase_l -= two_pi;
      if (phase_r > two_pi)
        phase_r -= two_pi;
      if (mod_phase > two_pi)
        mod_phase -= two_pi;
    }

  return buf;
}

/**
 * Links or copies every block file from @p src_dir into @p dest_dir.
 *
 * Existing block files are read-only during rematerialization, so hard links
 * avoid rewriting the fixture blocks before each iteration while keeping every
 * run isolated in its own directory.
 */
void
populate_blocks_directory (
  const std::filesystem::path &src_dir,
  const std::filesystem::path &dest_dir)
{
  std::filesystem::create_directories (dest_dir);
  for (const auto &entry : std::filesystem::directory_iterator (src_dir))
    {
      if (!entry.is_regular_file ())
        {
          continue;
        }
      const auto      dest_path = dest_dir / entry.path ().filename ();
      std::error_code ec;
      std::filesystem::create_hard_link (entry.path (), dest_path, ec);
      if (ec)
        {
          utils::io::copy_file (dest_path, entry.path ());
        }
    }
}

/** Returns whether every source holds frames at the target rate. */
bool
verify_rematerialized (const std::vector<FileAudioSourceUuidReference> &refs)
{
  return std::ranges::all_of (refs, [] (const FileAudioSourceUuidReference &ref) {
    const auto * src = ref.get_object_as<FileAudioSource> ();
    return (
      src->get_samplerate () == kTargetRate
      && src->get_num_frames () > units::samples (0));
  });
}

} // namespace

/**
 * @brief Measures AudioPool::init_loaded() on a 44.1 kHz to 48 kHz sample-rate
 * mismatch with different numbers of workers.
 *
 * SetUp builds a template set of flushed 44.1 kHz sources and serializes
 * their manifests once. Each timed iteration starts from fresh deserialized
 * sources, an empty AudioBlockStore read cache, and a clean pool directory
 * containing only the 44.1 kHz blocks.
 */
class AudioPoolInitLoadedBenchmark : public benchmark::Fixture
{
public:
  void SetUp (benchmark::State &state) override;
  void TearDown (benchmark::State &state) override;

protected:
  std::unique_ptr<RunState> prepare_run () const;

  std::unique_ptr<QTemporaryDir> template_dir_;
  std::filesystem::path          template_blocks_dir_;
  std::vector<nlohmann::json>    serialized_sources_;
};

void
AudioPoolInitLoadedBenchmark::SetUp (benchmark::State &state)
{
  const auto num_sources = static_cast<size_t> (state.range (0));
  const auto seconds_per_source = static_cast<int> (state.range (1));
  const int  frames_per_source =
    seconds_per_source * static_cast<int> (kSourceRate.in (units::sample_rate));

  template_dir_ = utils::io::make_tmp_dir ();
  const auto base_dir =
    utils::Utf8String::from_qstring (template_dir_->path ()).to_path ();
  const auto pool_dir = base_dir / "pool";
  template_blocks_dir_ = AudioPool::blocks_directory_of (pool_dir);

  utils::ObjectRegistry                     registry;
  std::vector<FileAudioSourceUuidReference> refs;
  refs.reserve (num_sources);

  AudioPool pool (
    registry, [pool_dir] { return pool_dir; }, [] { return kSourceRate; });
  const auto store = pool.get_block_store ();

  serialized_sources_.clear ();
  serialized_sources_.reserve (num_sources);
  for (const auto i : std::views::iota (size_t{ 0 }, num_sources))
    {
      auto audio = make_source_audio (frames_per_source, i);
      auto ref = utils::create_object<FileAudioSource> (
        registry, audio, FileAudioSource::BitDepth::BIT_DEPTH_32, kSourceRate,
        units::bpm (120.0),
        utils::Utf8String::from_utf8_encoded_string (
          fmt::format ("bench_source_{}", i)),
        nullptr);
      auto * src = ref.get_object_as<FileAudioSource> ();
      src->set_store (store);
      src->flush_tail ();
      serialized_sources_.emplace_back (*src);
      refs.push_back (std::move (ref));
    }
}

void
AudioPoolInitLoadedBenchmark::TearDown (benchmark::State &)
{
  serialized_sources_.clear ();
  template_blocks_dir_.clear ();
  template_dir_.reset ();
}

std::unique_ptr<RunState>
AudioPoolInitLoadedBenchmark::prepare_run () const
{
  auto run = std::make_unique<RunState> ();
  run->temp_dir = utils::io::make_tmp_dir ();
  const auto base_dir =
    utils::Utf8String::from_qstring (run->temp_dir->path ()).to_path ();
  run->pool_dir = base_dir / "pool";
  populate_blocks_directory (
    template_blocks_dir_, AudioPool::blocks_directory_of (run->pool_dir));

  run->refs.reserve (serialized_sources_.size ());
  for (const auto &manifest : serialized_sources_)
    {
      auto obj = utils::make_qobject_unique<FileAudioSource> (nullptr);
      manifest.get_to (*obj);
      const auto uuid = obj->get_uuid ();
      run->registry.register_object (*obj);
      obj.release ();
      run->refs.emplace_back (uuid, run->registry);
    }

  const auto pool_dir = run->pool_dir;
  run->pool = std::make_unique<AudioPool> (
    run->registry, [pool_dir] { return pool_dir; }, [] { return kTargetRate; });
  return run;
}

BENCHMARK_DEFINE_F (AudioPoolInitLoadedBenchmark, InitLoaded)
(benchmark::State &state)
{
  const auto max_workers = static_cast<unsigned> (state.range (2));

  for (auto _ : state)
    {
      state.PauseTiming ();
      auto run = prepare_run ();
      state.ResumeTiming ();

      run->pool->init_loaded (max_workers);

      state.PauseTiming ();
      const bool rematerialized = verify_rematerialized (run->refs);
      run.reset ();
      // SkipWithError() does not end this loop by itself.
      if (!rematerialized)
        {
          state.SkipWithError ("Source was not rematerialized to target rate");
          break;
        }
      state.ResumeTiming ();
    }
}

// Format: {num_sources, seconds_per_source, max_workers}
BENCHMARK_REGISTER_F (AudioPoolInitLoadedBenchmark, InitLoaded)
  ->Args ({ 16, 5, 1 })
  ->Args ({ 16, 5, 2 })
  ->Args ({ 16, 5, 4 })
  ->Args ({ 16, 5, 8 })
  ->Args ({ 8, 10, 1 })
  ->Args ({ 8, 10, 2 })
  ->Args ({ 8, 10, 4 })
  ->Args ({ 8, 10, 8 })
  ->Args ({ 32, 3, 1 })
  ->Args ({ 32, 3, 4 })
  ->Args ({ 32, 3, 8 })
  ->Unit (benchmark::kMillisecond)
  ->UseRealTime ();

} // namespace zrythm::dsp
