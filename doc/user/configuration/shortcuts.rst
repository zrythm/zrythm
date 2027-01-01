.. SPDX-FileCopyrightText: © 2021, 2024, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

Shortcuts
=========

Zrythm 1 opened a preview of its shortcuts with
:kbd:`Shift+Ctrl+?`. Zrythm 2 has no such window, and this page lists
every shortcut instead.

.. note::

   The shortcuts of the menus are those of Windows and GNU/Linux. On
   macOS, :kbd:`Ctrl` is the :kbd:`Cmd` key, Redo is
   :kbd:`Ctrl+Shift+Z`, Fullscreen is :kbd:`Ctrl+Cmd+F` and Preferences
   is :kbd:`Ctrl+,`. Each menu shows the shortcut of its entries next to
   them.

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Edit menu, open: (1) the entries, (2) the shortcut of each entry

The table lists the shortcuts by the place where they work. The menu
bar and its entries are described on the page :ref:`menus`, the tools
on the page :ref:`edit-tools`, the modifier keys of the timeline and of
the clip editors on the page :ref:`editing-modifiers`, the Modular
panel on the page :ref:`modular-panel`, and the toasts on the page
:ref:`notifications`.

.. list-table::
   :header-rows: 1
   :widths: 24 46 30

   * - Key
     - Action
     - Where
   * - :kbd:`Space`
     - Starts the playback, or pauses it while it runs.
     - Project window
   * - :kbd:`1` to :kbd:`6`
     - Selects the Select, Pencil, Scissors, Eraser, Ramp or Audition
       tool, in this order.
     - Project window
   * - :kbd:`Alt`, held
     - Switches to the Scissors tool while it is held.
     - Timeline and clip editors
   * - :kbd:`Ctrl+S`
     - :guilabel:`Save`: saves the project.
     - File menu
   * - :kbd:`Ctrl+Shift+S`
     - :guilabel:`Save As…`: saves the project under a new name or in
       a new folder.
     - File menu
   * - :kbd:`Ctrl+O`
     - :guilabel:`Open…`: opens another project.
     - File menu
   * - :kbd:`Ctrl+Z`
     - :guilabel:`Undo`: takes back the last change.
     - Edit menu
   * - :kbd:`Ctrl+Shift+Z` or :kbd:`Ctrl+Y`
     - :guilabel:`Redo`: applies the last change that was taken back.
     - Edit menu
   * - :kbd:`Ctrl+X`
     - :guilabel:`Cut`: cuts the selection of the view that has the
       keyboard focus.
     - Edit menu
   * - :kbd:`Ctrl+C`
     - :guilabel:`Copy`: copies the selection of the focused view.
     - Edit menu
   * - :kbd:`Ctrl+V`
     - :guilabel:`Paste`: pastes the clipboard into the focused view.
     - Edit menu
   * - :kbd:`Ctrl+D`
     - :guilabel:`Duplicate`: duplicates the selection of the focused
       view.
     - Edit menu
   * - :kbd:`Delete`
     - :guilabel:`Delete`: deletes the selection of the focused view.
     - Edit menu
   * - :kbd:`Ctrl+Shift+,` on KDE
     - :guilabel:`Preferences…`: opens the Preferences dialog. The
       entry has no shortcut on Windows and on GNOME.
     - Edit menu
   * - :kbd:`F11`
     - :guilabel:`Fullscreen`: switches between a full screen window
       and a normal window.
     - View menu
   * - :kbd:`Shift`, held
     - Suspends the snapping to the grid.
     - Timeline and clip editors
   * - :kbd:`Shift` with a click
     - Adds the object to the selection.
     - Timeline and clip editors
   * - :kbd:`Ctrl` with a click
     - Adds the object to the selection, or removes it from there.
     - Timeline and clip editors
   * - :kbd:`Ctrl` with a drag
     - Copies the dragged objects. With the Pencil tool, paints a row
       of objects.
     - Timeline and clip editors
   * - :kbd:`Shift+M`
     - Mutes the selected objects, or unmutes them.
     - Timeline and clip editors
   * - :kbd:`Ctrl` with the mouse wheel
     - Zooms the view horizontally.
     - Timeline and clip editors
   * - Middle mouse button, dragged
     - Pans the view.
     - Timeline and clip editors
   * - :kbd:`Shift` with a drag
     - Drags with a tenth of the usual step.
     - Knobs, faders, send amounts and transport readouts
   * - :kbd:`Ctrl` with the mouse wheel
     - Changes the value with the fine step.
     - Knobs, faders, send amounts and transport readouts
   * - :kbd:`Up` and :kbd:`Down`
     - Moves through the list.
     - Plugin Browser, preset browser
   * - :kbd:`Enter`
     - Takes the current entry.
     - Preset browser
   * - :kbd:`Tab`
     - Moves from the search field to the list of groups.
     - Preset browser
   * - :kbd:`Right`
     - Moves from the list of groups back to the search field.
     - Preset browser
   * - :kbd:`Esc`
     - Closes the pop-up.
     - Preset browser
   * - Arrow keys
     - Move between the colors.
     - Color picker
   * - :kbd:`Enter` or :kbd:`Space`
     - Takes the current color.
     - Color picker
   * - :kbd:`Esc`
     - Restores the previous text and leaves the field.
     - The name of a track that is being edited
   * - :kbd:`F`
     - Fits the content into the view.
     - Modular panel
   * - :kbd:`Delete`
     - Deletes the selected connection, unless it is automatic or
       locked.
     - Modular panel
   * - :kbd:`Esc`
     - Cancels a connection that is being drawn and clears the
       selection.
     - Modular panel
   * - :kbd:`Enter` or :kbd:`Space`
     - Clicks the focused port or connection.
     - Modular panel
   * - :kbd:`Enter`
     - Activates the default button.
     - Dialogs
   * - :kbd:`Esc`
     - Dismisses the newest toast.
     - Project window
   * - :kbd:`Esc`
     - Clears the search, and closes the dialog when the search is
       empty.
     - Preferences dialog
   * - :kbd:`Down`
     - Moves from the search field to the first result.
     - Preferences dialog
   * - :kbd:`Enter`
     - Opens the current search result.
     - Preferences dialog
   * - :kbd:`Ctrl+A`
     - Selects the whole license text.
     - About dialog, on the license pages
   * - :kbd:`Ctrl+C`
     - Copies the selected license text.
     - About dialog, on the license pages

Custom Shortcuts
----------------

.. not-available::

   Zrythm 1 had no custom shortcuts either; its manual announced them
   for Zrythm 2. Every shortcut is fixed in the program, and no setting
   changes a key. The manual of Zrythm 1 describes the page at
   https://manual.zrythm.org/en/stable/configuration/shortcuts.html.
