#pragma once

#include <string>
#include <vector>

namespace winakase {

// The cameras Windows has, by name; none of them is turned on.
std::vector<std::wstring> webcams();
bool hasWebcam(); // the same, quickly

// winakase-shell --webcam <n|test> <x> <y> <width> <height> <small|medium|large>
// Omarchy's webcam overlay: a camera's picture, 8:9, above everything in the bottom right
// corner of a part of the screen (physical pixels), for a screen recording to take in. Says
// "ready" once there is a picture; a line on its input (small, medium, large, smaller,
// larger, reset) resizes it, the end of its input ends it. "test" is a drawing, no camera.
int webcamMain(int argc, wchar_t** argv);

} // namespace winakase
