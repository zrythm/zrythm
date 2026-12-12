// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

pragma ComponentBehavior: Bound

import QtQuick
import QtTest
import Zrythm

TestCase {
  id: test

  name: "PreferencesPluginsPage"
  height: 600
  visible: true
  when: windowShown
  width: 600

  Component {
    id: pageComponent

    PreferencesPluginsPage {
      appSettings: testAppSettings
      height: 500
      width: 500
    }
  }

  SignalSpy {
    id: scanFinishedSpy

    signalName: "scanFinished"
  }

  function cleanup() {
    testUtils.releasePluginScan();
    if (testPluginManager !== null)
      tryVerify(() => !testPluginManager.scanning);
    testUtils.setPluginScanFail(false);
    testUtils.restoreEnvironmentVariable("ZRYTHM_SKIP_PLUGIN_SCAN");
  }

  function test_rescan_button_disabled_without_plugin_manager() {
    const page = createTemporaryObject(pageComponent, test);
    verify(page);
    const button = findChild(page, "rescanAllPluginsButton");
    verify(button);
    verify(!button.enabled);
    const statusLabel = findChild(page, "rescanStatusLabel");
    verify(statusLabel);
    verify(!statusLabel.visible);
  }

  function test_rescan_button_triggers_full_rescan() {
    verify(testPluginManager !== null);
    const page = createTemporaryObject(pageComponent, test, {
      "pluginManager": testPluginManager
    });
    verify(page);
    const button = findChild(page, "rescanAllPluginsButton");
    verify(button);
    verify(button.enabled);
    const statusLabel = findChild(page, "rescanStatusLabel");
    verify(statusLabel);
    verify(!statusLabel.visible);

    scanFinishedSpy.target = testPluginManager;
    scanFinishedSpy.clear();
    testUtils.saveEnvironmentVariable("ZRYTHM_SKIP_PLUGIN_SCAN");
    testUtils.unsetEnvironmentVariable("ZRYTHM_SKIP_PLUGIN_SCAN");

    // First fail an incremental scan so the test plugin is blacklisted.
    testUtils.setPluginScanFail(true);
    testPluginManager.beginScan();
    tryCompare(scanFinishedSpy, "count", 1);
    const countAfterFailedScan = testUtils.pluginScanCount();

    // Next incremental scan skips the blacklisted plugin.
    scanFinishedSpy.clear();
    testUtils.setPluginScanFail(false);
    testPluginManager.beginScan();
    tryCompare(scanFinishedSpy, "count", 1);
    compare(testUtils.pluginScanCount(), countAfterFailedScan);

    // Clicking Rescan All clears the blacklist and scans while updating the UI.
    scanFinishedSpy.clear();
    testUtils.pauseNextPluginScan();
    button.clicked();
    tryVerify(() => testPluginManager.scanning);
    verify(!button.enabled);
    compare(button.text, "Scanning…");
    verify(statusLabel.visible);
    tryVerify(() => statusLabel.text.includes("qml_test.vst3"));

    testUtils.releasePluginScan();
    tryCompare(scanFinishedSpy, "count", 1);
    tryVerify(() => !testPluginManager.scanning);
    verify(button.enabled);
    compare(button.text, "Rescan All");
    verify(!statusLabel.visible);
    compare(testUtils.pluginScanCount(), countAfterFailedScan + 1);
  }
}
