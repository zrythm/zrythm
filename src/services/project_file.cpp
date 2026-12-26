// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cassert>
#include <cstddef>
#include <exception>
#include <filesystem>
#include <new>
#include <string>
#include <unordered_set>
#include <utility>

#include "utils/format_qt.h"
#include <fmt/std.h>

#include "dsp/audio_block_store.h"
#include "dsp/audio_pool.h"
#include "dsp/engine.h"
#include "plugins/plugin_instantiation.h"
#include "services/project_file.h"
#include "services/project_serialization.h"
#include "structure/project/project.h"
#include "structure/project/project_path_provider.h"
#include "structure/project/project_ui_state.h"
#include "undo/undo_stack.h"
#include "utils/compression.h"
#include "utils/exceptions.h"
#include "utils/format.h"
#include "utils/io_utils.h"
#include "utils/logger.h"
#include "utils/utf8_string.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QFuture>
#include <QMetaObject>
#include <QObject>
#include <QPromise>
#include <QString>
#include <QtConcurrentRun>

#include <fmt/format.h>
#include <nlohmann/json.hpp>
#include <zstd.h>

using zrythm::utils::ZrythmException;

namespace zrythm::services
{

namespace
{
constexpr int kZstdCompressionLevel = 1;

// Progress stages of a save (0-100):
// 0-10: Creating directories
// 10-40: Writing recorded audio and serializing to JSON
// 40-70: Copying the referenced blocks into the target directory
// 70-90: Validating and writing the project file
// 90-100: Finalizing
constexpr int kStageCreateDirs = 10;
constexpr int kStageRecordedAudioWritten = 20;
constexpr int kStageSerialized = 40;
constexpr int kStageBlocksCopied = 70;
constexpr int kStageWriteFile = 90;
constexpr int kStageDone = 100;

/**
 * Copies the blocks of @p referenced_blocks into the pool of
 * @p target_blocks_dir and prunes that pool down to them when
 * @p is_backup. Nothing is copied when @p target_blocks_dir is
 * @p own_blocks_dir.
 *
 * The copy reports its progress to @p promise block by block, in the
 * stage from kStageSerialized to kStageBlocksCopied. The prune does
 * not run when @p promise is canceled.
 *
 * @return false when @p promise is canceled, else true.
 * @throw ZrythmException and std::filesystem::filesystem_error on I/O
 *   error.
 */
[[nodiscard]] bool
copy_blocks_to_target (
  const std::unordered_set<dsp::BlockId, dsp::BlockIdHash> &referenced_blocks,
  const std::filesystem::path                              &own_blocks_dir,
  const std::filesystem::path                              &target_blocks_dir,
  bool                                                      is_backup,
  QPromise<QString>                                        &promise)
{
  if (target_blocks_dir == own_blocks_dir)
    {
      return !promise.isCanceled ();
    }
  const bool copied = dsp::AudioPool::copy_referenced_blocks (
    referenced_blocks, own_blocks_dir, target_blocks_dir,
    [&promise] (std::size_t blocks_done, std::size_t blocks_total) {
      const auto copy_stage_width =
        static_cast<std::size_t> (kStageBlocksCopied - kStageSerialized);
      promise.setProgressValue (
        kStageSerialized
        + static_cast<int> (copy_stage_width * blocks_done / blocks_total));
      return !promise.isCanceled ();
    });
  if (!copied || promise.isCanceled ())
    {
      return false;
    }
  if (is_backup)
    {
      dsp::AudioPool::remove_unused_in_directory (
        referenced_blocks, target_blocks_dir);
    }
  return true;
}
}

void
ProjectSaver::make_project_dirs (const std::filesystem::path &project_directory)
{
  for (
    auto type :
    { structure::project::ProjectPathProvider::ProjectPath::BackupsDir,
      structure::project::ProjectPathProvider::ProjectPath::ExportsDir,
      structure::project::ProjectPathProvider::ProjectPath::ExportStemsDir,
      structure::project::ProjectPathProvider::ProjectPath::AudioFilePoolDir })
    {
      const auto dir =
        project_directory
        / structure::project::ProjectPathProvider::get_path (type);
      assert (!dir.empty ());
      try
        {
          utils::io::mkdir (dir);
        }
      catch (const ZrythmException &)
        {
          std::throw_with_nested (ZrythmException (
            fmt::format ("Failed to create directory {}", dir)));
        }
    }
}

QByteArray
ProjectSaver::compress (const QByteArray &src)
{
  z_info (
    "using zstd v{}.{}.{}", ZSTD_VERSION_MAJOR, ZSTD_VERSION_MINOR,
    ZSTD_VERSION_RELEASE);
  z_info ("compressing project...");

  QByteArray dest;
  dest.resize (
    static_cast<qsizetype> (
      ZSTD_compressBound (static_cast<size_t> (src.size ()))));
  const auto compressed_size = ZSTD_compress (
    dest.data (), static_cast<size_t> (dest.size ()), src.constData (),
    static_cast<size_t> (src.size ()), kZstdCompressionLevel);
  if (ZSTD_isError (compressed_size) != 0U)
    {
      throw ZrythmException (format_str (
        "Failed to compress project file: {}",
        ZSTD_getErrorName (compressed_size)));
    }
  dest.resize (static_cast<qsizetype> (compressed_size));

  z_debug ("Compression : {} bytes -> {} bytes", src.size (), dest.size ());
  return dest;
}

QByteArray
ProjectSaver::decompress (const QByteArray &src)
{
  const auto frame_content_size = ZSTD_getFrameContentSize (
    src.constData (), static_cast<size_t> (src.size ()));
  if (frame_content_size == ZSTD_CONTENTSIZE_ERROR)
    {
      throw ZrythmException ("Project not compressed by zstd");
    }
  if (frame_content_size == ZSTD_CONTENTSIZE_UNKNOWN)
    {
      throw ZrythmException (
        "The project file does not store the size of its data");
    }
  if (frame_content_size > utils::compression::kDefaultMaxDecompressedSize)
    {
      throw ZrythmException (format_str (
        "The project file declares {} bytes of data, which is more than the "
        "limit of {} bytes",
        frame_content_size, utils::compression::kDefaultMaxDecompressedSize));
    }

  QByteArray dest;
  try
    {
      dest.resize (static_cast<qsizetype> (frame_content_size));
    }
  catch (const std::bad_alloc &e)
    {
      throw ZrythmException (format_str (
        "Failed to allocate memory for the project data ({} bytes): {}",
        frame_content_size, e.what ()));
    }
  const auto decompressed_size = ZSTD_decompress (
    dest.data (), static_cast<size_t> (dest.size ()), src.constData (),
    static_cast<size_t> (src.size ()));
  if (ZSTD_isError (decompressed_size) != 0U)
    {
      throw ZrythmException (format_str (
        "Failed to decompress project file: {}",
        ZSTD_getErrorName (decompressed_size)));
    }
  dest.resize (static_cast<qsizetype> (decompressed_size));

  z_debug ("Decompression : {} bytes -> {} bytes", src.size (), dest.size ());
  return dest;
}

void
ProjectSaver::write_project_file (
  const std::filesystem::path &project_file_path,
  const nlohmann::json        &json)
{
  try
    {
      ProjectJsonSerializer::validate_json (json);
    }
  catch (const ZrythmException &e)
    {
      std::throw_with_nested (ZrythmException (format_qstr (
        QObject::tr (
          "The project file was not replaced: the project data is not valid ({})"),
        e.what ())));
    }

  const auto json_str = json.dump (2);
  const auto compressed = compress (
    QByteArray::fromRawData (
      json_str.c_str (), static_cast<qsizetype> (json_str.size ())));
  z_debug ("saving project file at {}...", project_file_path);
  utils::io::set_file_contents (
    project_file_path, compressed.constData (),
    static_cast<size_t> (compressed.size ()));
}

std::string
ProjectSaver::get_existing_uncompressed_text (
  const std::filesystem::path &project_dir)
{
  /* get file contents */
  const auto project_file_path =
    project_dir
    / structure::project::ProjectPathProvider::get_path (
      structure::project::ProjectPathProvider::ProjectPath::ProjectFile);
  z_debug ("getting text for project file {}", project_file_path);

  QByteArray compressed_pj{};
  try
    {
      compressed_pj = utils::io::read_file_contents (project_file_path);
    }
  catch (const ZrythmException &)
    {
      std::throw_with_nested (ZrythmException (format_qstr (
        QObject::tr ("Unable to read file at {}"), project_file_path)));
    }

  /* decompress */
  z_info ("decompressing project...");
  QByteArray text;
  try
    {
      text = decompress (compressed_pj);
    }
  catch (const ZrythmException &)
    {
      std::throw_with_nested (ZrythmException (format_qstr (
        QObject::tr ("Unable to decompress project file at {}"),
        project_file_path)));
    }

  return { text.constData (), static_cast<size_t> (text.size ()) };
}

QFuture<QString>
ProjectSaver::save (
  structure::project::Project              &project,
  const structure::project::ProjectUiState &ui_state,
  const undo::UndoStack                    &undo_stack,
  utils::Version                            app_version,
  const std::filesystem::path              &path,
  bool                                      is_backup)
{
  z_info ("Saving project at {}, is backup: {}", path, is_backup);

  const auto title = utils::Utf8String::from_path (path.filename ());
  const auto project_file_path =
    path
    / structure::project::ProjectPathProvider::get_path (
      structure::project::ProjectPathProvider::ProjectPath::ProjectFile);

  auto * engine = project.engine ();

  const auto target_blocks_dir = dsp::AudioPool::blocks_directory_of (
    path
    / structure::project::ProjectPathProvider::get_path (
      structure::project::ProjectPathProvider::ProjectPath::AudioFilePoolDir));

  /* Subtask lambdas */
  const auto create_dirs_task = [path] () {
    utils::io::mkdir (path);
    make_project_dirs (path);
  };

  const auto build_json_task =
    [&project, &ui_state, &undo_stack, app_version, title] () {
      z_debug ("serializing project to json...");
      QElapsedTimer timer;
      timer.start ();
      auto json = ProjectJsonSerializer::serialize (
        project, ui_state, undo_stack, app_version, title.view ());
      z_debug ("time to serialize: {}ms", timer.elapsed ());
      return json;
    };

  return QtConcurrent::run (
    [engine, create_dirs_task, build_json_task, project_file_path,
     target_blocks_dir, path, is_backup, &project] (QPromise<QString> &promise) {
      // The pool write, the block collection and the serialization access
      // live project data, so they run on the main thread, in a single
      // event there: recording drains (also main-thread) can only land
      // before or after it. Any exception is rethrown on this thread:
      // exceptions must not escape into the main event loop
      const auto run_on_main_thread = [engine] (const auto &func) {
        std::exception_ptr eptr;
        QMetaObject::invokeMethod (
          engine,
          [&eptr, &func] {
            try
              {
                func ();
              }
            catch (...)
              {
                eptr = std::current_exception ();
              }
          },
          Qt::BlockingQueuedConnection);
        if (eptr != nullptr)
          std::rethrow_exception (eptr);
      };
      // Reports whether cancellation was requested
      const auto cancel_if_requested = [&promise] () {
        if (!promise.isCanceled ())
          return false;
        z_debug ("Project save canceled");
        return true;
      };

      promise.setProgressRange (0, kStageDone);

      try
        {
          create_dirs_task ();
          if (cancel_if_requested ())
            return;

          promise.setProgressValueAndText (
            kStageCreateDirs, QObject::tr ("Writing audio files..."));
          nlohmann::json                                     json;
          std::unordered_set<dsp::BlockId, dsp::BlockIdHash> referenced_blocks;
          std::filesystem::path                              own_blocks_dir;
          run_on_main_thread (
            [&json, &referenced_blocks, &own_blocks_dir, &project,
             &build_json_task, &promise] {
              // Pending tail data becomes blocks before the project JSON
              // is built, so the saved manifests are complete. Recording
              // packets delivered after this event stay in memory until
              // the next save: the saved manifests trail the in-memory
              // state by the packets still in flight.
              project.pool_->flush_pending_tails ();
              // The document and the set of blocks come from one event:
              // the set holds exactly the blocks the document references.
              referenced_blocks = project.pool_->collect_referenced_blocks ();
              // The directory of the pool changes on this thread (Save As)
              own_blocks_dir = project.pool_->get_blocks_directory ();
              promise.setProgressValueAndText (
                kStageRecordedAudioWritten,
                QObject::tr ("Serializing project..."));
              json = build_json_task ();
            });
          if (cancel_if_requested ())
            return;

          promise.setProgressValueAndText (
            kStageSerialized, QObject::tr ("Writing audio files..."));
          // When the save target is another directory (backups, Save As),
          // the referenced blocks are copied into the target's pool. The
          // copy reads no project data, so it runs on this thread while
          // the engine keeps processing. The main pool's sweep is
          // deferred to after the save (see below).
          // The copy ends between two blocks when the save is canceled,
          // and the project file keeps its contents then
          if (
            !copy_blocks_to_target (
              referenced_blocks, own_blocks_dir, target_blocks_dir, is_backup,
              promise)
            || cancel_if_requested ())
            return;

          promise.setProgressValueAndText (
            kStageBlocksCopied, QObject::tr ("Validating project data..."));
          write_project_file (project_file_path, json);

          promise.setProgressValueAndText (
            kStageWriteFile, QObject::tr ("Finalizing save..."));
          z_info (
            "Successfully saved project at {}, is backup: {}", path, is_backup);

          // The main pool's garbage collection runs after the save
          // completes, on the main thread where all source mutations
          // happen: any block written while the save task was still
          // running is part of the sweep's mark set, so a block the
          // just-saved manifest references is never deleted. Blocks
          // referenced only by sources deleted between serialization and
          // this sweep (e.g. a cleared undo history) are collected: the
          // live project is authoritative, not the saved file. The
          // project is the invocation context, so a project destroyed
          // before delivery cancels the pending call.
          QMetaObject::invokeMethod (
            &project,
            [project_ptr = &project] () {
              try
                {
                  project_ptr->pool_->sweep_unused_blocks ();
                }
              catch (const std::exception &e)
                {
                  utils::log_exception (e, "Failed to sweep unused blocks");
                }
            },
            Qt::QueuedConnection);

          promise.setProgressValueAndText (
            kStageDone, QObject::tr ("Project saved"));
          promise.addResult (utils::Utf8String::from_path (path).to_qstring ());
        }
      catch (const std::exception &e)
        {
          utils::log_exception (e, "Project save failed");
          promise.setException (std::current_exception ());
        }
      catch (...)
        {
          z_warning ("Project save failed with a non-standard exception");
          promise.setException (std::current_exception ());
        }
    });
}

std::string
ProjectLoader::get_uncompressed_project_text (
  const std::filesystem::path &project_dir)
{
  return ProjectSaver::get_existing_uncompressed_text (project_dir);
}

nlohmann::json
ProjectLoader::parse_and_validate (const std::string &json_str)
{
  nlohmann::json j;
  try
    {
      j = nlohmann::json::parse (json_str);
    }
  catch (const nlohmann::json::parse_error &e)
    {
      throw ZrythmException (
        fmt::format ("Failed to parse project JSON: {}", e.what ()));
    }

  // Validate against schema
  ProjectJsonSerializer::validate_json (j);

  return j;
}

utils::Utf8String
ProjectLoader::extract_title (const nlohmann::json &j)
{
  if (j.contains (ProjectJsonSerializer::kTitle))
    {
      return utils::Utf8String::from_utf8_encoded_string (
        j[ProjectJsonSerializer::kTitle].get<std::string> ());
    }
  return utils::Utf8String::from_utf8_encoded_string ("Untitled");
}

QFuture<ProjectLoader::LoadResult>
ProjectLoader::load_from_directory (const std::filesystem::path &project_dir)
{
  z_info ("Loading project from {}", project_dir);

  return QtConcurrent::run ([project_dir] (QPromise<LoadResult> &promise) {
    promise.setProgressRange (0, 4);

    // 1. Verify directory exists
    promise.setProgressValueAndText (0, QObject::tr ("Verifying directory..."));
    promise.suspendIfRequested ();
    if (promise.isCanceled ())
      return;

    if (!std::filesystem::is_directory (project_dir))
      {
        throw ZrythmException (
          fmt::format ("Project directory does not exist: {}", project_dir));
      }

    // 2. Read and decompress
    promise.setProgressValueAndText (1, QObject::tr ("Reading project file..."));
    promise.suspendIfRequested ();
    if (promise.isCanceled ())
      return;

    auto json_str = get_uncompressed_project_text (project_dir);

    // 3. Parse and validate
    promise.setProgressValueAndText (2, QObject::tr ("Parsing project data..."));
    promise.suspendIfRequested ();
    if (promise.isCanceled ())
      return;

    auto j = parse_and_validate (json_str);

    // 4. Extract metadata
    promise.setProgressValueAndText (3, QObject::tr ("Extracting metadata..."));
    promise.suspendIfRequested ();
    if (promise.isCanceled ())
      return;

    auto title = extract_title (j);

    promise.setProgressValueAndText (4, QObject::tr ("Load complete"));

    promise.addResult (
      LoadResult{
        .json = std::move (j),
        .title = std::move (title),
        .project_directory = project_dir });
  });
}

void
ProjectLoader::deserialize (
  const nlohmann::json               &j,
  structure::project::Project        &project,
  structure::project::ProjectUiState &ui_state,
  undo::UndoStack                    &undo_stack,
  const std::filesystem::path        &source_project_dir)
{
  ProjectJsonSerializer::deserialize (j, project, ui_state, undo_stack);

  if (!source_project_dir.empty ())
    {
      const auto source_pool_dir =
        source_project_dir
        / structure::project::ProjectPathProvider::get_path (
          structure::project::ProjectPathProvider::ProjectPath::AudioFilePoolDir);
      project.pool_->import_referenced_blocks_from (
        dsp::AudioPool::blocks_directory_of (source_pool_dir));
    }

  // Load audio files for each FileAudioSource
  project.pool_->init_loaded ();

  // Wait for all asynchronously-instantiating plugins to finish.
  // JUCE (VST3/AU) plugins instantiate asynchronously — deserialization
  // triggers the init but returns before it completes. If we don't wait,
  // the engine can start processing before buffers are allocated.
  plugins::wait_for_plugin_instantiations (project.get_registry ());
}

}
