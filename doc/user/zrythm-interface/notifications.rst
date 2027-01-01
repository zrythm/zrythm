.. SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _notifications:

Notifications
=============

.. figure:: /_static/img/interface-toasts.png
   :align: center

   Two toasts at the top right corner of the project window: an
   information toast and a warning toast that counted three repeats

When Zrythm has something to report, it does so in a toast at the top
right corner of the project window. A toast is a short message with an
icon for its kind, a title and a line or two of detail, and it goes away
on its own after a while: information and success after 5 seconds,
warnings after 10 and errors after 30. Hovering over a toast keeps it on
the screen. Up to three toasts are visible at once, further ones wait in
line, and a message that repeats is counted in its toast, as in ``×3``,
instead of piling up. Errors of the kind critical open a dialog instead
of a toast, which closes when it is confirmed.

.. figure:: /_static/img/interface-toast-and-badge.png
   :align: center

   A toast with its close button, and the bell button of the toolbar with
   a badge that counts two unread messages

To dismiss a toast, click it or its close button; :kbd:`Esc` dismisses
the topmost toast. Either marks the message as read. A toast that
disappears on its own does not, and that is what the badge on the bell
button at the right end of the toolbar is for: it counts the unread
warnings and errors, in the error color if an error is among them and in
the warning color otherwise.

.. figure:: /_static/img/interface-notification-history.png
   :align: center

   The notification history, opened from the bell button

A click on the bell opens the history of the last messages, newest
first, each row with its kind, title, time and detail. Opening the
history marks everything in it as read, and :guilabel:`Clear All`
empties it.
