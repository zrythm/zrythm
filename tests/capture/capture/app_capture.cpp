// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <expected>
#include <filesystem>
#include <functional>
#include <iostream>
#include <optional>
#include <ranges>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "frontends/gui/backend/notification.h"
#include "frontends/gui/backend/notification_center.h"
#include "frontends/gui/backend/project_manager.h"
#include "frontends/gui/backend/project_session.h"
#include "frontends/gui/backend/zrythm_application.h"
#include "frontends/scripting/script_service.h"
#include "utils/app_settings.h"
#include "utils/user_directories.h"
#include "utils/utf8_string.h"

#include <QCursor>
#include <QDeadlineTimer>
#include <QEvent>
#include <QEventLoop>
#include <QGuiApplication>
#include <QImage>
#include <QKeySequence>
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QQmlApplicationEngine>
#include <QQmlEngine>
#include <QQmlIncubationController>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStyleHints>
#include <QTimer>
#include <QVariant>
#include <QWindow>
#include <QtCore/Qt>
#include <QtGlobal>
#include <QtGui/qtestsupport_gui.h>
#include <QtQml/qqml.h>
#include <QtTest/QTest>
#include <QtTest/qtestkeyboard.h>
#include <QtTest/qtestmouse.h>
#include <QtTypes>

#include "helpers/visual_capture.h"

#include "capture/app_capture.h"
#include "capture/capture_environment.h"
#include "capture/figure_definition.h"
#include "capture/figure_image.h"
#include "operations/app_operations.h"
#include "operations/job.h"
#include "operations/operation.h"

namespace zrythm::capture
{

namespace
{

using namespace Qt::StringLiterals;

/** @brief Time until the project window must exist. */
constexpr std::chrono::milliseconds kProjectLoadTimeout{ 60'000 };
/** @brief Time until the project window must be exposed. */
constexpr std::chrono::milliseconds kWindowExposeTimeout{ 60'000 };
/** @brief Time until the window shows a new frame after a request. */
constexpr std::chrono::milliseconds kFrameTimeout{ 10'000 };
/** @brief Time until the script of a figure must end. */
constexpr std::chrono::milliseconds kScriptTimeout{ 60'000 };
/** @brief Time until the property of a waitFor step must reach its
 * value. */
constexpr std::chrono::milliseconds kPropertyTimeout{ 5'000 };
/** @brief Time until the items that the interface creates in the
 * background must exist. */
constexpr std::chrono::milliseconds kIncubationTimeout{ 10'000 };
/** @brief Longest time of one turn of the event loop while a condition is
 * checked. */
constexpr std::chrono::milliseconds kEventLoopSlice{ 10 };
/** @brief Number of pointer moves of a drag between the press and the
 * release. */
constexpr int kDragMoves = 10;
/** @brief Time between two actions of a held drag. */
constexpr std::chrono::milliseconds kDragTick{ 20 };
/** @brief Time until a held drag must start after its press. */
constexpr std::chrono::milliseconds kDragStartTimeout{ 5'000 };
/** @brief Time that a held drag has beyond the time for its start, its
 * settle times, the wait for the loaders and the time for a frame. */
constexpr std::chrono::milliseconds kDragEndMargin{ 2'000 };
/** @brief Delay of every tooltip after the tool closed it: no capture
 * waits that long. */
constexpr std::chrono::milliseconds kToolTipDelayAfterClose{ std::chrono::hours{
  24 } };

/** @brief Writes @p message to the standard error. */
void
report_failure (const QString &message)
{
  std::cerr << utils::Utf8String::from_qstring (message).view () << '\n';
}

/** @brief Returns the text of a message of the C++ runtime. */
QString
describe_error (const std::string &message)
{
  return utils::Utf8String::from_utf8_encoded_string (message).to_qstring ();
}

/** @brief Returns the text of an error of the file system. */
QString
describe_error (const std::error_code &error)
{
  return describe_error (error.message ());
}

/** @brief Returns @p path as text, for a message. */
QString
describe_path (const std::filesystem::path &path)
{
  return utils::Utf8String::from_path (path).to_qstring ();
}

/**
 * @brief Lets the event loop run until @p done returns true.
 *
 * @param done The condition.
 * @param timeout The time after which the wait ends.
 * @return True when @p done returned true, false when the time passed.
 */
bool
wait_until (const std::function<bool ()> &done, std::chrono::milliseconds timeout)
{
  const QDeadlineTimer deadline{ timeout, Qt::PreciseTimer };
  while (!done ())
    {
      const auto remaining = deadline.remainingTime ();
      if (remaining <= 0)
        return false;
      QEventLoop loop;
      QTimer::singleShot (
        std::chrono::milliseconds{
          std::min<qint64> (remaining, kEventLoopSlice.count ()) },
        &loop, &QEventLoop::quit);
      loop.exec ();
    }
  return true;
}

/**
 * @brief Lets the event loop run for @p time.
 */
void
run_event_loop (std::chrono::milliseconds time)
{
  QEventLoop loop;
  QTimer::singleShot (time, &loop, &QEventLoop::quit);
  loop.exec ();
}

/**
 * @brief Returns the number of items that the asynchronous loaders of
 * @p engine create at the moment.
 */
int
incubating_object_count (const QQmlEngine &engine)
{
  const auto * controller = engine.incubationController ();
  return controller == nullptr ? 0 : controller->incubatingObjectCount ();
}

/**
 * @brief Returns the message of a loader that did not end in time.
 *
 * @param incubating The number of items that were still being created.
 * @param when The moment of the capture at which the loader did not end.
 */
QString
make_incubation_message (int incubating, const QString &when)
{
  return u"An item that the interface creates in the background was still "
         u"being created %1 ms after %2 (%3 at the last check)."_s
           .arg (QString::number (kIncubationTimeout.count ()))
           .arg (when)
           .arg (incubating);
}

/**
 * @brief Lets the event loop run until the asynchronous loaders of
 * @p engine created their items.
 *
 * @param engine The engine of the interface.
 * @param when The moment of the capture, for the message.
 * @return Nothing, or the reason when a loader did not end in time.
 */
std::expected<void, QString>
wait_for_incubation (const QQmlEngine &engine, const QString &when)
{
  if (incubating_object_count (engine) == 0)
    return {};
  const auto ended = wait_until (
    [&engine] { return incubating_object_count (engine) == 0; },
    kIncubationTimeout);
  if (!ended)
    return std::unexpected (
      make_incubation_message (incubating_object_count (engine), when));
  return {};
}

/**
 * @brief Closes every tooltip that exists below @p window and below the
 * engine of @p window, and sets the delay of each to
 * kToolTipDelayAfterClose.
 *
 * A tooltip opens when its delay ends while its visible property is
 * true. The delay of kToolTipDelayAfterClose ends after every capture,
 * so a tooltip that the hover state of a control shows again stays
 * closed.
 */
void
close_tool_tips (const QQuickWindow &window)
{
  const auto close_below = [] (const QObject &root) {
    // QQuickToolTip and QQuickToolTipAttached have no public C++
    // headers, so they are found by class name. The attached object
    // copies its delay to the shared tooltip each time it shows it, so
    // its delay is set too
    for (auto * object : root.findChildren<QObject *> ())
      {
        if (
          !object->inherits ("QQuickToolTip")
          && !object->inherits ("QQuickToolTipAttached"))
          continue;
        // The visible setter of a tooltip also stops its delay
        object->setProperty ("visible", false);
        object->setProperty (
          "delay", static_cast<int> (kToolTipDelayAfterClose.count ()));
      }
  };
  close_below (window);
  if (const auto * engine = qmlEngine (&window); engine != nullptr)
    close_below (*engine);
}

/**
 * @brief Lets the event loop run for the settle time of @p figure and
 * until the asynchronous loaders of @p engine ended their work.
 *
 * An item that a loader creates after the settle time changes the window,
 * so the settle time starts again after the last loader ended.
 *
 * @param figure The figure, for its settle time.
 * @param engine The engine of the interface.
 * @return Nothing, or the reason when a loader did not end in time.
 */
std::expected<void, QString>
settle_before_grab (const FigureDefinition &figure, const QQmlEngine &engine)
{
  std::optional<QDeadlineTimer> deadline;
  while (true)
    {
      run_event_loop (figure.settle_time);
      if (incubating_object_count (engine) == 0)
        return {};
      // The time of every wait for a loader together is bounded
      if (!deadline)
        deadline.emplace (kIncubationTimeout, Qt::PreciseTimer);
      const auto remaining = deadline->remainingTime ();
      const auto ended =
        remaining > 0
        && wait_until (
          [&engine] { return incubating_object_count (engine) == 0; },
          std::chrono::milliseconds{
            std::min<qint64> (remaining, kIncubationTimeout.count ()) });
      if (!ended)
        return std::unexpected (make_incubation_message (
          incubating_object_count (engine), u"the settle time"_s));
    }
}

/** @brief Counts the frames a window showed. */
class FrameCounter : public QObject
{
public:
  explicit FrameCounter (QQuickWindow &window)
  {
    QObject::connect (&window, &QQuickWindow::frameSwapped, this, [this] {
      ++count_;
    });
  }

  /** @brief The number of frames so far. */
  [[nodiscard]] int count () const { return count_.load (); }

  /**
   * @brief Waits until the window showed a frame after the frame number
   * @p frames_before.
   */
  [[nodiscard]] bool wait_for_frame_after (int frames_before) const
  {
    return wait_until (
      [this, frames_before] { return count () > frames_before; }, kFrameTimeout);
  }

private:
  std::atomic<int> count_{};
};

/**
 * @brief Holds the message of a refusal to create or to load the project.
 *
 * The signal also comes from worker threads. The watcher lives on the
 * thread of the application, so Qt delivers the message on that thread.
 */
class ProjectLoadWatcher : public QObject
{
public:
  explicit ProjectLoadWatcher (frontends::gui::ProjectManager &manager)
  {
    QObject::connect (
      &manager, &frontends::gui::ProjectManager::projectLoadingFailed, this,
      &ProjectLoadWatcher::note_failure);
  }

  ProjectLoadWatcher (const ProjectLoadWatcher &) = delete;
  ProjectLoadWatcher &operator= (const ProjectLoadWatcher &) = delete;

  /** @brief The message of the refusal, or an empty text while the
   * project was not refused. */
  [[nodiscard]] const QString &failure () const { return failure_; }

private:
  void note_failure (const QString &message) { failure_ = message; }

  QString failure_;
};

/**
 * @brief Requests a new frame of @p window and waits for it.
 *
 * @param window The window.
 * @param frames The frame counter of the window.
 * @return True when the window showed a new frame, false when it showed
 * none within the frame time.
 */
bool
render_new_frame (QQuickWindow &window, const FrameCounter &frames)
{
  const int before = frames.count ();
  window.update ();
  return frames.wait_for_frame_after (before);
}

/** @brief Returns the text of @p point, for a message. */
QString
describe_point (const QPoint &point)
{
  return u"[%1, %2]"_s.arg (point.x ()).arg (point.y ());
}

/** @brief Returns the name of the action of @p step, for a message. */
QString
describe_step (const Step &step)
{
  switch (step.kind)
    {
    case Step::Kind::Click:
      return u"click at %1"_s.arg (describe_point (step.position));
    case Step::Kind::DoubleClick:
      return u"doubleClick at %1"_s.arg (describe_point (step.position));
    case Step::Kind::RightClick:
      return u"rightClick at %1"_s.arg (describe_point (step.position));
    case Step::Kind::Press:
      return u"press at %1"_s.arg (describe_point (step.position));
    case Step::Kind::Move:
      return u"move to %1"_s.arg (describe_point (step.position));
    case Step::Kind::Release:
      return u"release at %1"_s.arg (describe_point (step.position));
    case Step::Kind::Drag:
      return u"drag from %1 to %2"_s.arg (
        describe_point (step.position), describe_point (step.end_position));
    case Step::Kind::HoldDrag:
      return u"holdDrag from %1 to %2"_s.arg (
        describe_point (step.position), describe_point (step.end_position));
    case Step::Kind::Key:
      return u"key \"%1\""_s.arg (
        step.key_sequence.toString (QKeySequence::PortableText));
    case Step::Kind::Wait:
      return u"wait %1 ms"_s.arg (QString::number (step.wait_time.count ()));
    case Step::Kind::Notify:
      return u"notify \"%1\""_s.arg (step.notification->title);
    case Step::Kind::WaitFor:
      return u"waitFor \"%1\" of \"%2\""_s.arg (
        step.target->name, step.target->object_name);
    }
  std::unreachable ();
}

/** @brief Returns the message of a frame that did not come after
 * @p what. */
QString
make_no_frame_message (const QString &what)
{
  return u"The project window showed no new frame within %1 ms after %2."_s
    .arg (QString::number (kFrameTimeout.count ()), what);
}

/** @brief Returns the severity of the notification center for @p kind. */
frontends::gui::Notification::Severity
to_severity (NotificationKind kind)
{
  switch (kind)
    {
    case NotificationKind::Info:
      return frontends::gui::Notification::Info;
    case NotificationKind::Success:
      return frontends::gui::Notification::Success;
    case NotificationKind::Warning:
      return frontends::gui::Notification::Warning;
    case NotificationKind::Error:
      return frontends::gui::Notification::Error;
    }
  std::unreachable ();
}

/**
 * @brief Posts @p message to the notification center of @p window, as many
 * times as the message says.
 *
 * @param message The message.
 * @param window The project window.
 * @return Nothing, or the reason when the window has no notification
 * center.
 */
std::expected<void, QString>
post_notification (const NotificationMessage &message, QQuickWindow &window)
{
  auto * center =
    window.property ("notificationCenter")
      .value<frontends::gui::NotificationCenter *> ();
  if (center == nullptr)
    {
      return std::unexpected (
        u"The project window has no notification center."_s);
    }
  const auto severity = to_severity (message.kind);
  for (const auto _ : std::views::iota (0, message.count))
    {
      center->post (severity, message.title, message.detail, message.tag);
    }
  return {};
}

/**
 * @brief Waits until the property of @p target holds at least the value of
 * the target on every item with the object name of the target.
 *
 * The property is read after every frame of the window and every
 * millisecond, so that a value which an animation or a timer drives is seen
 * as soon as it is reached. An item with the object name can appear after
 * the step started, for example from a loader, so the window is searched
 * again at every read.
 *
 * @param target The property and its value.
 * @param window The project window.
 * @return Nothing, or the reason when no item with the object name
 * appeared within the time for a property, an item has no such property,
 * the property holds no number, or the value was not reached within the
 * time for a property.
 */
std::expected<void, QString>
wait_for_property (const ItemPropertyTarget &target, QQuickWindow &window)
{
  const auto name = target.name.toUtf8 ();
  // Returns the problem of the first item that cannot hold the value
  const auto problem_of =
    [&] (const QList<QQuickItem *> &items) -> std::optional<QString> {
    for (const auto * item : items)
      {
        if (item->metaObject ()->indexOfProperty (name.constData ()) < 0)
          {
            return u"The item \"%1\" has no property \"%2\"."_s.arg (
              target.object_name, target.name);
          }
        bool           is_number{};
        const QVariant value = item->property (name.constData ());
        value.toDouble (&is_number);
        if (!is_number)
          {
            return u"The property \"%1\" of the item \"%2\" is not a number."_s
              .arg (target.name, target.object_name);
          }
      }
    return std::nullopt;
  };
  const auto reached = [&] (const QList<QQuickItem *> &items) {
    return !items.isEmpty ()
           && std::ranges::all_of (items, [&] (const QQuickItem * item) {
                return item->property (name.constData ()).toDouble ()
                       >= target.at_least;
              });
  };

  QEventLoop             loop;
  std::optional<QString> problem;
  const auto             check = [&] {
    const auto items = window.findChildren<QQuickItem *> (target.object_name);
    if (items.isEmpty ())
      return;
    problem = problem_of (items);
    if (problem || reached (items))
      loop.quit ();
  };
  auto after_frame =
    QObject::connect (&window, &QQuickWindow::afterAnimating, &loop, check);
  QTimer poll;
  poll.setInterval (std::chrono::milliseconds{ 1 });
  poll.setTimerType (Qt::PreciseTimer);
  QObject::connect (&poll, &QTimer::timeout, &loop, check);
  poll.start ();
  QTimer timeout;
  timeout.setSingleShot (true);
  timeout.setInterval (kPropertyTimeout);
  QObject::connect (&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
  timeout.start ();
  loop.exec ();
  QObject::disconnect (after_frame);
  if (problem)
    return std::unexpected (*problem);
  const auto items = window.findChildren<QQuickItem *> (target.object_name);
  if (items.isEmpty ())
    {
      return std::unexpected (
        u"The project window got no item with the object name \"%1\" "
        "within %2 ms."_s.arg (
          target.object_name, QString::number (kPropertyTimeout.count ())));
    }
  if (!reached (items))
    {
      return std::unexpected (
        u"The property \"%1\" of the item \"%2\" did not reach %3 within "
        "%4 ms."_s.arg (
          target.name, target.object_name, QString::number (target.at_least),
          QString::number (kPropertyTimeout.count ())));
    }
  return {};
}

/**
 * @brief Returns the project window that the engine of the application
 * loaded, or nullptr while the project is not loaded.
 *
 * @param engine The engine of the application.
 */
QQuickWindow *
find_project_window (QQmlApplicationEngine &engine)
{
  for (auto * root : engine.rootObjects ())
    {
      if (root->metaObject ()->indexOfProperty ("currentProjectWindow") < 0)
        continue;
      return QQmlProperty::read (root, u"currentProjectWindow"_s)
        .value<QQuickWindow *> ();
    }
  return nullptr;
}

/**
 * @brief Returns whether the chain of transient parents of @p candidate
 * leads to @p window.
 */
bool
lies_over (const QWindow &candidate, const QWindow &window)
{
  const QWindow * ancestor = candidate.transientParent ();
  while (ancestor != nullptr)
    {
      if (ancestor == &window)
        return true;
      ancestor = ancestor->transientParent ();
    }
  return false;
}

/**
 * @brief Returns the image of @p figure from the current frame of
 * @p window and of the frames of the windows that lie over it.
 *
 * @param window The project window.
 * @param figure The figure.
 * @return The image, or the reason when a window returned no image or the
 * figure names a part of the window that holds no pixel.
 */
std::expected<QImage, QString>
grab_figure (QQuickWindow &window, const FigureDefinition &figure)
{
  const QImage frame = window.grabWindow ();
  if (frame.isNull ())
    return std::unexpected (u"The project window returned no image."_s);
  std::vector<OverlayImage> overlays;
  for (auto * candidate : QGuiApplication::topLevelWindows ())
    {
      auto * popup = qobject_cast<QQuickWindow *> (candidate);
      if (popup == nullptr || popup == &window || !popup->isVisible ())
        continue;
      if (!lies_over (*popup, window))
        continue;
      const QImage image = popup->grabWindow ();
      if (image.isNull ())
        {
          return std::unexpected (
            u"The window \"%1\" over the project window returned no image."_s
              .arg (popup->title ()));
        }
      overlays.push_back (
        OverlayImage{
          .image = image,
          .position =
            popup->geometry ().topLeft () - window.geometry ().topLeft () });
    }
  return make_figure_image (frame, overlays, figure);
}

/**
 * @brief Moves the pointer of the screen to @p position of @p window.
 *
 * The mouse functions of Qt Test send their events to the window and
 * leave the pointer of the screen where it was. A popup that opens at the
 * pointer and the drag of an item use the pointer of the screen.
 *
 * @param window The project window.
 * @param position The position, in window coordinates.
 */
void
move_pointer (QQuickWindow &window, const QPoint &position)
{
  QCursor::setPos (window.mapToGlobal (position));
}

/**
 * @brief Moves the pointer of the screen and sends a move of the pointer
 * to @p position of @p window.
 *
 * @param window The project window.
 * @param position The position, in window coordinates.
 */
void
inject_move (QQuickWindow &window, const QPoint &position)
{
  move_pointer (window, position);
  QTest::mouseMove (&window, position);
}

/**
 * @brief Moves the pointer of the screen and sends a press of @p button
 * to @p position of @p window.
 *
 * @param window The project window.
 * @param button The button.
 * @param position The position, in window coordinates.
 */
void
inject_press (QQuickWindow &window, Qt::MouseButton button, const QPoint &position)
{
  move_pointer (window, position);
  QTest::mousePress (&window, button, Qt::NoModifier, position);
}

/**
 * @brief Moves the pointer of the screen and sends a release of @p button
 * to @p position of @p window.
 *
 * @param window The project window.
 * @param button The button.
 * @param position The position, in window coordinates.
 */
void
inject_release (
  QQuickWindow   &window,
  Qt::MouseButton button,
  const QPoint   &position)
{
  move_pointer (window, position);
  QTest::mouseRelease (&window, button, Qt::NoModifier, position);
}

/**
 * @brief Moves the pointer of the screen and sends a press and a release
 * of @p button to @p position of @p window.
 *
 * @param window The project window.
 * @param button The button.
 * @param position The position, in window coordinates.
 */
void
inject_click (QQuickWindow &window, Qt::MouseButton button, const QPoint &position)
{
  move_pointer (window, position);
  QTest::mouseClick (&window, button, Qt::NoModifier, position);
}

/**
 * @brief Counts the mouse moves that a window receives.
 *
 * The event loop of a drag takes the mouse events of the application, so
 * a move that the window does not receive shows that a drag runs.
 */
class MouseMoveCounter : public QObject
{
public:
  explicit MouseMoveCounter (QWindow &window) : window_ (window)
  {
    window.installEventFilter (this);
  }

  ~MouseMoveCounter () override { window_.removeEventFilter (this); }

  MouseMoveCounter (const MouseMoveCounter &) = delete;
  MouseMoveCounter &operator= (const MouseMoveCounter &) = delete;

  /** @brief The number of moves so far. */
  [[nodiscard]] int count () const { return count_; }

protected:
  bool eventFilter (QObject * watched, QEvent * event) override
  {
    if (event->type () == QEvent::MouseMove)
      ++count_;
    return QObject::eventFilter (watched, event);
  }

private:
  QWindow &window_;
  int      count_{};
};

/** @brief The parts of a held drag, in their order. */
enum class DragPhase
{
  /** @brief The pointer moves from the start position to the end
   * position. */
  Moving,
  /** @brief The pointer rests on the end position until the drag
   * runs. */
  WaitingForDrag,
  /** @brief The drag runs and the settle time passes. */
  Settling,
  /** @brief The window shows the frame that the image takes. */
  Rendering,
  /** @brief The drag is cancelled, and the button is released. */
  Releasing,
};

/**
 * @brief Runs the held drag of @p step on @p window and returns the image
 * of @p figure that the drag takes.
 *
 * The drag starts while the button stays pressed. Its event loop takes
 * the mouse events and the keys, so every action of the drag comes from a
 * timer: the timer also runs inside that loop. The drag is cancelled
 * after the image was taken, and the button is released.
 *
 * @param step The held drag.
 * @param window The project window.
 * @param figure The figure, for its settle time and its image.
 * @param frames The frame counter of the window.
 * @return The image, or the reason when the drag did not start within the
 * drag start time, the window showed no new frame, a loader did not end
 * in time, the step did not end in time, or the window returned no image.
 */
std::expected<QImage, QString>
hold_drag (
  const Step             &step,
  QQuickWindow           &window,
  const FigureDefinition &figure,
  const FrameCounter     &frames)
{
  const QString    drag_text = describe_step (step);
  const QPointF    start{ step.position };
  const QPointF    end{ step.end_position };
  MouseMoveCounter moves_received{ window };
  const auto *     engine = qmlEngine (&window);
  const auto       incubating = [&] {
    return engine == nullptr ? 0 : incubating_object_count (*engine);
  };

  QEventLoop loop;
  QTimer     tick;
  tick.setTimerType (Qt::PreciseTimer);
  tick.setInterval (kDragTick);
  QTimer timeout;
  timeout.setSingleShot (true);
  // The settle time runs once more when a loader ended after it
  const std::chrono::milliseconds timeout_time =
    kDragStartTimeout + 2 * figure.settle_time + kIncubationTimeout
    + kFrameTimeout + kDragEndMargin;
  timeout.setInterval (timeout_time);

  DragPhase      phase{ DragPhase::Moving };
  int            moves_done{};
  bool           drag_running{};
  QDeadlineTimer start_deadline{ kDragStartTimeout, Qt::PreciseTimer };
  QDeadlineTimer settle_until;
  bool           settle_again{};
  // Bounds the waits for the loaders of the drag together
  std::optional<QDeadlineTimer>                 incubation_deadline;
  QDeadlineTimer                                frame_deadline;
  int                                           frame_before{};
  std::optional<std::expected<QImage, QString>> outcome;

  // Ends the drag of the step and lets the event loop of the step return
  const auto release = [&] {
    inject_release (window, Qt::LeftButton, step.end_position);
    tick.stop ();
    loop.quit ();
  };
  // A drag that runs is cancelled by the Escape key. The event loop of
  // the drag ends when the current action returns, so the button is
  // released at the next tick
  const auto finish = [&] (std::expected<QImage, QString> result_of_drag) {
    outcome = std::move (result_of_drag);
    if (!drag_running)
      {
        release ();
        return;
      }
    phase = DragPhase::Releasing;
    QTest::keyClick (&window, Qt::Key_Escape);
  };
  QObject::connect (&timeout, &QTimer::timeout, &loop, [&] {
    finish (
      std::unexpected (u"The step \"%1\" did not end within %2 ms."_s.arg (
        drag_text, QString::number (timeout_time.count ()))));
  });
  QObject::connect (&tick, &QTimer::timeout, &loop, [&] {
    switch (phase)
      {
      case DragPhase::Moving:
        {
          const auto ratio = static_cast<qreal> (moves_done + 1) / kDragMoves;
          inject_move (window, (start + (end - start) * ratio).toPoint ());
          ++moves_done;
          if (moves_done == kDragMoves)
            phase = DragPhase::WaitingForDrag;
          return;
        }
      case DragPhase::WaitingForDrag:
        {
          if (start_deadline.hasExpired ())
            {
              finish (
                std::unexpected (
                  u"The drag of the step \"%1\" did not start within %2 ms "
                  "after its press."_s.arg (
                    drag_text, QString::number (kDragStartTimeout.count ()))));
              return;
            }
          // The event loop of the drag takes the move, so the window
          // does not receive it once the drag runs
          const int before = moves_received.count ();
          inject_move (window, step.end_position);
          if (moves_received.count () == before)
            {
              drag_running = true;
              settle_until =
                QDeadlineTimer{ figure.settle_time, Qt::PreciseTimer };
              phase = DragPhase::Settling;
            }
          return;
        }
      case DragPhase::Settling:
        if (settle_until.hasExpired ())
          {
            // A loader that creates an item after the settle time changes
            // the window, so the settle time runs again after the loader
            // ended
            if (incubating () > 0)
              {
                settle_again = true;
                if (!incubation_deadline)
                  incubation_deadline.emplace (
                    kIncubationTimeout, Qt::PreciseTimer);
                if (incubation_deadline->hasExpired ())
                  {
                    finish (
                      std::unexpected (make_incubation_message (
                        incubating (), u"the settle time of the drag"_s)));
                    return;
                  }
                return;
              }
            if (settle_again)
              {
                settle_again = false;
                settle_until =
                  QDeadlineTimer{ figure.settle_time, Qt::PreciseTimer };
                return;
              }
            close_tool_tips (window);
            frame_before = frames.count ();
            frame_deadline = QDeadlineTimer{ kFrameTimeout, Qt::PreciseTimer };
            window.update ();
            phase = DragPhase::Rendering;
          }
        return;
      case DragPhase::Rendering:
        if (frames.count () > frame_before)
          {
            finish (grab_figure (window, figure));
            return;
          }
        if (frame_deadline.hasExpired ())
          {
            finish (
              std::unexpected (make_no_frame_message (
                u"the drag of the step \"%1\""_s.arg (drag_text))));
          }
        return;
      case DragPhase::Releasing:
        release ();
        return;
      }
  });

  inject_press (window, Qt::LeftButton, step.position);
  timeout.start ();
  tick.start ();
  loop.exec ();
  tick.stop ();
  timeout.stop ();
  if (!outcome.has_value ())
    {
      // The event loop returned before the drag ended, so the button can
      // still be pressed
      inject_release (window, Qt::LeftButton, step.end_position);
      return std::unexpected (u"The step \"%1\" did not end within %2 ms."_s.arg (
        drag_text, QString::number (timeout_time.count ())));
    }
  return std::move (*outcome);
}

/**
 * @brief Runs @p step on @p window.
 *
 * @param step The action.
 * @param window The project window.
 * @param figure The figure, for a held drag.
 * @param frames The frame counter of the window, for a held drag.
 * @return The image that a held drag takes, or no image for every other
 * step. Or the reason when the step failed.
 */
std::expected<std::optional<QImage>, QString>
inject_step (
  const Step             &step,
  QQuickWindow           &window,
  const FigureDefinition &figure,
  const FrameCounter     &frames)
{
  switch (step.kind)
    {
    case Step::Kind::Click:
      inject_click (window, Qt::LeftButton, step.position);
      break;
    case Step::Kind::DoubleClick:
      // The delay keeps the two clicks of the double click inside the
      // double click interval of the platform
      move_pointer (window, step.position);
      QTest::mouseDClick (
        &window, Qt::LeftButton, Qt::NoModifier, step.position, 10);
      break;
    case Step::Kind::RightClick:
      inject_click (window, Qt::RightButton, step.position);
      break;
    case Step::Kind::Press:
      inject_press (window, Qt::LeftButton, step.position);
      break;
    case Step::Kind::Move:
      inject_move (window, step.position);
      break;
    case Step::Kind::Release:
      inject_release (window, Qt::LeftButton, step.position);
      break;
    case Step::Kind::Drag:
      {
        inject_press (window, Qt::LeftButton, step.position);
        const QPointF start{ step.position };
        const QPointF end{ step.end_position };
        for (const auto index : std::views::iota (1, kDragMoves + 1))
          {
            const auto ratio = static_cast<qreal> (index) / kDragMoves;
            inject_move (window, (start + (end - start) * ratio).toPoint ());
          }
        inject_release (window, Qt::LeftButton, step.end_position);
        break;
      }
    case Step::Kind::HoldDrag:
      return hold_drag (step, window, figure, frames);
    case Step::Kind::Key:
      for (
        const auto index :
        std::views::iota (0u, static_cast<uint> (step.key_sequence.count ())))
        {
          const auto combination = step.key_sequence[index];
          QTest::keyClick (
            &window, combination.key (), combination.keyboardModifiers ());
        }
      break;
    case Step::Kind::Wait:
      break;
    case Step::Kind::Notify:
      assert (step.notification.has_value ());
      if (
        const auto posted = post_notification (*step.notification, window);
        !posted)
        return std::unexpected (posted.error ());
      return std::nullopt;
    case Step::Kind::WaitFor:
      assert (step.target.has_value ());
      if (
        const auto reached = wait_for_property (*step.target, window); !reached)
        return std::unexpected (reached.error ());
      return std::nullopt;
    }
  return std::nullopt;
}

/**
 * @brief Runs the steps of @p figure on @p window.
 *
 * A wait step lets the event loop run for its time, and a waitFor step
 * waits for its property. Every other step is followed by a new frame of
 * the window. The steps end with a held drag, which takes the image of
 * the figure.
 *
 * @param figure The figure.
 * @param window The project window.
 * @param frames The frame counter of the window.
 * @return The image of a held drag, or no image when the steps hold no
 * held drag. Or the reason when a step failed or the window showed no
 * new frame after a step.
 */
std::expected<std::optional<QImage>, QString>
run_steps (
  const FigureDefinition &figure,
  QQuickWindow           &window,
  const FrameCounter     &frames)
{
  for (const auto &step : figure.steps)
    {
      if (step.kind == Step::Kind::Wait)
        {
          run_event_loop (step.wait_time);
          continue;
        }
      auto injected = inject_step (step, window, figure, frames);
      if (!injected)
        return std::unexpected (injected.error ());
      if (step.kind == Step::Kind::HoldDrag)
        return injected;
      if (step.kind == Step::Kind::WaitFor)
        continue;
      if (!render_new_frame (window, frames))
        {
          return std::unexpected (make_no_frame_message (
            u"the step \"%1\""_s.arg (describe_step (step))));
        }
    }
  return std::nullopt;
}

/**
 * @brief Returns whether the report of the end of a script tells that the
 * script ran to its end.
 *
 * @param report The report of the end of the script.
 * @param script_text The script, for a message.
 * @return Nothing, or the reason of the report when the script failed.
 */
std::expected<void, QString>
report_ended (
  const operations::OperationReport &report,
  const QString                     &script_text)
{
  if (!report.applied ())
    {
      return std::unexpected (u"The script %1 failed: %2"_s.arg (
        script_text, describe_error (report.message)));
    }
  return {};
}

/**
 * @brief Runs the script of @p figure against @p session and waits for its
 * end.
 *
 * A call that carries no job ends with its report.
 *
 * @param figure The figure.
 * @param session The session of the project.
 * @return Nothing, or the reason when the script cannot be read, does not
 * start, does not end in time, or fails.
 */
std::expected<void, QString>
run_script (
  const FigureDefinition         &figure,
  frontends::gui::ProjectSession &session)
{
  if (!figure.script)
    return {};
  const auto script_text = describe_path (*figure.script);
  const auto source = frontends::scripting::read_script_source (*figure.script);
  if (!source)
    {
      return std::unexpected (u"The script %1 was not read: %2"_s.arg (
        script_text, source.error ().to_qstring ()));
    }
  auto      &dispatcher = *session.operationDispatcher ();
  const auto report = dispatcher.invoke (
    operations::app_run_script_operation (),
    utils::Utf8String::from_utf8_encoded_string (*source),
    std::optional{ utils::Utf8String::from_path (figure.script->filename ()) });
  if (report.refused ())
    {
      return std::unexpected (u"The script %1 did not start: %2"_s.arg (
        script_text, describe_error (report.message)));
    }
  // A call that carries no job ends with its report
  if (!report.job.has_value ())
    return report_ended (report, script_text);

  std::optional<operations::OperationReport> ended_report;
  // The context lives on this stack, so the callback of the end runs only
  // while the report of the end is alive
  QObject context;
  operations::call_when_job_ends (
    dispatcher.environment ().jobs (), report.job->id, context,
    [&ended_report] (const operations::OperationReport &report_of_end) {
      ended_report = report_of_end;
    });
  const auto ended = wait_until (
    [&ended_report] { return ended_report.has_value (); }, kScriptTimeout);
  if (!ended)
    {
      return std::unexpected (u"The script %1 did not end within %2 ms."_s.arg (
        script_text, QString::number (kScriptTimeout.count ())));
    }
  return report_ended (*ended_report, script_text);
}

/**
 * @brief Creates the project of the run, puts it in the state of @p
 * figure, runs the steps and writes the image.
 *
 * @param app The application.
 * @param watcher The watcher of a refusal to create the project. It is
 * connected before the event loop of the application starts.
 * @param figure The figure.
 * @param request The run.
 * @return Nothing, or the reason when the project, the window, a frame, a
 * loader, a property, the script, a step, the grab or the image failed.
 */
std::expected<void, QString>
capture_in_application (
  frontends::gui::ZrythmApplication &app,
  const ProjectLoadWatcher          &watcher,
  const FigureDefinition            &figure,
  const FigureCaptureRequest        &request)
{
  QQuickWindow * window = nullptr;
  const auto     loaded = wait_until (
    [&] {
      if (!watcher.failure ().isEmpty ())
        return true;
      window = find_project_window (*app.get_qml_engine ());
      return window != nullptr
             && app.projectManager ()->activeSession () != nullptr;
    },
    kProjectLoadTimeout);
  if (!watcher.failure ().isEmpty ())
    {
      return std::unexpected (
        u"The project was not created: %1"_s.arg (watcher.failure ()));
    }
  if (!loaded)
    {
      return std::unexpected (
        u"The project window did not open within %1 ms."_s.arg (
          QString::number (kProjectLoadTimeout.count ())));
    }
  if (
    !window->isExposed ()
    && !QTest::qWaitForWindowExposed (
      window, QDeadlineTimer{ kWindowExposeTimeout, Qt::PreciseTimer }))
    {
      return std::unexpected (
        u"The project window was not exposed within %1 ms."_s.arg (
          QString::number (kWindowExposeTimeout.count ())));
    }

  FrameCounter frames{ *window };
  if (!render_new_frame (*window, frames))
    return std::unexpected (make_no_frame_message (u"its opening"_s));

  if (
    window->width () != figure.window_size.width ()
    || window->height () != figure.window_size.height ())
    {
      const QQmlProperty width{ window, u"width"_s };
      const QQmlProperty height{ window, u"height"_s };
      if (
        !width.write (figure.window_size.width ())
        || !height.write (figure.window_size.height ()))
        {
          return std::unexpected (
            u"The project window was not resized to %1x%2."_s
              .arg (figure.window_size.width ())
              .arg (figure.window_size.height ()));
        }
      if (!render_new_frame (*window, frames))
        return std::unexpected (make_no_frame_message (u"its resize"_s));
    }

  const QQmlEngine &engine = *app.get_qml_engine ();
  // A step can hit an item that a loader creates after the first frames
  if (
    const auto incubated = wait_for_incubation (engine, u"the window opened"_s);
    !incubated)
    {
      return std::unexpected (incubated.error ());
    }
  if (const auto written = apply_item_properties (*window, figure); !written)
    return std::unexpected (written.error ());

  if (
    const auto scripted =
      run_script (figure, *app.projectManager ()->activeSession ());
    !scripted)
    {
      return std::unexpected (scripted.error ());
    }
  // A step can hit an item that a loader creates after the script ran
  if (
    const auto incubated = wait_for_incubation (engine, u"the script ended"_s);
    !incubated)
    {
      return std::unexpected (incubated.error ());
    }
  auto stepped = run_steps (figure, *window, frames);
  if (!stepped)
    return std::unexpected (stepped.error ());
  QImage image;
  if (stepped->has_value ())
    {
      image = std::move (**stepped);
    }
  else
    {
      // The pointer rests on the control of the last step, so a tooltip
      // of that control opens when its delay ends. The tooltips are
      // closed before the settle time and once more before the image
      // is taken
      close_tool_tips (*window);
      // A loader that ends after the settle time changes the window, so
      // the settle time must come after its end
      if (const auto settled = settle_before_grab (figure, engine); !settled)
        return std::unexpected (settled.error ());
      close_tool_tips (*window);
      if (!render_new_frame (*window, frames))
        return std::unexpected (make_no_frame_message (u"the settle time"_s));
      auto grabbed = grab_figure (*window, figure);
      if (!grabbed)
        return std::unexpected (grabbed.error ());
      image = std::move (*grabbed);
    }
  if (
    const auto saved = test_helpers::save_image (image, request.output); !saved)
    return std::unexpected (saved.error ());
  return {};
}

/**
 * @brief Creates @p directory and the directories on the way to it.
 *
 * @return Nothing, or the reason when the directory was not created.
 */
std::expected<void, QString>
make_directory (const std::filesystem::path &directory)
{
  std::error_code error;
  std::filesystem::create_directories (directory, error);
  if (error)
    {
      return std::unexpected (u"The directory %1 was not created: %2"_s.arg (
        describe_path (directory), describe_error (error)));
    }
  return {};
}

/**
 * @brief Writes the settings of @p figure to the settings store of the
 * user data directory of @p directories.
 *
 * @return Nothing, or the reason when a directory was not created or a
 * setting was not written.
 */
std::expected<void, QString>
prepare_state (
  const FigureDefinition &figure,
  const StateDirectories &directories)
{
  if (const auto made = make_directory (directories.projects); !made)
    return std::unexpected (made.error ());
  auto user_directories =
    utils::UserDirectories::make_private (directories.user_data);
  if (!user_directories)
    {
      return std::unexpected (
        u"The user data directory %1 was not created: %2"_s.arg (
          describe_path (directories.user_data),
          user_directories.error ().to_qstring ()));
    }
  utils::AppSettings settings (
    user_directories->make_settings_backend (), *user_directories);
  if (const auto applied = apply_settings (settings, figure); !applied)
    return std::unexpected (applied.error ());
  return {};
}

/**
 * @brief The command line of the application of a run.
 *
 * The application reads its arguments from the array, so both live as
 * long as the application.
 */
class ApplicationArguments
{
public:
  ApplicationArguments (
    const std::filesystem::path &projects,
    const std::filesystem::path &user_data)
  {
    values_ = std::array<std::string, 6>{
      "zrythm-capture",  "--dummy",
      "--user-data-dir", utils::Utf8String::from_path (user_data).str (),
      "--new-project",   utils::Utf8String::from_path (projects).str (),
    };
    for (const auto index : std::views::iota (0uz, values_.size ()))
      {
        pointers_[index] = values_[index].data ();
      }
    pointers_.back () = nullptr;
  }

  // The pointers refer to the strings of this object, so it stays where it
  // is
  ApplicationArguments (const ApplicationArguments &) = delete;
  ApplicationArguments &operator= (const ApplicationArguments &) = delete;
  ApplicationArguments (ApplicationArguments &&) = delete;
  ApplicationArguments &operator= (ApplicationArguments &&) = delete;

  /** @brief The number of arguments, with the program name. */
  [[nodiscard]] int &argc () { return argc_; }

  /** @brief The arguments, with the program name at index 0 and a null
   * pointer after the last one. */
  char ** argv () { return pointers_.data (); }

private:
  std::array<std::string, 6> values_{};
  int                        argc_{ static_cast<int> (values_.size ()) };
  std::array<char *, 7>      pointers_{};
};

} // namespace

int
run_figure_capture (const FigureCaptureRequest &request)
{
  const auto directories = make_state_directories (request.state_dir);
  if (
    const auto pinned = pin_environment (directories, request.fontconfig_file);
    !pinned)
    {
      report_failure (pinned.error ());
      return EXIT_FAILURE;
    }
  const auto definition =
    load_figure_definition (request.definition_file, request.definitions_root);
  if (!definition)
    {
      report_failure (definition.error ());
      return EXIT_FAILURE;
    }
  if (const auto prepared = prepare_state (*definition, directories); !prepared)
    {
      report_failure (prepared.error ());
      return EXIT_FAILURE;
    }

  ApplicationArguments arguments{ directories.projects, directories.user_data };
  try
    {
      frontends::gui::ZrythmApplication app (
        arguments.argc (), arguments.argv ());
      // The caret of a text input blinks, so a capture would show one of
      // its two phases. A flash time of zero keeps the caret visible.
      QGuiApplication::styleHints ()->setCursorFlashTime (0);
      // The application creates the project from an event of its loop, so
      // the watcher must exist before the loop starts
      ProjectLoadWatcher watcher{ *app.projectManager () };
      // The capture runs in the main event loop of the application and
      // ends with the quit request of the application. The application
      // then tears itself down as it does when the user quits
      QString failure;
      QTimer::singleShot (
        std::chrono::milliseconds::zero (), &app,
        [&app, &watcher, &failure, &definition, &request] {
          if (
            const auto captured =
              capture_in_application (app, watcher, *definition, request);
            !captured)
            {
              failure = captured.error ();
            }
          app.quit_request () ();
        });
      const int status = app.exec ();
      if (!failure.isEmpty ())
        {
          report_failure (failure);
          return EXIT_FAILURE;
        }
      if (status != EXIT_SUCCESS)
        {
          report_failure (
            u"The application ended with the status %1."_s.arg (status));
          return EXIT_FAILURE;
        }
      return EXIT_SUCCESS;
    }
  catch (const std::exception &error)
    {
      report_failure (
        u"The application failed: %1"_s.arg (describe_error (error.what ())));
      return EXIT_FAILURE;
    }
}

} // namespace zrythm::capture
