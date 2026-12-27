#pragma once

#include <thread>

namespace winakase {

// A small window that says why nothing else is there yet, for as long as this lives: the
// first start after an installation or an update puts some thousand files in place.
class UnpackingNotice {
public:
  UnpackingNotice();
  ~UnpackingNotice();
  UnpackingNotice(const UnpackingNotice&) = delete;
  UnpackingNotice& operator=(const UnpackingNotice&) = delete;

private:
  std::thread thread_;
  unsigned long id_ = 0;
};

} // namespace winakase
