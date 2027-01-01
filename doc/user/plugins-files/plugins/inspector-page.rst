.. SPDX-FileCopyrightText: © 2019-2020, 2022, 2024, 2026, 2027 Alexandros Theodotou <alex@zrythm.org>
   SPDX-License-Identifier: GFDL-1.3-invariants-or-later
.. This is part of the Zrythm Manual.
   See the file index.rst for copying conditions.

.. _plugin-inspector-page:

Plugin Inspector
================

.. figure:: /_static/img/screenshot-pending.svg
   :align: center

   The Plugin Inspector: (1) the section Plugin Properties with the
   name, the category, the Enabled switch, the Show UI button and the
   Gain slider, (2) the section Parameters

The Plugin Inspector is a tab of the left panel and shows the plugin
that was selected last. A click on a slot in the Mixer shows the
plugin there and brings the tab to the front, and a click on a slot in
the Track Inspector shows the plugin there without switching the tab.
:guilabel:`Properties` in the menu of a slot does the same as the
click in the Mixer.

Plugin Properties
-----------------

The section :guilabel:`Plugin Properties` shows the name and the
category of the plugin. The switch :guilabel:`Enabled` bypasses the
plugin, and the button :guilabel:`Show UI` opens the window of the
plugin and reads :guilabel:`Hide UI` while it is open. The slider
:guilabel:`Gain` has no effect on the output of the plugin.

Parameters
----------

The section :guilabel:`Parameters` lists the parameters of the
plugin. VST3 and LV2 plugins group them as the plugin groups them,
and the parameters of a CLAP plugin are listed without groups. A
parameter is a switch, a :guilabel:`Trigger` button or a slider with
its value, depending on its type. A VST3 parameter that the plugin
marks as hidden is not listed, and the bypass and gain parameters of
the panel are not repeated. The list scrolls when it is longer than
its height.

The ports of a plugin and the connections between them are shown in
the :ref:`Modular panel <modular-panel>`.
