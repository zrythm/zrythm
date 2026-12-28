// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <condition_variable>
#include <expected>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

#include <QByteArray>
#include <QObject>
#include <QQuickItem>
#include <QString>
#include <QTemporaryDir>
#include <QVariantMap>
#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::frontends::gui::qml_tests
{

/**
 * @brief The state that the tests put a plugin scan in.
 *
 * A scanner that goes through the gate waits in the scan while the scan is
 * paused and fails the scan while fail_scan is set. scan_count is the
 * number of the scans that went through the gate. mutex guards the other
 * members, and cv wakes a scanner that waits in a paused scan.
 */
struct PluginScanGate
{
  std::mutex              mutex;
  std::condition_variable cv;
  bool                    pause_next_scan{ false };
  bool                    released{ true };
  bool                    fail_scan{ false };
  int                     scan_count{};
};

/**
 * @brief The helpers that the QML tests call.
 *
 * The helpers cover the golden images of the visual tests, the environment
 * variables of the process, the temporary directories of a test and the
 * gate of the plugin scan.
 *
 * QML reaches the helpers through the singleton `TestUtils` of the module
 * `QmlTests`. QML cannot create the type; the engine gets the instance
 * through `QQmlEngine::setExternalSingletonInstance()`.
 */
class TestUtils final : public QObject
{
  Q_OBJECT
  Q_PROPERTY (
    QString goldenRoot READ goldenRoot WRITE setGoldenRoot NOTIFY
      goldenRootChanged)
  Q_PROPERTY (
    bool goldenUpdatesEnabled READ goldenUpdatesEnabled WRITE
      setGoldenUpdatesEnabled NOTIFY goldenUpdatesEnabledChanged)
  QML_ELEMENT
  QML_SINGLETON
  QML_UNCREATABLE ("The QML engine holds the only instance of the singleton")
  Q_DISABLE_COPY_MOVE (TestUtils)

public:
  explicit TestUtils (QObject * parent = nullptr);
  ~TestUtils () override = default;

  /** @brief The gate that the scanner of the plugins goes through. */
  [[nodiscard]] std::shared_ptr<PluginScanGate> plugin_scan_gate () const
  {
    return plugin_scan_gate_;
  }

  Q_INVOKABLE static QString clipboardText ();

  Q_INVOKABLE static void
  setEnvironmentVariable (const QString &name, const QString &value);

  Q_INVOKABLE static void unsetEnvironmentVariable (const QString &name);

  Q_INVOKABLE void saveEnvironmentVariable (const QString &name);

  Q_INVOKABLE void restoreEnvironmentVariable (const QString &name);

  /** @brief Makes the next plugin scan wait until releasePluginScan(). */
  Q_INVOKABLE void pauseNextPluginScan ();

  /** @brief Ends the wait of a plugin scan that pauseNextPluginScan() made. */
  Q_INVOKABLE void releasePluginScan ();

  /** @brief Makes each plugin scan fail while fail is true. */
  Q_INVOKABLE void setPluginScanFail (bool fail);

  /** @brief The number of the plugin scans that went through the gate. */
  Q_INVOKABLE int pluginScanCount () const;

  /** @brief Directory that the names of the golden images resolve against. */
  [[nodiscard]] QString goldenRoot () const;

  void setGoldenRoot (const QString &root);

  /**
   * @brief True when the tests write their golden images. The value is true
   * when the test binary starts with ZRYTHM_UPDATE_GOLDENS=1.
   */
  [[nodiscard]] bool goldenUpdatesEnabled () const;

  void setGoldenUpdatesEnabled (bool enabled);

  /**
   * @brief Measures how much of an item is painted.
   *
   * Renders the window of the item and counts the pixels under the item that
   * differ in red, green or blue from the background color of the window.
   *
   * @param item The item. It must be in a window, and a part of it must lie
   * inside the window.
   * @return ok and message. When ok is true, the result also has the share of
   * the painted pixels and the width and the height of the captured image.
   */
  Q_INVOKABLE static QVariantMap paintedShare (const QQuickItem * item);

  /**
   * @brief Compares the pixels under an item with a golden image.
   *
   * @param item The item. It must be in a window, and a part of it must lie
   * inside the window.
   * @param name The name of the golden image under goldenRoot(), without its
   * file extension.
   * @return ok and message. When ok is true, the result also has matches, the
   * largest color channel difference and the share of the differing pixels.
   * A difference puts the path of the captured image into message.
   */
  Q_INVOKABLE QVariantMap
  compareWithGolden (const QQuickItem * item, const QString &name) const;

  /**
   * @brief Writes the pixels under an item as a golden image.
   *
   * The call writes nothing while goldenUpdatesEnabled is false.
   *
   * @param item The item. It must be in a window, and a part of it must lie
   * inside the window.
   * @param name The name of the golden image under goldenRoot(), without its
   * file extension.
   * @return ok and message. When ok is true, the result also has the path of
   * the written image, the size of the file in bytes and the width and the
   * height of the image. ok is false with the reason while
   * goldenUpdatesEnabled is false.
   */
  Q_INVOKABLE QVariantMap
  writeGolden (const QQuickItem * item, const QString &name) const;

  /**
   * @brief Returns how many bytes of their compressed image data two golden
   * image files share: the bytes before their first difference plus the bytes
   * after their last difference.
   *
   * @param pathA The path of the first file.
   * @param pathB The path of the second file.
   * @return ok and message. When ok is true, the result also has the number
   * of the shared bytes and the total number of the compressed bytes of the
   * second image.
   */
  Q_INVOKABLE static QVariantMap
  sharedCompressedByteCount (const QString &pathA, const QString &pathB);

  /**
   * @brief Creates a directory in the temporary directory of the user. It is
   * removed when the tests end.
   *
   * @return The path of the directory.
   */
  Q_INVOKABLE QString createTemporaryDirectory ();

Q_SIGNALS:
  void goldenRootChanged ();
  void goldenUpdatesEnabledChanged ();

private:
  /** @brief The directory of the golden images as a path. */
  [[nodiscard]] std::filesystem::path golden_root_path () const;

  [[nodiscard]] std::expected<std::filesystem::path, QString>
  make_golden_path (const QString &name) const;

  std::shared_ptr<PluginScanGate> plugin_scan_gate_{
    std::make_shared<PluginScanGate> ()
  };
  std::map<QString, std::optional<QByteArray>> saved_env_vars_;
  std::vector<std::unique_ptr<QTemporaryDir>>  temporary_directories_;
  QString golden_root_{ QString::fromUtf8 (QUICK_TEST_SOURCE_DIR "/goldens") };
  bool    golden_updates_enabled_;
};

} // namespace zrythm::frontends::gui::qml_tests
