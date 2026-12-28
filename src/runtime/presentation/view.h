// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace f355::presentation {
// These values are also the Widescreen setting in existing installations.
enum class View { original = 0, wide = 1, superwide = 2 };

// F10 writes the request with the worker stopped. Only the game thread
// updates the camera at scanout and publishes the observed view to DX11.
inline View requestedView = View::wide;
inline View appliedView = View::wide;
inline int cameraCheckHeight = 0;

// Round to the nearest even width for the DX11 main render target.
constexpr int renderWidth(View view, int height) {
    const int units = view == View::superwide ? 32 : view == View::wide ? 16 : 12;
    return 2 * ((height * units + 9) / 18);
}

// Fit the driving image inside the client area. Keep the selected scale
// as a ceiling and ignore empty sizes during a window transition.
constexpr int fittedSuperwideHeight(int selected, int width, int height) {
    const int fromWidth = int(width * 9LL / 32);
    if (fromWidth <= 0 || height <= 0) return selected;
    const int visible = fromWidth < height ? fromWidth : height;
    return visible < selected ? visible : selected;
}

// Match SDL's initial 32:9 client area, including space for window borders.
// The launcher uses the same calculation for its windowed preview.
struct Size { int width, height; };
constexpr Size superwideWindow(Size desired, Size work) {
    int units = desired.width / 32;
    if ((work.width-48)/32 < units) units = (work.width-48)/32;
    if ((work.height-96)/9 < units) units = (work.height-96)/9;
    return units > 0 ? Size{32*units,9*units} : desired;
}
} // namespace f355::presentation
