// SPDX-FileCopyrightText: © 2025-2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <cassert>
#include <cstddef>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>

#include "utils/format_qt.h"
#include <fmt/std.h>

#include "dsp/audio_pool.h"
#include "dsp/engine.h"
#include "plugins/plugin_instantiation.h"
#include "services/project_file.h"
#include "services/project_serialization.h"
#include "structure/project/project.h"
#include "structure/project/project_path_provider.h"
#include "structure/project/project_ui_state.h"
#include "undo/undo_stack.h"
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

void
ProjectSaver::compress_or_decompress (
  bool              compress,
  char **           _dest,
  size_t *          _dest_size,
  const QByteArray &src)
{
  z_info (
    "using zstd v{}.{}.{}", ZSTD_VERSION_MAJOR, ZSTD_VERSION_MINOR,
    ZSTD_VERSION_RELEASE);

  char * dest = nullptr;
  size_t dest_size = 0;
  if (compress)
    {
      z_info ("compressing project...");
      size_t compress_bound = ZSTD_compressBound (src.size ());
      dest = (char *) malloc (compress_bound);
      dest_size =
        ZSTD_compress (dest, compress_bound, src.constData (), src.size (), 1);
      if (ZSTD_isError (dest_size))
        {
          free (dest);
          throw ZrythmException (format_str (
            "Failed to compress project file: {}",
            ZSTD_getErrorName (dest_size)));
        }
    }
  else /* decompress */
    {
#if (ZSTD_VERSION_MAJOR == 1 && ZSTD_VERSION_MINOR < 3)
      unsigned long long const frame_content_size =
        ZSTD_getDecompressedSize (src.constData (), src.size ());
      if (frame_content_size == 0)
#else
      unsigned long long const frame_content_size =
        ZSTD_getFrameContentSize (src.constData (), src.size ());
      if (frame_content_size == ZSTD_CONTENTSIZE_ERROR)
#endif
        {
          throw ZrythmException ("Project not compressed by zstd");
        }
      dest = (char *) malloc ((size_t) frame_content_size);
      dest_size = ZSTD_decompress (
        dest, frame_content_size, src.constData (), src.size ());
      if (ZSTD_isError (dest_size))
        {
          free (dest);
          throw ZrythmException (format_str (
            "Failed to decompress project file: {}",
            ZSTD_getErrorName (dest_size)));
        }
      if (dest_size != frame_content_size)
        {
          free (dest);
          /* impossible because zstd will check this condition */
          throw ZrythmException ("uncompressed_size != frame_content_size");
        }
    }

  z_debug (
    "{} : {} bytes -> {} bytes", compress ? "Compression" : "Decompression",
    src.size (), dest_size);

  *_dest = dest;
  *_dest_size = dest_size;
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
  char * text = nullptr;
  size_t text_size = 0;
  try
    {
      decompress (&text, &text_size, compressed_pj);
    }
  catch (const ZrythmException &)
    {
      std::throw_with_nested (ZrythmException (format_qstr (
        QObject::tr ("Unable to decompress project file at {}"),
        project_file_path)));
    }

  /* make string null-terminated */
  text = (char *) realloc (text, text_size + sizeof (char));
  text[text_size] = '\0';
  std::string ret (text);
  free (text);
  return ret;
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
  const auto temp_project_file_path =
    path
    / (utils::Utf8String::from_path (
         structure::project::ProjectPathProvider::get_path (
           structure::project::ProjectPathProvider::ProjectPath::ProjectFile))
       + u8".tmp")
        .to_path ();

  /* pause engine */
  auto * engine = project.engine ();
  std::unique_ptr<dsp::AudioEngine::ProcessingPauseScope> processing_pause_scope;
  if (engine->activated ())
    {
      processing_pause_scope =
        std::make_unique<dsp::AudioEngine::ProcessingPauseScope> (*engine);
    }

  /* Subtask lambdas */
  const auto create_dirs_task = [path] () {
    utils::io::mkdir (path);
    make_project_dirs (path);
  };

  const auto write_pool_task = [&project, is_backup, path] () {
    // Pending tail data becomes blocks before the project JSON is built,
    // so the saved manifests are complete. Recording packets delivered
    // after the pool write and serialization event stay in memory until
    // the next save: the saved manifests trail the in-memory state by
    // the packets still in flight.
    //
    // When the save target is another directory (backups, Save As), the
    // referenced blocks are copied into the target's pool. The target
    // pool of a backup save is pruned as well; the main pool's sweep is
    // deferred to after the save (see below).
    project.pool_->flush_pending_tails ();
    const auto target_blocks_dir = dsp::AudioPool::blocks_directory_of (
      path
      / structure::project::ProjectPathProvider::get_path (
        structure::project::ProjectPathProvider::ProjectPath::AudioFilePoolDir));
    project.pool_->copy_blocks_to_directory (target_blocks_dir);
    if (is_backup)
      {
        project.pool_->remove_unused_in_directory (target_blocks_dir);
      }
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

  const auto validate_json_task = [] (const nlohmann::json &json) {
    z_debug ("Validating project JSON...");
    QElapsedTimer timer;
    timer.start ();
    // TODO
    try
      {
        ProjectJsonSerializer::validate_json (json);
      }
    catch (const ZrythmException &e)
      {
        utils::log_exception (e, "Validation failed");
      }
    z_debug ("time to validate: {}ms", timer.elapsed ());
    return json;
  };

  const auto write_json_task =
    [temp_project_file_path] (const nlohmann::json &json) {
      char * compressed_json{};
      size_t compressed_size{};

      const auto json_str = json.dump (2);

      /* compress */
      // warning: this byte array depends on json_str being alive while it's used
      QByteArray src_data = QByteArray::fromRawData (
        json_str.c_str (), static_cast<qsizetype> (json_str.length ()));
      compress (&compressed_json, &compressed_size, src_data);

      /* set file contents */
      z_debug ("saving project file at {}...", temp_project_file_path);
      utils::io::set_file_contents (
        temp_project_file_path, compressed_json, compressed_size);
      free (compressed_json);
    };

  const auto rename_file_task = [project_file_path, temp_project_file_path] () {
    utils::io::move_file (project_file_path, temp_project_file_path, true);
  };

  // Progress stages (0-100):
  // 0-10: Creating directories
  // 10-30: Writing audio pool files
  // 30-60: Serializing to JSON
  // 60-70: Validating JSON
  // 70-90: Compressing and writing the project file
  // 90-100: Finalizing
  constexpr int kStageCreateDirs = 10;
  constexpr int kStageWritePool = 30;
  constexpr int kStageSerialize = 60;
  constexpr int kStageValidate = 70;
  constexpr int kStageWriteFile = 90;
  constexpr int kStageDone = 100;

  return QtConcurrent::run (
    [engine, pause_scope = std::move (processing_pause_scope), create_dirs_task,
     write_pool_task, build_json_task, validate_json_task, write_json_task,
     rename_file_task, path, is_backup,
     &project] (QPromise<QString> &promise) mutable {
      // The pool write and serialization access live project data, so they
      // must run on the engine's thread. The engine lives on the main
      // thread: each posted task runs as a single main-thread event, so
      // recording drains (also main-thread) can only land between posted
      // tasks, never inside one. Any exception is rethrown on this
      // thread: exceptions must not escape into the main event loop
      const auto run_on_engine_thread = [engine] (const auto &func) {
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
      // Destroys the pause scope on the engine's thread, which resumes the
      // engine. The reference stays valid: each call blocks until the
      // engine thread has finished running the posted function.
      const auto resume_engine = [&pause_scope] () { pause_scope.reset (); };
      // Resumes the engine and reports whether cancellation was requested
      const auto cancel_if_requested =
        [&run_on_engine_thread, &promise, &resume_engine] () {
          if (!promise.isCanceled ())
            return false;
          z_debug ("Project save canceled");
          run_on_engine_thread (resume_engine);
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
          nlohmann::json json;
          run_on_engine_thread (
            [&json, &write_pool_task, &build_json_task, &promise] {
              // The pool write and the serialization run as a single
              // event: recording drains can only land before or after
              // both, so the serialized manifests reference exactly the
              // blocks the pool copy saw.
              write_pool_task ();
              promise.setProgressValueAndText (
                kStageWritePool, QObject::tr ("Serializing project..."));
              json = build_json_task ();
            });
          if (cancel_if_requested ())
            return;

          promise.setProgressValueAndText (
            kStageSerialize, QObject::tr ("Validating project data..."));
          json = validate_json_task (json);

          promise.setProgressValueAndText (
            kStageValidate, QObject::tr ("Writing project file..."));
          write_json_task (json);

          promise.setProgressValueAndText (
            kStageWriteFile, QObject::tr ("Finalizing save..."));
          rename_file_task ();

          run_on_engine_thread ([path, is_backup, resume_engine] {
            z_info (
              "Successfully saved project at {}, is backup: {}", path,
              is_backup);
            resume_engine ();
          });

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
          run_on_engine_thread (resume_engine);
          promise.setException (std::current_exception ());
        }
      // The pause scope lives in this closure, which dies on the pool
      // thread: no exception of any type may escape it
      catch (...)
        {
          z_warning ("Project save failed with a non-standard exception");
          run_on_engine_thread (resume_engine);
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
