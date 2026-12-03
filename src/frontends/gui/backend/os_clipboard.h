// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

#pragma once

#include "utils/qt.h"

#include "services/clipboard.h"

class QObject;

namespace zrythm::frontends::gui
{

/**
 * @brief Creates a clipboard whose text source is the clipboard of the
 * window system.
 *
 * The clipboard publishes each payload there and adopts a valid payload
 * that arrives there. The first read of the window system's clipboard
 * runs on the next pass of the event loop.
 *
 * @param parent The parent object.
 */
utils::QObjectUniquePtr<services::Clipboard>
make_clipboard_bridged_to_os (QObject * parent);

} // namespace zrythm::frontends::gui
