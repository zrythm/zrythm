// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <atomic>
#include <cstdint>
#include <fstream>
#include <future>
#include <stdexcept>
#include <vector>

#include "plugins/plugin_format_utils.h"
#include "plugins/plugin_scan_manager.h"
#include "utils/icloneable.h"
#include "utils/io_utils.h"
#include "utils/logger.h"

#include <QSignalSpy>
#include <QTest>
#include <QThread>

#include "helpers/scoped_juce_qapplication.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

using namespace zrythm::test_helpers;

namespace zrythm::plugins
{

namespace
{

class TestScanner final : public discovery::PluginScanner
{
public:
  discovery::PluginScanResult scan (
    const utils::Utf8String &format_name,
    const utils::Utf8String &identifier,
    const std::function<bool ()> &) override
  {
    ++call_count;
    scanned_identifiers.push_back (identifier);
    if (throw_exception)
      throw std::runtime_error ("requested scanner exception");
    if (fail)
      return std::unexpected (
        utils::Utf8String::from_utf8_encoded_string ("requested scan failure"));
    if (block_next_scan.exchange (false))
      {
        scan_started.set_value ();
        scan_release_future.wait ();
      }

    auto descriptor = std::make_unique<PluginDescriptor> ();
    descriptor->name_ = u8"Test Plugin";
    descriptor->protocol_ = Protocol::ProtocolType::VST3;
    descriptor->path_or_id_ = identifier.to_path ();
    descriptor->unique_id_ = u8"12345";
    descriptor->juce_compat_deprecated_unique_id_ = 12345;
    descriptor->last_file_mod_time_ms_ = file_modification_ms.value_or (0);
    descriptor->last_info_update_time_ms_ = 2000;
    descriptor->num_audio_ins_ = 2;
    descriptor->num_audio_outs_ = 2;
    descriptor->num_midi_outs_ = 1;

    std::vector<std::unique_ptr<PluginDescriptor>> descriptors;
    if (return_descriptor)
      {
        descriptors.push_back (std::move (descriptor));
        if (duplicate_descriptors)
          descriptors.push_back (utils::clone_unique (*descriptors.front ()));
      }
    return descriptors;
  }

  bool                     fail = false;
  bool                     return_descriptor = true;
  bool                     duplicate_descriptors = false;
  bool                     throw_exception = false;
  std::atomic<bool>        block_next_scan{ false };
  std::promise<void>       scan_started;
  std::promise<void>       scan_release;
  std::shared_future<void> scan_started_future =
    scan_started.get_future ().share ();
  std::shared_future<void> scan_release_future =
    scan_release.get_future ().share ();
  std::optional<std::int64_t>    file_modification_ms;
  int                            call_count = 0;
  std::vector<utils::Utf8String> scanned_identifiers;
};

class TempVst3Path
{
public:
  explicit TempVst3Path (const QString &test_name)
      : dir_ (utils::io::make_tmp_dir (test_name + "_XXXXXX"))
  {
    const auto dir_path =
      utils::Utf8String::from_qstring (dir_->path ()).to_path ();
    plugin_path_ = dir_path / "test-plugin.vst3";
    std::ofstream file (plugin_path_);
    file << "placeholder";
  }

  utils::Utf8String identifier () const
  {
    return utils::Utf8String::from_path (plugin_path_);
  }

  std::filesystem::path search_path () const
  {
    return plugin_path_.parent_path ();
  }

  // Rescan detection compares juce Unix-epoch milliseconds, so the test
  // reads the timestamp through the same utility
  std::int64_t modification_ms () const
  {
    return zrythm::plugins::effective_modification_time (
             utils::Utf8String::from_path (plugin_path_).to_juce_file ())
      .toMilliseconds ();
  }

private:
  std::unique_ptr<QTemporaryDir> dir_;
  std::filesystem::path          plugin_path_;
};

struct ScanManagerTest : ::testing::Test, private ScopedJuceQApplication
{
  std::shared_ptr<discovery::PluginCatalog> catalog =
    std::make_shared<discovery::PluginCatalog> ();
  std::shared_ptr<PluginScanFormatManager> formats =
    std::make_shared<PluginScanFormatManager> (nullptr);

  static ProtocolPluginPathsProvider
  paths_for (const std::filesystem::path &search_path)
  {
    return [search_path] (Protocol::ProtocolType protocol) {
      auto paths = std::make_unique<utils::FilePathList> ();
      if (protocol == Protocol::ProtocolType::VST3)
        paths->add_path (search_path);
      return paths;
    };
  }
};

} // namespace

TEST_F (ScanManagerTest, SuccessfulScanAddsDescriptor)
{
  TempVst3Path temp_path ("plugin_scan_success");
  auto         scanner = std::make_unique<TestScanner> ();
  scanner->file_modification_ms = temp_path.modification_ms ();
  TestScanner * scanner_ptr = scanner.get ();

  PluginScanManager manager (
    catalog, formats, paths_for (temp_path.search_path ()), std::move (scanner));

  QSignalSpy finished_spy (&manager, &PluginScanManager::scanningFinished);
  manager.beginScan ();
  ASSERT_TRUE (finished_spy.wait (5000));

  EXPECT_EQ (scanner_ptr->call_count, 1);
  ASSERT_EQ (scanner_ptr->scanned_identifiers.size (), 1u);
  EXPECT_EQ (scanner_ptr->scanned_identifiers.front (), temp_path.identifier ());
  ASSERT_EQ (catalog->rowCount (), 1);
  EXPECT_EQ (
    catalog
      ->data (catalog->index (0, 0), discovery::PluginCatalog::DescriptorNameRole)
      .toString (),
    QString ("Test Plugin"));
}

TEST_F (ScanManagerTest, FailedScanIsBlacklisted)
{
  TempVst3Path temp_path ("plugin_scan_failure");
  auto         scanner = std::make_unique<TestScanner> ();
  scanner->fail = true;
  TestScanner * scanner_ptr = scanner.get ();

  PluginScanManager manager (
    catalog, formats, paths_for (temp_path.search_path ()), std::move (scanner));

  QSignalSpy finished_spy (&manager, &PluginScanManager::scanningFinished);
  manager.beginScan ();
  ASSERT_TRUE (finished_spy.wait (5000));

  EXPECT_EQ (scanner_ptr->call_count, 1);
  EXPECT_EQ (catalog->rowCount (), 0);
  EXPECT_TRUE (catalog->is_blacklisted (
    Protocol::ProtocolType::VST3, temp_path.identifier ()));
}

TEST_F (ScanManagerTest, EmptySuccessfulScanIsNotBlacklisted)
{
  TempVst3Path temp_path ("plugin_scan_empty");
  auto         scanner = std::make_unique<TestScanner> ();
  scanner->return_descriptor = false;

  PluginScanManager manager (
    catalog, formats, paths_for (temp_path.search_path ()), std::move (scanner));

  QSignalSpy finished_spy (&manager, &PluginScanManager::scanningFinished);
  manager.beginScan ();
  ASSERT_TRUE (finished_spy.wait (5000));

  EXPECT_EQ (catalog->rowCount (), 0);
  EXPECT_FALSE (catalog->is_blacklisted (
    Protocol::ProtocolType::VST3, temp_path.identifier ()));
}

TEST_F (ScanManagerTest, UnchangedIdentifierIsNotScannedAgain)
{
  TempVst3Path temp_path ("plugin_scan_unchanged");
  auto         scanner = std::make_unique<TestScanner> ();
  scanner->file_modification_ms = temp_path.modification_ms ();
  TestScanner * scanner_ptr = scanner.get ();

  PluginScanManager manager (
    catalog, formats, paths_for (temp_path.search_path ()), std::move (scanner));

  QSignalSpy first_finished (&manager, &PluginScanManager::scanningFinished);
  manager.beginScan ();
  ASSERT_TRUE (first_finished.wait (5000));
  ASSERT_EQ (catalog->rowCount (), 1);

  QSignalSpy second_finished (&manager, &PluginScanManager::scanningFinished);
  manager.beginScan ();
  ASSERT_TRUE (second_finished.wait (5000));
  EXPECT_EQ (scanner_ptr->call_count, 1);
  EXPECT_EQ (catalog->rowCount (), 1);
}

TEST_F (ScanManagerTest, RestartDuringActiveScanRunsNewScan)
{
  TempVst3Path temp_path ("plugin_scan_restart");
  auto         scanner = std::make_unique<TestScanner> ();
  scanner->block_next_scan = true;
  scanner->file_modification_ms = temp_path.modification_ms () - 1000;
  TestScanner * scanner_ptr = scanner.get ();

  PluginScanManager manager (
    catalog, formats, paths_for (temp_path.search_path ()), std::move (scanner));

  QSignalSpy finished_spy (&manager, &PluginScanManager::scanningFinished);
  manager.beginScan ();
  scanner_ptr->scan_started_future.wait ();

  manager.beginScan ();
  scanner_ptr->scan_release.set_value ();

  ASSERT_TRUE (finished_spy.wait (5000));
  EXPECT_EQ (finished_spy.count (), 1);
  EXPECT_EQ (scanner_ptr->call_count, 2);
  ASSERT_EQ (catalog->rowCount (), 1);
}

TEST_F (ScanManagerTest, DestructionDuringActiveScanStopsWorker)
{
  TempVst3Path temp_path ("plugin_scan_destruction");
  auto         scanner = std::make_unique<TestScanner> ();
  scanner->block_next_scan = true;
  scanner->file_modification_ms = temp_path.modification_ms ();
  TestScanner * scanner_ptr = scanner.get ();

  auto manager = std::make_unique<PluginScanManager> (
    catalog, formats, paths_for (temp_path.search_path ()), std::move (scanner));
  manager->beginScan ();
  scanner_ptr->scan_started_future.wait ();

  scanner_ptr->scan_release.set_value ();
  manager.reset ();
  EXPECT_EQ (catalog->rowCount (), 0);
}

// A scan result containing two descriptors with the same identity is rejected
// and the identifier is blacklisted, like any other failed scan
TEST_F (ScanManagerTest, DuplicateScanResultsAreBlacklisted)
{
  TempVst3Path temp_path ("plugin_scan_duplicates");
  auto         scanner = std::make_unique<TestScanner> ();
  scanner->duplicate_descriptors = true;
  scanner->file_modification_ms = temp_path.modification_ms ();

  PluginScanManager manager (
    catalog, formats, paths_for (temp_path.search_path ()), std::move (scanner));

  QSignalSpy finished_spy (&manager, &PluginScanManager::scanningFinished);
  manager.beginScan ();
  ASSERT_TRUE (finished_spy.wait (5000));

  EXPECT_EQ (catalog->rowCount (), 0);
  EXPECT_TRUE (catalog->is_blacklisted (
    Protocol::ProtocolType::VST3, temp_path.identifier ()));
}

// A scan result obtained while a stop was requested is discarded: it is
// neither applied nor recorded as a failure
TEST_F (ScanManagerTest, StopDuringScanDiscardsResult)
{
  TempVst3Path temp_path ("plugin_scan_stop_discard");
  auto         scanner = std::make_unique<TestScanner> ();
  scanner->block_next_scan = true;
  scanner->file_modification_ms = temp_path.modification_ms ();
  TestScanner * scanner_ptr = scanner.get ();

  PluginScanManager manager (
    catalog, formats, paths_for (temp_path.search_path ()), std::move (scanner));

  QSignalSpy finished_spy (&manager, &PluginScanManager::scanningFinished);
  manager.beginScan ();
  scanner_ptr->scan_started_future.wait ();

  manager.requestStop ();
  scanner_ptr->scan_release.set_value ();

  ASSERT_TRUE (finished_spy.wait (5000));
  EXPECT_EQ (catalog->rowCount (), 0);
  EXPECT_FALSE (catalog->is_blacklisted (
    Protocol::ProtocolType::VST3, temp_path.identifier ()));
}

TEST_F (ScanManagerTest, ScannerExceptionStillReportsCompletion)
{
  TempVst3Path temp_path ("plugin_scan_exception");
  auto         scanner = std::make_unique<TestScanner> ();
  scanner->throw_exception = true;

  PluginScanManager manager (
    catalog, formats, paths_for (temp_path.search_path ()), std::move (scanner));

  QSignalSpy finished_spy (&manager, &PluginScanManager::scanningFinished);
  manager.beginScan ();
  ASSERT_TRUE (finished_spy.wait (5000));

  EXPECT_EQ (catalog->rowCount (), 0);
  EXPECT_FALSE (catalog->is_blacklisted (
    Protocol::ProtocolType::VST3, temp_path.identifier ()));
}

TEST_F (ScanManagerTest, ScanningStateAndCurrentPluginLifecycle)
{
  TempVst3Path temp_path ("plugin_scan_lifecycle");
  auto         scanner = std::make_unique<TestScanner> ();
  scanner->block_next_scan = true;
  scanner->file_modification_ms = temp_path.modification_ms ();
  TestScanner * scanner_ptr = scanner.get ();

  PluginScanManager manager (
    catalog, formats, paths_for (temp_path.search_path ()), std::move (scanner));

  EXPECT_FALSE (manager.isScanning ());
  EXPECT_TRUE (manager.getCurrentlyScanningPlugin ().isEmpty ());

  QThread *  main_thread = QThread::currentThread ();
  QSignalSpy scanning_spy (&manager, &PluginScanManager::scanningChanged);
  QSignalSpy current_plugin_spy (
    &manager, &PluginScanManager::currentlyScanningPluginChanged);
  QSignalSpy finished_spy (&manager, &PluginScanManager::scanningFinished);

  // Reading currentlyScanningPlugin and isScanning inside the change signal
  // runs on the manager thread with consistent state.
  QString   observed_in_signal;
  bool      observed_scanning_in_signal = false;
  QThread * observed_signal_thread = nullptr;
  QObject::connect (
    &manager, &PluginScanManager::currentlyScanningPluginChanged, &manager,
    [&manager, &observed_in_signal, &observed_scanning_in_signal,
     &observed_signal_thread] (const QString &) {
      observed_signal_thread = QThread::currentThread ();
      observed_in_signal = manager.getCurrentlyScanningPlugin ();
      observed_scanning_in_signal = manager.isScanning ();
    });

  manager.beginScan ();
  EXPECT_TRUE (manager.isScanning ());
  EXPECT_EQ (scanning_spy.size (), 1);
  EXPECT_TRUE (manager.getCurrentlyScanningPlugin ().isEmpty ());

  scanner_ptr->scan_started_future.wait ();
  ASSERT_TRUE (current_plugin_spy.wait (5000));
  EXPECT_EQ (observed_signal_thread, main_thread);
  EXPECT_TRUE (observed_scanning_in_signal);
  EXPECT_EQ (observed_in_signal, temp_path.identifier ().to_qstring ());
  EXPECT_EQ (
    manager.getCurrentlyScanningPlugin (),
    temp_path.identifier ().to_qstring ());

  scanner_ptr->scan_release.set_value ();
  ASSERT_TRUE (finished_spy.wait (5000));

  EXPECT_FALSE (manager.isScanning ());
  EXPECT_TRUE (manager.getCurrentlyScanningPlugin ().isEmpty ());
  EXPECT_EQ (scanning_spy.size (), 2);
  EXPECT_TRUE (observed_in_signal.isEmpty ());
  EXPECT_FALSE (observed_scanning_in_signal);
  EXPECT_EQ (observed_signal_thread, main_thread);
}

TEST_F (ScanManagerTest, FullRescanClearsBlacklistAndRescansUnchanged)
{
  TempVst3Path temp_path ("plugin_scan_full_rescan");
  auto         scanner = std::make_unique<TestScanner> ();
  scanner->fail = true;
  scanner->file_modification_ms = temp_path.modification_ms ();
  TestScanner * scanner_ptr = scanner.get ();

  PluginScanManager manager (
    catalog, formats, paths_for (temp_path.search_path ()), std::move (scanner));

  // First scan fails and blacklists the identifier.
  QSignalSpy first_finished (&manager, &PluginScanManager::scanningFinished);
  manager.beginScan ();
  ASSERT_TRUE (first_finished.wait (5000));
  ASSERT_TRUE (catalog->is_blacklisted (
    Protocol::ProtocolType::VST3, temp_path.identifier ()));
  EXPECT_EQ (scanner_ptr->call_count, 1);

  // Incremental scan skips the blacklisted identifier.
  scanner_ptr->fail = false;
  QSignalSpy second_finished (&manager, &PluginScanManager::scanningFinished);
  manager.beginScan ();
  ASSERT_TRUE (second_finished.wait (5000));
  EXPECT_EQ (scanner_ptr->call_count, 1);
  EXPECT_EQ (catalog->rowCount (), 0);

  // Full rescan clears the blacklist and scans the identifier.
  QSignalSpy third_finished (&manager, &PluginScanManager::scanningFinished);
  manager.beginFullRescan ();
  ASSERT_TRUE (third_finished.wait (5000));
  EXPECT_EQ (scanner_ptr->call_count, 2);
  EXPECT_FALSE (catalog->is_blacklisted (
    Protocol::ProtocolType::VST3, temp_path.identifier ()));
  ASSERT_EQ (catalog->rowCount (), 1);

  // Another full rescan rescans even when the file timestamp is unchanged.
  QSignalSpy fourth_finished (&manager, &PluginScanManager::scanningFinished);
  manager.beginFullRescan ();
  ASSERT_TRUE (fourth_finished.wait (5000));
  EXPECT_EQ (scanner_ptr->call_count, 3);
  EXPECT_EQ (catalog->rowCount (), 1);
}

TEST_F (ScanManagerTest, FullRescanRemovesDescriptorsFromRemovedPaths)
{
  TempVst3Path temp_path ("plugin_scan_removed_paths");
  auto         scanner = std::make_unique<TestScanner> ();
  scanner->file_modification_ms = temp_path.modification_ms ();

  // Seed an internal descriptor to confirm full rescan keeps built-in plugins.
  auto internal_desc = std::make_unique<PluginDescriptor> ();
  internal_desc->name_ = u8"Built-in Synth";
  internal_desc->protocol_ = Protocol::ProtocolType::Internal;
  internal_desc->path_or_id_ = utils::Utf8String{ u8"builtin://synth" };
  internal_desc->unique_id_ = u8"builtin://synth";
  catalog->add_descriptor (std::move (internal_desc));

  bool use_search_path = true;
  auto paths_provider = [&] (Protocol::ProtocolType protocol) {
    auto paths = std::make_unique<utils::FilePathList> ();
    if (use_search_path && protocol == Protocol::ProtocolType::VST3)
      paths->add_path (temp_path.search_path ());
    return paths;
  };

  PluginScanManager manager (
    catalog, formats, paths_provider, std::move (scanner));

  QSignalSpy first_finished (&manager, &PluginScanManager::scanningFinished);
  manager.beginScan ();
  ASSERT_TRUE (first_finished.wait (5000));
  ASSERT_EQ (catalog->rowCount (), 2);

  use_search_path = false;
  QSignalSpy rescan_finished (&manager, &PluginScanManager::scanningFinished);
  manager.beginFullRescan ();
  ASSERT_TRUE (rescan_finished.wait (5000));

  ASSERT_EQ (catalog->rowCount (), 1);
  EXPECT_EQ (
    catalog
      ->data (catalog->index (0, 0), discovery::PluginCatalog::DescriptorNameRole)
      .toString (),
    QString ("Built-in Synth"));
}

TEST_F (ScanManagerTest, FullRescanFailureRemovesStaleDescriptorAndBlacklists)
{
  TempVst3Path temp_path ("plugin_scan_stale_failure");
  auto         scanner = std::make_unique<TestScanner> ();
  scanner->file_modification_ms = temp_path.modification_ms ();
  TestScanner * scanner_ptr = scanner.get ();

  PluginScanManager manager (
    catalog, formats, paths_for (temp_path.search_path ()), std::move (scanner));

  QSignalSpy first_finished (&manager, &PluginScanManager::scanningFinished);
  manager.beginScan ();
  ASSERT_TRUE (first_finished.wait (5000));
  ASSERT_EQ (catalog->rowCount (), 1);

  scanner_ptr->fail = true;
  QSignalSpy rescan_finished (&manager, &PluginScanManager::scanningFinished);
  manager.beginFullRescan ();
  ASSERT_TRUE (rescan_finished.wait (5000));

  EXPECT_EQ (catalog->rowCount (), 0);
  EXPECT_TRUE (catalog->is_blacklisted (
    Protocol::ProtocolType::VST3, temp_path.identifier ()));
}

TEST_F (ScanManagerTest, PendingFullRescanTakesPrecedenceOverIncrementalRequest)
{
  TempVst3Path temp_path ("plugin_scan_pending_full");
  auto         scanner = std::make_unique<TestScanner> ();
  scanner->file_modification_ms = temp_path.modification_ms ();
  TestScanner * scanner_ptr = scanner.get ();

  // The first scan succeeds with the current file timestamp, so an incremental
  // restart would skip the identifier while a full rescan rescans it.
  PluginScanManager manager (
    catalog, formats, paths_for (temp_path.search_path ()), std::move (scanner));

  scanner_ptr->block_next_scan = true;
  QSignalSpy finished_spy (&manager, &PluginScanManager::scanningFinished);
  manager.beginScan ();
  scanner_ptr->scan_started_future.wait ();

  // Request a full rescan, then an incremental scan while the first is still
  // running. The pending restart stays a full rescan.
  manager.beginFullRescan ();
  manager.beginScan ();
  scanner_ptr->scan_release.set_value ();

  ASSERT_TRUE (finished_spy.wait (5000));
  EXPECT_EQ (finished_spy.size (), 1);
  EXPECT_EQ (scanner_ptr->call_count, 2);
  EXPECT_EQ (catalog->rowCount (), 1);
}

TEST_F (ScanManagerTest, ActiveFullRescanTakesPrecedenceOverIncrementalRequest)
{
  TempVst3Path first_path ("plugin_scan_active_full_a");
  TempVst3Path second_path ("plugin_scan_active_full_b");
  auto         scanner = std::make_unique<TestScanner> ();
  scanner->file_modification_ms = first_path.modification_ms ();
  TestScanner * scanner_ptr = scanner.get ();

  // Populate the catalog with first_path using an initial scan.
  auto              active_search_path = first_path.search_path ();
  PluginScanManager manager (
    catalog, formats,
    [&active_search_path] (Protocol::ProtocolType protocol) {
      auto list = std::make_unique<utils::FilePathList> ();
      if (protocol == Protocol::ProtocolType::VST3)
        list->add_path (active_search_path);
      return list;
    },
    std::move (scanner));

  QSignalSpy initial_finished (&manager, &PluginScanManager::scanningFinished);
  manager.beginScan ();
  ASSERT_TRUE (initial_finished.wait (5000));
  ASSERT_EQ (catalog->rowCount (), 1);
  ASSERT_EQ (scanner_ptr->call_count, 1);

  // Switch to second_path and start a full rescan that blocks in the scanner.
  // Requesting an incremental scan while the full rescan is active restarts as
  // a full rescan, pruning first_path and scanning second_path.
  active_search_path = second_path.search_path ();
  scanner_ptr->file_modification_ms = second_path.modification_ms ();
  scanner_ptr->block_next_scan = true;

  QSignalSpy rescan_finished (&manager, &PluginScanManager::scanningFinished);
  manager.beginFullRescan ();
  scanner_ptr->scan_started_future.wait ();

  manager.beginScan ();
  scanner_ptr->scan_release.set_value ();

  ASSERT_TRUE (rescan_finished.wait (5000));
  EXPECT_EQ (rescan_finished.size (), 1);
  EXPECT_EQ (catalog->rowCount (), 1);
  EXPECT_TRUE (
    catalog
      ->descriptors_for_identifier (
        Protocol::ProtocolType::VST3, first_path.identifier ())
      .empty ());
  EXPECT_EQ (
    catalog
      ->descriptors_for_identifier (
        Protocol::ProtocolType::VST3, second_path.identifier ())
      .size (),
    1u);
}

TEST_F (ScanManagerTest, ReEntrantRequestStopFromScanningChangedStopsScan)
{
  TempVst3Path temp_path ("plugin_scan_reentrant_stop");
  auto         scanner = std::make_unique<TestScanner> ();
  scanner->file_modification_ms = temp_path.modification_ms ();
  TestScanner * scanner_ptr = scanner.get ();

  PluginScanManager manager (
    catalog, formats, paths_for (temp_path.search_path ()), std::move (scanner));

  QObject::connect (
    &manager, &PluginScanManager::scanningChanged, &manager, [&manager] {
      if (manager.isScanning ())
        manager.requestStop ();
    });

  QSignalSpy finished_spy (&manager, &PluginScanManager::scanningFinished);
  manager.beginScan ();
  ASSERT_TRUE (finished_spy.wait (5000));
  EXPECT_FALSE (manager.isScanning ());
  EXPECT_EQ (catalog->rowCount (), 0);
  EXPECT_EQ (scanner_ptr->call_count, 0);
}

TEST_F (
  ScanManagerTest,
  ReEntrantBeginFullRescanFromStartingScanningChangedPromotesScan)
{
  TempVst3Path temp_path ("plugin_scan_reentrant_start_promote");
  catalog->blacklist_identifier (
    Protocol::ProtocolType::VST3, temp_path.identifier ());

  auto scanner = std::make_unique<TestScanner> ();
  scanner->file_modification_ms = temp_path.modification_ms ();
  TestScanner * scanner_ptr = scanner.get ();

  PluginScanManager manager (
    catalog, formats, paths_for (temp_path.search_path ()), std::move (scanner));

  bool              promoted = false;
  std::vector<bool> scanning_states;
  QObject::connect (
    &manager, &PluginScanManager::scanningChanged, &manager,
    [&manager, &promoted, &scanning_states] {
      const bool scanning = manager.isScanning ();
      scanning_states.push_back (scanning);
      if (scanning && !promoted)
        {
          promoted = true;
          manager.beginFullRescan ();
        }
    });

  QSignalSpy finished_spy (&manager, &PluginScanManager::scanningFinished);
  manager.beginScan ();
  ASSERT_TRUE (finished_spy.wait (5000));

  EXPECT_EQ (finished_spy.size (), 1);
  EXPECT_EQ (scanning_states, (std::vector<bool>{ true, false }));
  EXPECT_EQ (scanner_ptr->call_count, 1);
  EXPECT_EQ (catalog->rowCount (), 1);
}

TEST_F (
  ScanManagerTest,
  ReEntrantBeginFullRescanFromFinishingScanningChangedRunsAfterScanningFinished)
{
  TempVst3Path temp_path ("plugin_scan_reentrant_finish");
  catalog->blacklist_identifier (
    Protocol::ProtocolType::VST3, temp_path.identifier ());

  auto scanner = std::make_unique<TestScanner> ();
  scanner->file_modification_ms = temp_path.modification_ms ();
  TestScanner * scanner_ptr = scanner.get ();

  PluginScanManager manager (
    catalog, formats, paths_for (temp_path.search_path ()), std::move (scanner));

  enum class Event : std::uint8_t
  {
    ScanningTrue,
    ScanningFalse,
    FinishedWhileIdle,
    FinishedWhileScanning,
  };
  std::vector<Event> events;
  bool               restarted = false;

  QObject::connect (
    &manager, &PluginScanManager::scanningChanged, &manager,
    [&manager, &events, &restarted] {
      if (manager.isScanning ())
        {
          events.push_back (Event::ScanningTrue);
        }
      else
        {
          events.push_back (Event::ScanningFalse);
          if (!restarted)
            {
              restarted = true;
              manager.beginFullRescan ();
            }
        }
    });
  QObject::connect (
    &manager, &PluginScanManager::scanningFinished, &manager,
    [&manager, &events] {
      events.push_back (
        manager.isScanning ()
          ? Event::FinishedWhileScanning
          : Event::FinishedWhileIdle);
    });

  QSignalSpy finished_spy (&manager, &PluginScanManager::scanningFinished);
  manager.beginScan ();
  ASSERT_TRUE (
    QTest::qWaitFor (
      [&finished_spy] { return finished_spy.size () >= 2; }, 5000));

  EXPECT_EQ (
    events,
    (std::vector<Event>{
      Event::ScanningTrue, Event::ScanningFalse, Event::FinishedWhileIdle,
      Event::ScanningTrue, Event::ScanningFalse, Event::FinishedWhileIdle }));
  EXPECT_FALSE (manager.isScanning ());
  EXPECT_EQ (scanner_ptr->call_count, 1);
  EXPECT_EQ (catalog->rowCount (), 1);
}

TEST_F (ScanManagerTest, PathsProviderRunsOnManagerThread)
{
  TempVst3Path temp_path ("plugin_scan_provider_thread");
  auto         scanner = std::make_unique<TestScanner> ();
  scanner->file_modification_ms = temp_path.modification_ms ();
  TestScanner * scanner_ptr = scanner.get ();

  QThread *                   main_thread = QThread::currentThread ();
  std::vector<QThread *>      provider_threads;
  const auto                  search_path = temp_path.search_path ();
  ProtocolPluginPathsProvider provider =
    [&provider_threads, search_path] (Protocol::ProtocolType protocol) {
      provider_threads.push_back (QThread::currentThread ());
      auto list = std::make_unique<utils::FilePathList> ();
      if (protocol == Protocol::ProtocolType::VST3)
        list->add_path (search_path);
      return list;
    };

  PluginScanManager manager (
    catalog, formats, std::move (provider), std::move (scanner));

  QSignalSpy finished_spy (&manager, &PluginScanManager::scanningFinished);
  manager.beginScan ();
  ASSERT_TRUE (finished_spy.wait (5000));

  ASSERT_FALSE (provider_threads.empty ());
  for (QThread * thread : provider_threads)
    EXPECT_EQ (thread, main_thread);
  EXPECT_EQ (scanner_ptr->call_count, 1);
  EXPECT_EQ (catalog->rowCount (), 1);
}

} // namespace zrythm::plugins
