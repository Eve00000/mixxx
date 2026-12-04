#pragma once

class QWidget;

namespace glwidgetrestart {

// Refreshes the OpenGL windows of the spinnies and VU meters inside the widget
// (only the visible ones). They can stay blank (white) after the layout of the
// skin changed.
void refreshGlWidgets(QWidget* pRoot);

// The same, after a delay: the widgets must have been shown and laid out first
void refreshGlWidgetsLater(QWidget* pRoot, int delayMs = 300);

// Workaround for spinnies and VU meters that stay blank after a layout change of
// the skin: hide the mixer and the spinnies for a moment, then show them again
// (the same as switching them off and on in the skin settings). Only one cycle
// runs at a time.
void cycleSkinVisibility(int hideAfterMs = 400, int showAfterMs = 900);

} // namespace glwidgetrestart
