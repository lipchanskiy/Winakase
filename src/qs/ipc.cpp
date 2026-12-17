#include "ipc.h"

#include <QList>
#include <QMetaMethod>

namespace winakase::qs {

namespace {
QList<IpcHandler*> gHandlers;
}

IpcHandler::IpcHandler(QObject* parent) : QObject(parent) { gHandlers << this; }

IpcHandler::~IpcHandler() { gHandlers.removeAll(this); }

void IpcHandler::setTarget(const QString& target) {
  if (target == mTarget) return;
  mTarget = target;
  emit targetChanged();
}

void IpcHandler::setEnabled(bool enabled) {
  if (enabled == mEnabled) return;
  mEnabled = enabled;
  emit enabledChanged();
}

bool IpcHandler::call(const QString& target, const QString& function) {
  const QByteArray name = function.toUtf8();
  for (IpcHandler* handler : std::as_const(gHandlers)) {
    if (!handler->mEnabled || handler->mTarget != target) continue;
    const QMetaObject* meta = handler->metaObject();
    for (int i = meta->methodOffset(); i < meta->methodCount(); ++i) {
      const QMetaMethod method = meta->method(i);
      if (method.name() != name || method.parameterCount() != 0) continue;
      // The function's answer (a string for `qs ipc call` to print) has no reader here.
      if (method.returnMetaType().isValid() && method.returnMetaType().id() != QMetaType::Void) {
        QVariant answer(method.returnMetaType());
        method.invoke(handler, Qt::DirectConnection, QGenericReturnArgument(method.typeName(), answer.data()));
      } else {
        method.invoke(handler, Qt::DirectConnection);
      }
      return true;
    }
  }
  return false;
}

} // namespace winakase::qs
