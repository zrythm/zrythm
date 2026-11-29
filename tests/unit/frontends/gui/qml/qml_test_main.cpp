// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <memory>

#include "frontends/mcp/mcp_endpoint.h"
#include "utils/app_settings.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QQmlContext>
#include <QQmlEngine>
#include <QtQuickTest>

#include "helpers/in_memory_settings_backend.h"

namespace
{
// An endpoint the tests put in a state by hand. Exposed to the tests as
// the context property "testMcpEndpoint".
class FakeMcpEndpoint final : public zrythm::frontends::mcp::McpEndpoint
{
  Q_OBJECT

public:
  explicit FakeMcpEndpoint (QObject * parent = nullptr) : McpEndpoint (parent)
  {
  }

  Q_INVOKABLE void start () { set_state (State::Starting); }
  /** Listens on @p port. The port is set before the state. */
  Q_INVOKABLE void listen (int port)
  {
    set_listening_port (port);
    set_state (State::Listening);
  }
  Q_INVOKABLE void turnOff () { set_state (State::Off); }
  /** The reason goes first: a state other than Failed clears it. */
  Q_INVOKABLE void fail (const QString &reason)
  {
    set_error_text (reason);
    set_state (State::Failed);
  }
};

// Exposed to the tests as the context property "testUtils".
class QmlTestSetup final : public QObject
{
  Q_OBJECT

public:
  Q_INVOKABLE static QString clipboardText ()
  {
    return QGuiApplication::clipboard ()->text ();
  }

  Q_INVOKABLE static void
  setEnvironmentVariable (const QString &name, const QString &value)
  {
    const auto name_bytes = name.toUtf8 ();
    qputenv (name_bytes.constData (), value.toUtf8 ());
  }

  Q_INVOKABLE static void unsetEnvironmentVariable (const QString &name)
  {
    qunsetenv (name.toUtf8 ().constData ());
  }

private Q_SLOTS:
  void qmlEngineAvailable (QQmlEngine * engine)
  {
    settings_ = std::make_unique<zrythm::utils::AppSettings> (
      std::make_unique<zrythm::test_helpers::InMemorySettingsBackend> (),
      zrythm::utils::UserDirectories{}, this);
    endpoint_ = std::make_unique<FakeMcpEndpoint> (this);
    engine->rootContext ()->setContextProperty (
      "testAppSettings", settings_.get ());
    engine->rootContext ()->setContextProperty (
      "testMcpEndpoint", endpoint_.get ());
    engine->rootContext ()->setContextProperty ("testUtils", this);
  }

private:
  std::unique_ptr<zrythm::utils::AppSettings> settings_;
  std::unique_ptr<FakeMcpEndpoint>            endpoint_;
};
}

QUICK_TEST_MAIN_WITH_SETUP (qml_tests, QmlTestSetup)

#include "qml_test_main.moc"
