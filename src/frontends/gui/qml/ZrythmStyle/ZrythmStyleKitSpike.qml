// SPDX-FileCopyrightText: © 2026 Alexandros Theodotou <alex@zrythm.org>
// SPDX-License-Identifier: LicenseRef-ZrythmLicense

// StyleKit style of the spike. It covers Label, Pane, Popup and Button,
// whose templates derive from the StyleKit controls. The values mirror the
// hand-written templates they replace.

pragma Singleton

import QtQuick
import Qt.labs.StyleKit
import ZrythmStyle

Style {
  id: root

  readonly property int animationEasingType: ZrythmTheme.animationEasingType
  readonly property real animationDuration: ZrythmTheme.animationDuration

  fonts.button: ZrythmTheme.buttonTextFont
  fonts.label: ZrythmTheme.normalTextFont

  label {
    // The fallback style pads every control by 5
    padding: 0
    text.color: palette.windowText
  }

  pane {
    padding: 12

    background {
      border.width: 0
      color: palette.window
      // The fallback style sizes the background of a pane to 200 x 200
      height: 0
      width: 0
    }
  }

  popup {
    padding: 12

    background {
      border.color: ZrythmTheme.backgroundAppendColor
      border.width: 1
      color: palette.button
      height: ZrythmTheme.buttonHeight
      radius: ZrythmTheme.textFieldRadius
      width: ZrythmTheme.buttonHeight

      shadow {
        blur: 3
        color: ZrythmTheme.shadowColor
        horizontalOffset: 2
        verticalOffset: 2
      }
    }
  }

  abstractButton {
    leftPadding: 6
    padding: 4
    rightPadding: 6
    spacing: 4
    text.color: palette.buttonText

    background {
      border.color: palette.highlight
      border.width: 0
      color: palette.button
      height: ZrythmTheme.buttonHeight
      radius: ZrythmTheme.buttonRadius
      width: ZrythmTheme.buttonHeight

      shadow {
        blur: 3
        color: ZrythmTheme.shadowColor
        horizontalOffset: 2
        verticalOffset: 2
      }
    }

    hovered {
      background.color: ZrythmTheme.getColorBlendedTowardsContrast(palette.button)
    }

    focused {
      background {
        border.width: 2
        color: ZrythmTheme.getColorBlendedTowardsContrast(palette.button)
      }
    }

    pressed {
      text.color: ZrythmTheme.getStrongerColor(palette.buttonText)

      background {
        border.width: 2
        color: ZrythmTheme.getStrongerColor(palette.button)
      }
    }

    checked {
      background.color: palette.accent
      text.color: ZrythmTheme.polarityTextColor(palette.accent)

      hovered {
        background.color: ZrythmTheme.getColorBlendedTowardsContrast(palette.accent)
        text.color: ZrythmTheme.polarityTextColor(palette.accent)
      }

      focused {
        text.color: ZrythmTheme.polarityTextColor(palette.accent)

        background {
          border.width: 2
          color: ZrythmTheme.getColorBlendedTowardsContrast(palette.accent)
        }
      }

      pressed {
        text.color: ZrythmTheme.getStrongerColor(ZrythmTheme.polarityTextColor(palette.accent))

        background {
          border.width: 2
          color: ZrythmTheme.getStrongerColor(palette.accent)
        }
      }
    }

    transition: Transition {
      StyleAnimation {
        animateBackgroundBorder: true
        animateBackgroundColors: true
        animateColors: true
        duration: root.animationDuration
        easing.type: root.animationEasingType
      }
    }
  }

  // A flat button shows its background only while hovered, pressed or
  // checked, and its text takes the window text color.
  flatButton {
    background.visible: false
    text.color: palette.windowText

    hovered {
      background.visible: true

      checked {
        background.visible: true
        text.color: ZrythmTheme.polarityTextColor(palette.accent)
      }
    }

    focused {
      text.color: palette.highlight

      checked {
        text.color: ZrythmTheme.polarityTextColor(palette.accent)
      }
    }

    pressed {
      background.visible: true
      text.color: ZrythmTheme.getStrongerColor(palette.buttonText)

      checked {
        background.visible: true
        text.color: ZrythmTheme.getStrongerColor(ZrythmTheme.polarityTextColor(palette.accent))
      }
    }

    checked {
      background.visible: true
      text.color: ZrythmTheme.polarityTextColor(palette.accent)
    }
  }

  // StyleKit's Button does not forward its highlighted state; Button.qml
  // applies this variation to highlighted buttons instead.
  StyleVariation {
    name: "emphasizedButton"

    button {
      background.color: root.palette.dark
      text.color: root.palette.brightText

      hovered {
        background.color: ZrythmTheme.getColorBlendedTowardsContrast(root.palette.dark)
        text.color: root.palette.brightText
      }

      pressed {
        background.color: ZrythmTheme.getStrongerColor(root.palette.dark)
        text.color: ZrythmTheme.getStrongerColor(root.palette.brightText)
      }
    }
  }
}
