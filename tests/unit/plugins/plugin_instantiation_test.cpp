// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <chrono>
#include <span>

#include "plugins/faust/faust_plugin.h"
#include "plugins/plugin_instantiation.h"
#include "utils/object_registry.h"

#include <QFutureWatcher>
#include <QObject>
#include <QSignalSpy>

#include "helpers/scoped_qcoreapplication.h"

#include <gtest/gtest.h>

namespace zrythm::plugins
{

class PluginInstantiationTest : public ::testing::Test
{
protected:
  void SetUp () override
  {
    registry_ = std::make_unique<utils::ObjectRegistry> ();
  }

  void TearDown () override { registry_.reset (); }

  // A plugin that never had a configuration applied stays Pending: its
  // instantiation never finishes
  PluginUuidReference create_pending_plugin ()
  {
    auto plugin_ref = utils::create_object<FaustPlugin> (*registry_, *registry_);
    EXPECT_EQ (
      plugin_ref.get ()->instantiationStatus (),
      Plugin::InstantiationStatus::Pending);
    return plugin_ref;
  }

  std::unique_ptr<utils::ObjectRegistry> registry_;
};

TEST_F (PluginInstantiationTest, WaitForPluginIdsTimesOutOnPendingPlugin)
{
  auto       pending_ref = create_pending_plugin ();
  const auto id = type_safe::get (pending_ref.id ());

  const auto start = std::chrono::steady_clock::now ();
  wait_for_plugin_instantiations (
    *registry_, std::span<const QUuid>{ &id, 1 },
    std::chrono::milliseconds (50));
  const auto elapsed = std::chrono::steady_clock::now () - start;

  // The plugin stays Pending, so the wait can only end at the deadline
  EXPECT_GE (elapsed, std::chrono::milliseconds (50));
  EXPECT_LT (elapsed, std::chrono::seconds (5));
  EXPECT_EQ (
    pending_ref.get ()->instantiationStatus (),
    Plugin::InstantiationStatus::Pending);
}

TEST_F (PluginInstantiationTest, WaitForPluginIdsIgnoresOtherPendingPlugins)
{
  auto pending_ref = create_pending_plugin ();

  const auto start = std::chrono::steady_clock::now ();
  wait_for_plugin_instantiations (
    *registry_, std::span<const QUuid>{}, std::chrono::milliseconds (50));
  const auto elapsed = std::chrono::steady_clock::now () - start;

  // An empty ID set returns immediately even though the registry holds
  // a Pending plugin
  EXPECT_LT (elapsed, std::chrono::seconds (1));
}

TEST_F (PluginInstantiationTest, WaitForPluginIdsIgnoresUnregisteredIds)
{
  auto pending_ref = create_pending_plugin ();

  const auto unknown_id = QUuid::createUuid ();
  const auto start = std::chrono::steady_clock::now ();
  wait_for_plugin_instantiations (
    *registry_, std::span<const QUuid>{ &unknown_id, 1 },
    std::chrono::milliseconds (50));
  const auto elapsed = std::chrono::steady_clock::now () - start;

  EXPECT_LT (elapsed, std::chrono::seconds (1));
}

/**
 * Work that waits for the end of plugin instantiations under a Qt
 * application: the work connects the signals of the plugins and runs a
 * timer, which need the event loop.
 */
class PluginInstantiationFutureTest
    : public ::testing::Test,
      private test_helpers::ScopedQCoreApplication
{
protected:
  void SetUp () override
  {
    registry_ = std::make_unique<utils::ObjectRegistry> ();
  }

  void TearDown () override { registry_ = nullptr; }

  // A plugin that never had a configuration applied stays Pending: its
  // instantiation never finishes
  PluginUuidReference create_pending_plugin ()
  {
    return utils::create_object<FaustPlugin> (*registry_, *registry_);
  }

  std::unique_ptr<utils::ObjectRegistry> registry_;
};

// The future ends in the call when no plugin it waits for is pending
TEST_F (PluginInstantiationFutureTest, FutureEndsInTheCallWhenNothingIsPending)
{
  auto       pending_ref = create_pending_plugin ();
  QObject    owner;
  const auto unknown_id = QUuid::createUuid ();
  const auto work = wait_for_plugin_instantiations_async (
    *registry_, std::span<const QUuid>{ &unknown_id, 1 }, owner,
    std::chrono::milliseconds (50));
  EXPECT_TRUE (work.isFinished ());
  EXPECT_FALSE (work.isCanceled ());
}

// The future ends when the pending plugin finishes its instantiation
TEST_F (PluginInstantiationFutureTest, FutureEndsWhenThePendingPluginFinished)
{
  auto       pending_ref = create_pending_plugin ();
  const auto plugin_id = type_safe::get (pending_ref.id ());
  QObject    owner;
  const auto work = wait_for_plugin_instantiations_async (
    *registry_, std::span<const QUuid>{ &plugin_id, 1 }, owner,
    std::chrono::seconds (30));
  EXPECT_FALSE (work.isFinished ());
  QFutureWatcher<void> watcher;
  QSignalSpy           finished (&watcher, &QFutureWatcher<void>::finished);
  watcher.setFuture (work);

  Q_EMIT pending_ref.get ()->instantiationFinished (true, QString ());

  ASSERT_TRUE (finished.wait (5000));
  EXPECT_TRUE (work.isFinished ());
  EXPECT_EQ (
    pending_ref.get ()->instantiationStatus (),
    Plugin::InstantiationStatus::Successful);
}

// The future ends when its owner ends, also while a plugin is pending
TEST_F (PluginInstantiationFutureTest, FutureEndsWhenTheOwnerEnds)
{
  auto                 pending_ref = create_pending_plugin ();
  const auto           plugin_id = type_safe::get (pending_ref.id ());
  QFutureWatcher<void> watcher;
  QSignalSpy           finished (&watcher, &QFutureWatcher<void>::finished);
  {
    QObject    owner;
    const auto work = wait_for_plugin_instantiations_async (
      *registry_, std::span<const QUuid>{ &plugin_id, 1 }, owner,
      std::chrono::seconds (30));
    EXPECT_FALSE (work.isFinished ());
    watcher.setFuture (work);
  }

  ASSERT_TRUE (finished.wait (5000));
  EXPECT_TRUE (watcher.future ().isFinished ());
  EXPECT_EQ (
    pending_ref.get ()->instantiationStatus (),
    Plugin::InstantiationStatus::Pending);
}

// The future ends at the timeout while the plugin stays pending
TEST_F (PluginInstantiationFutureTest, FutureEndsAtTheTimeoutOnAPendingPlugin)
{
  auto       pending_ref = create_pending_plugin ();
  const auto plugin_id = type_safe::get (pending_ref.id ());
  QObject    owner;
  const auto work = wait_for_plugin_instantiations_async (
    *registry_, std::span<const QUuid>{ &plugin_id, 1 }, owner,
    std::chrono::milliseconds (50));
  EXPECT_FALSE (work.isFinished ());
  QFutureWatcher<void> watcher;
  QSignalSpy           finished (&watcher, &QFutureWatcher<void>::finished);
  watcher.setFuture (work);

  ASSERT_TRUE (finished.wait (5000));
  EXPECT_TRUE (work.isFinished ());
  EXPECT_EQ (
    pending_ref.get ()->instantiationStatus (),
    Plugin::InstantiationStatus::Pending);
}

} // namespace zrythm::plugins
