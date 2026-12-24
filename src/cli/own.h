#pragma once

#include <string>
#include <vector>

namespace winakase::own {

using Strings = std::vector<std::wstring>;

// One of kOwnCommands with its arguments; `data` is Winakase's folder.
int run(const Strings& command, const std::wstring& data);

int speedTest(const Strings& args); // speedtest.cpp
int diskTest(const Strings& args);
int linuxTool(const std::string& name, const Strings& args); // tools.cpp

// The rows of a QR code (qr.cpp): byte mode, error correction L. `mask` -1 picks the best.
std::vector<std::vector<bool>> qrCode(const std::string& text, int mask = -1);

std::string utf8(const std::wstring& text);
void print(const std::string& text);
int fail(const std::string& why, int code = 1);

} // namespace winakase::own
