// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#include "frontends/gui/backend/os_clipboard.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QMimeData>
#include <QTimer>

namespace zrythm::frontends::gui
{

utils::QObjectUniquePtr<services::Clipboard>
make_clipboard_bridged_to_os (QObject * parent)
{
  auto * os_clipboard = QGuiApplication::clipboard ();
  auto   clipboard = utils::make_qobject_unique<services::Clipboard> (
    services::Clipboard::TextSource{
      .read_text = [os_clipboard] () -> QString {
        // Reading the text transfers the whole payload from the
        // clipboard owner: probe first so non-text clipboards cost no
        // transfer
        const auto * mime = os_clipboard->mimeData ();
        if (mime == nullptr || !mime->hasText ())
          return {};
        return os_clipboard->text ();
      },
      .write_text =
        [os_clipboard] (const QString &text) { os_clipboard->setText (text); } },
    parent);

  // The window system's clipboard changes also for the clipboard's own
  // writes; the clipboard recognizes its own text and keeps its payload
  QObject::connect (
    os_clipboard, &QClipboard::dataChanged, clipboard.get (),
    &services::Clipboard::reload_from_text_source);

  // Adopt a payload that was copied before this instance started.
  // Deferred to the event loop: reading the text can run a nested event
  // loop, which must not run while the application is still constructing
  QTimer::singleShot (
    0, clipboard.get (), &services::Clipboard::reload_from_text_source);

  return clipboard;
}

} // namespace zrythm::frontends::gui
