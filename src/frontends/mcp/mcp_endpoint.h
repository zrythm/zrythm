// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtQmlIntegration/qqmlintegration.h>

namespace zrythm::frontends::mcp
{

/**
 * @brief The state of the MCP endpoint as seen from outside the server.
 *
 * errorText holds the reason while state is Failed, and it is empty in
 * every other state. listeningPort holds the port in use while state
 * is Listening, and it is 0 in every other state.
 */
class McpEndpoint : public QObject
{
  Q_OBJECT
  QML_ELEMENT
  QML_UNCREATABLE ("Owned by the project session")

  Q_PROPERTY (
    zrythm::frontends::mcp::McpEndpoint::State state READ state NOTIFY
      stateChanged FINAL)
  Q_PROPERTY (
    int listeningPort READ listeningPort NOTIFY listeningPortChanged FINAL)
  Q_PROPERTY (QString errorText READ errorText NOTIFY errorTextChanged FINAL)

public:
  enum class State
  {
    /** The endpoint is off, and no failure is reported. */
    Off,
    /** The endpoint starts. */
    Starting,
    /** The endpoint listens, and clients can connect. */
    Listening,
    /** The endpoint could not start. errorText() says why. */
    Failed,
  };
  Q_ENUM (State)

  ~McpEndpoint () override;

  [[nodiscard]] State state () const { return state_; }

  /** The port the endpoint listens on while the state is Listening,
   * and 0 in every other state. */
  [[nodiscard]] int listeningPort () const { return listening_port_; }

  /** The reason the endpoint is off while the state is Failed, and an
   * empty string in every other state. */
  [[nodiscard]] QString errorText () const { return error_text_; }

Q_SIGNALS:
  void stateChanged ();
  void listeningPortChanged ();
  void errorTextChanged ();

protected:
  explicit McpEndpoint (QObject * parent = nullptr);

  /** Sets the state to @p state. A state other than Failed clears the
   * error text, and a state other than Listening clears the port. */
  void set_state (State state);
  /** Sets the port the endpoint listens on. It is cleared when the
   * state leaves Listening. */
  void set_listening_port (int port);
  /** Sets the reason the endpoint is off. It is shown while the state
   * is Failed. */
  void set_error_text (const QString &text);

private:
  State   state_{ State::Off };
  int     listening_port_{};
  QString error_text_;
};

} // namespace zrythm::frontends::mcp
