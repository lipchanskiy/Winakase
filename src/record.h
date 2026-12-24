#pragma once

namespace winakase {

// winakase-shell --record <file> <thumbnail> <x> <y> <width> <height> [desktop] [microphone]
// Records a part of one monitor (physical pixels of the desktop) as an MP4, with Windows'
// own capture and encoders, until a line or the end of its input. A process of its own:
// whatever a video driver does, the shell stays up.
int recordMain(int argc, wchar_t** argv);

} // namespace winakase
