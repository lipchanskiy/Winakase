#include "bridge.h"

#include "bridge_protocol.h"
#include "qs/commands.h"

#include <QCoreApplication>
#include <QMetaObject>

#include <sddl.h>

#include <thread>

namespace winakase {
namespace {

bool readAll(HANDLE pipe, char* at, DWORD size) {
  while (size) {
    DWORD got = 0;
    if (!ReadFile(pipe, at, size, &got, nullptr) || !got) return false;
    at += got;
    size -= got;
  }
  return true;
}

void answer(HANDLE pipe) {
  DWORD size = 0, written = 0;
  if (!readAll(pipe, reinterpret_cast<char*>(&size), sizeof(size)) || !size || size > bridge::kMaxRequest) return;
  QByteArray request(qsizetype(size), Qt::Uninitialized);
  if (!readAll(pipe, request.data(), size) || !request.endsWith('\0')) return;
  request.chop(1);
  QStringList command;
  for (const QByteArray& arg : request.split('\0')) command << QString::fromUtf8(arg);

  qs::BuiltinResult result;
  // The window manager and QML live on the GUI thread.
  QMetaObject::invokeMethod(QCoreApplication::instance(), [&] {
    if (qs::runBuiltin(command, result)) return;
    result.exitCode = 127;
    result.err = command.first().toUtf8() + ": not something the shell answers\n";
  }, Qt::BlockingQueuedConnection);

  const bridge::Reply reply{result.exitCode, DWORD(result.out.size()), DWORD(result.err.size())};
  WriteFile(pipe, &reply, sizeof(reply), &written, nullptr);
  if (reply.outSize) WriteFile(pipe, result.out.constData(), reply.outSize, &written, nullptr);
  if (reply.errSize) WriteFile(pipe, result.err.constData(), reply.errSize, &written, nullptr);
  FlushFileBuffers(pipe);
}

} // namespace

void startBridge() {
  std::thread([] {
    // The owner alone: other users of this computer have no business here.
    SECURITY_ATTRIBUTES security{sizeof(security)};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;GA;;;OW)", SDDL_REVISION_1, &security.lpSecurityDescriptor, nullptr)) return;
    DWORD first = FILE_FLAG_FIRST_PIPE_INSTANCE; // not a pipe another program made in our name
    for (;;) {
      HANDLE pipe = CreateNamedPipeW(bridge::pipeName().c_str(), PIPE_ACCESS_DUPLEX | first,
                                     PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, PIPE_UNLIMITED_INSTANCES,
                                     64 * 1024, 64 * 1024, 0, &security);
      if (pipe == INVALID_HANDLE_VALUE) {
        qWarning("bridge: no pipe (%lu); the command line can't reach the shell", GetLastError());
        return;
      }
      first = 0;
      if (!ConnectNamedPipe(pipe, nullptr) && GetLastError() != ERROR_PIPE_CONNECTED) {
        CloseHandle(pipe);
        continue;
      }
      // One thread per client: a stuck one holds up nobody else.
      std::thread([pipe] {
        answer(pipe);
        DisconnectNamedPipe(pipe);
        CloseHandle(pipe);
      }).detach();
    }
  }).detach();
}

} // namespace winakase
