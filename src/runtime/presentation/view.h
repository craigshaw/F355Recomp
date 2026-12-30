// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <numeric>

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

// Use the same client area at startup, on a view change and in the launcher.
// Scale in whole aspect-ratio units and reserve space for the window frame.
struct Size { int width, height; };
constexpr Size windowSize(Size logical, float scale, Size work) {
    const int units = std::gcd(logical.width, logical.height);
    const int w = logical.width / units, h = logical.height / units;
    const int desired = int(units * scale);
    const int limit = (std::min)((work.width - 48) / w, (work.height - 96) / h);
    const int count = limit > 0 ? (std::min)(desired, limit) : desired;
    return {w * count, h * count};
}
} // namespace f355::presentation
