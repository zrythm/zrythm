// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <expected>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

#include "utils/exceptions.h"
#include "utils/io_utils.h"
#include "utils/utf8_string.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QObject>
#include <QQuickItem>
#include <QString>
#include <QTemporaryDir>
#include <QVariantMap>
#include <QtEnvironmentVariables>
#include <QtLogging>

#include "helpers/visual_capture.h"
#include "helpers/visual_comparison.h"

#include "test_utils.h"

namespace zrythm::frontends::gui::qml_tests
{

using namespace Qt::StringLiterals;

namespace
{

// The results that the visual test helpers return to QML carry the outcome of
// the call in "ok" and "message".
QVariantMap
make_result (bool ok, const QString &message)
{
  return {
    { u"ok"_s,      ok      },
    { u"message"_s, message }
  };
}

} // namespace

TestUtils::TestUtils (QObject * parent)
    : QObject (parent),
      golden_updates_enabled_ (
        qEnvironmentVariableIntValue (
          zrythm::test_helpers::kGoldenUpdateEnvironmentVariable)
        == 1)
{
}

QString
TestUtils::clipboardText ()
{
  return QGuiApplication::clipboard ()->text ();
}

void
TestUtils::setEnvironmentVariable (const QString &name, const QString &value)
{
  const auto name_bytes = name.toUtf8 ();
  qputenv (name_bytes.constData (), value.toUtf8 ());
}

void
TestUtils::unsetEnvironmentVariable (const QString &name)
{
  qunsetenv (name.toUtf8 ().constData ());
}

void
TestUtils::saveEnvironmentVariable (const QString &name)
{
  const auto name_bytes = name.toUtf8 ();
  if (qEnvironmentVariableIsSet (name_bytes.constData ()))
    saved_env_vars_[name] = qgetenv (name_bytes.constData ());
  else
    saved_env_vars_[name] = std::nullopt;
}

void
TestUtils::restoreEnvironmentVariable (const QString &name)
{
  const auto it = saved_env_vars_.find (name);
  if (it == saved_env_vars_.end ())
    return;
  const auto name_bytes = name.toUtf8 ();
  if (it->second.has_value ())
    qputenv (name_bytes.constData (), *it->second);
  else
    qunsetenv (name_bytes.constData ());
  saved_env_vars_.erase (it);
}

void
TestUtils::pauseNextPluginScan ()
{
  std::lock_guard lock (plugin_scan_gate_->mutex);
  plugin_scan_gate_->pause_next_scan = true;
  plugin_scan_gate_->released = false;
}

void
TestUtils::releasePluginScan ()
{
  {
    std::lock_guard lock (plugin_scan_gate_->mutex);
    plugin_scan_gate_->pause_next_scan = false;
    plugin_scan_gate_->released = true;
  }
  plugin_scan_gate_->cv.notify_all ();
}

void
TestUtils::setPluginScanFail (bool fail)
{
  std::lock_guard lock (plugin_scan_gate_->mutex);
  plugin_scan_gate_->fail_scan = fail;
}

int
TestUtils::pluginScanCount () const
{
  std::lock_guard lock (plugin_scan_gate_->mutex);
  return plugin_scan_gate_->scan_count;
}

QString
TestUtils::goldenRoot () const
{
  return golden_root_;
}

void
TestUtils::setGoldenRoot (const QString &root)
{
  if (root == golden_root_)
    return;
  golden_root_ = root;
  Q_EMIT goldenRootChanged ();
}

bool
TestUtils::goldenUpdatesEnabled () const
{
  return golden_updates_enabled_;
}

void
TestUtils::setGoldenUpdatesEnabled (bool enabled)
{
  if (enabled == golden_updates_enabled_)
    return;
  golden_updates_enabled_ = enabled;
  Q_EMIT goldenUpdatesEnabledChanged ();
}

QVariantMap
TestUtils::paintedShare (const QQuickItem * item)
{
  const auto captured = zrythm::test_helpers::capture_item (item);
  if (!captured)
    return make_result (false, captured.error ());
  QVariantMap result = make_result (true, {});
  result.insert (
    u"share"_s,
    zrythm::test_helpers::measure_painted_share (
      captured.value (), item->window ()->color ()));
  result.insert (u"width"_s, captured->width ());
  result.insert (u"height"_s, captured->height ());
  return result;
}

QVariantMap
TestUtils::compareWithGolden (const QQuickItem * item, const QString &name) const
{
  const auto golden_path = make_golden_path (name);
  if (!golden_path)
    return make_result (false, golden_path.error ());
  const auto captured = zrythm::test_helpers::capture_item (item);
  if (!captured)
    return make_result (false, captured.error ());
  const auto comparison = zrythm::test_helpers::compare_with_golden (
    captured.value (), golden_path.value (), golden_root_path ());
  if (!comparison)
    return make_result (false, comparison.error ());
  QVariantMap result = make_result (true, comparison->message);
  result.insert (u"matches"_s, comparison->matches);
  result.insert (u"maxChannelDifference"_s, comparison->max_channel_difference);
  result.insert (u"differingShare"_s, comparison->differing_share);
  return result;
}

QVariantMap
TestUtils::writeGolden (const QQuickItem * item, const QString &name) const
{
  if (!golden_updates_enabled_)
    {
      return make_result (
        false,
        u"TestUtils.writeGolden() needs TestUtils.goldenUpdatesEnabled. ZRYTHM_UPDATE_GOLDENS=1 sets it at the start of the test binary."_s);
    }
  const auto golden_path = make_golden_path (name);
  if (!golden_path)
    return make_result (false, golden_path.error ());
  const auto captured = zrythm::test_helpers::capture_item (item);
  if (!captured)
    return make_result (false, captured.error ());
  const auto saved = zrythm::test_helpers::save_golden_image (
    captured.value (), golden_path.value ());
  if (!saved)
    return make_result (false, saved.error ());
  QVariantMap result = make_result (true, {});
  result.insert (u"bytes"_s, *saved);
  result.insert (u"height"_s, captured->height ());
  result.insert (
    u"path"_s,
    zrythm::test_helpers::convert_path_to_text (golden_path.value ()));
  result.insert (u"width"_s, captured->width ());
  return result;
}

QVariantMap
TestUtils::sharedCompressedByteCount (const QString &pathA, const QString &pathB)
{
  const auto shared = zrythm::test_helpers::measure_shared_compressed_bytes (
    zrythm::utils::Utf8String::from_qstring (pathA).to_path (),
    zrythm::utils::Utf8String::from_qstring (pathB).to_path ());
  if (!shared)
    return make_result (false, shared.error ());
  QVariantMap result = make_result (true, {});
  result.insert (u"shared"_s, shared->shared);
  result.insert (u"total"_s, shared->total);
  return result;
}

QString
TestUtils::createTemporaryDirectory ()
{
  std::unique_ptr<QTemporaryDir> directory;
  try
    {
      directory = zrythm::utils::io::make_tmp_dir ();
    }
  catch (const zrythm::utils::ZrythmException &exception)
    {
      qFatal ("%s", exception.what ());
    }
  const QString path = directory->path ();
  temporary_directories_.push_back (std::move (directory));
  return path;
}

std::filesystem::path
TestUtils::golden_root_path () const
{
  return zrythm::utils::Utf8String::from_qstring (golden_root_).to_path ();
}

std::expected<std::filesystem::path, QString>
TestUtils::make_golden_path (const QString &name) const
{
  return zrythm::test_helpers::make_golden_path (golden_root_path (), name);
}

} // namespace zrythm::frontends::gui::qml_tests
