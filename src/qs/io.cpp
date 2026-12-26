#include "io.h"

#include "clipboard.h"

#include <windows.h>

#include "commands.h"
#include "plugins.h"
#include "log.h"

#include <QJSValue>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaMethod>
#include <QQmlProperty>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTimer>

namespace winakase::qs {
namespace {

QString gOmarchyPath;
QString gHome;

// Commands really run as processes: Windows implementations (see commands.h).
// Everything else is recorded and answered with 127.
bool resolveAllowed(const QStringList& command, QString& program, QStringList& args) {
  if (command.isEmpty()) return false;
  const QString name = command.first().section(QLatin1Char('/'), -1);
  // Windows ships curl (the weather's source): the same tool, run as it is.
  if (name == QLatin1String("curl")) {
    wchar_t system[MAX_PATH];
    GetSystemDirectoryW(system, MAX_PATH);
    program = QString::fromWCharArray(system) + QStringLiteral("\\curl.exe");
    args = command.mid(1);
    return QFileInfo::exists(program);
  }
  return resolveScript(command, program, args);
}

bool isUnder(const QString& path, const QString& root) {
  return !root.isEmpty() && QDir::cleanPath(path).startsWith(QDir::cleanPath(root) + QLatin1Char('/'), Qt::CaseInsensitive);
}

} // namespace

void setSandbox(const QString& omarchyPath, const QString& home) {
  gOmarchyPath = nativePath(omarchyPath);
  gHome = nativePath(home);
}

QString nativePath(const QString& path) {
  if (path.size() >= 3 && path.at(0) == QLatin1Char('/') && path.at(1).isLetter() && path.at(2) == QLatin1Char(':')) {
    return path.mid(1);
  }
  return path;
}

QString posixPath(const QString& path) {
  if (path.size() >= 2 && path.at(0).isLetter() && path.at(1) == QLatin1Char(':')) return QLatin1Char('/') + path;
  return path;
}

// --- parsers ---

void StdioCollector::parseBytes(const QByteArray& bytes, bool streamEnded) {
  if (mWaitForEnd) {
    mBuffer += bytes;
    if (!streamEnded) return;
    mData = mBuffer;
    mBuffer.clear();
    emit dataChanged();
  } else if (!bytes.isEmpty()) {
    mData += bytes;
    emit dataChanged();
  }
  if (streamEnded) emit streamFinished();
}

void SplitParser::parseBytes(const QByteArray& bytes, bool streamEnded) {
  mBuffer += bytes;
  const QByteArray marker = mSplitMarker.toUtf8();
  if (!marker.isEmpty()) {
    qsizetype at;
    while ((at = mBuffer.indexOf(marker)) != -1) {
      emit read(QString::fromUtf8(mBuffer.left(at)));
      mBuffer.remove(0, at + marker.size());
    }
  }
  if (streamEnded && !mBuffer.isEmpty()) {
    emit read(QString::fromUtf8(mBuffer));
    mBuffer.clear();
  }
}

// --- Process ---

Process::Process(QObject* parent): QObject(parent) {}

Process::~Process() {
  if (mProcess) {
    mProcess->disconnect(this);
    mProcess->kill();
    mProcess->waitForFinished(500);
  }
}

void Process::componentComplete() {
  mComplete = true;
  if (mRunning && !mProcess) start();
}

QVariant Process::processId() const {
  if (!mProcess || mProcess->processId() == 0) return {};
  return QVariant::fromValue(qint64(mProcess->processId()));
}

void Process::setStdoutParser(DataStreamParser* parser) {
  if (parser == mStdout) return;
  mStdout = parser;
  emit stdoutParserChanged();
}

void Process::setStderrParser(DataStreamParser* parser) {
  if (parser == mStderr) return;
  mStderr = parser;
  emit stderrParserChanged();
}

// A Linux event watcher (inotifywait -m, dbus-monitor, pactl subscribe, wl-paste
// --watch, ...) that doesn't exist here. Ending at once, as a missing command does,
// had Omarchy restart it thousands of times a session; it stays running instead and
// reports nothing, which is what a watcher on a quiet system does.
static bool isEventWatcher(const QStringList& command) {
  static const QRegularExpression watcher(QStringLiteral(
      R"re(\binotifywait\b[^\n]*\s(-m|--monitor)\b|\bdbus-monitor\b|\bpactl\s+subscribe\b|\bwl-paste\b[^\n]*--watch\b|)re"
      R"re(\budevadm\s+monitor\b|\bbusctl\s+monitor\b|\bgdbus\s+monitor\b|\bnmcli\s+monitor\b|\bip\s+monitor\b|\bsocat\b[^\n]*\.socket2\.sock)re"));
  // A script that only ends a watcher isn't one.
  static const QRegularExpression ending(QStringLiteral(R"re(\bp?kill\b[^\n]*)re"));
  return watcher.match(command.join(QLatin1Char(' ')).remove(ending)).hasMatch();
}

void Process::setRunning(bool running) {
  if (running == mRunning) return;
  if (running) {
    mRunning = true;
    emit runningChanged();
    if (mComplete) start();
  } else if (mProcess) {
    mProcess->kill();
  } else {
    mIdleWatcher = false;
    mRunning = false;
    emit runningChanged();
  }
}

void Process::exec(const QVariant& context) {
  if (context.typeId() == QMetaType::QVariantMap) {
    const auto map = context.toMap();
    if (map.contains(QStringLiteral("command"))) mCommand = map.value(QStringLiteral("command")).toStringList();
    if (map.contains(QStringLiteral("workingDirectory"))) mWorkingDirectory = map.value(QStringLiteral("workingDirectory")).toString();
  } else {
    mCommand = context.toStringList();
  }
  emit commandChanged();
  if (mProcess) mProcess->kill();
  if (mIdleWatcher) setRunning(false);
  setRunning(true);
}

// Files as the shell names them, /C:/Users/me, whatever the program called them.
QByteArray Process::mapped(const QByteArray& bytes) const {
  static const QRegularExpression drivePath(QStringLiteral("(^|[\\s:=\"'])([A-Za-z]:/)"), QRegularExpression::MultilineOption);
  QString out = QString::fromUtf8(bytes).replace(drivePath, QStringLiteral("\\1/\\2"));
  if (mBashPaths) {
    // Git's bash says /c/Users where the shell says /C:/Users.
    static const QRegularExpression bashPath(QStringLiteral("(^|[\\s:=\"'])/([a-z])/"), QRegularExpression::MultilineOption);
    for (qsizetype at = 0;;) {
      const auto m = bashPath.match(out, at);
      if (!m.hasMatch()) break;
      out.replace(m.capturedStart(2), 1, m.captured(2).toUpper() + QLatin1Char(':'));
      at = m.capturedEnd(2) + 1;
    }
  }
  return out.toUtf8();
}

void Process::start() {
  if (mStdout) mStdout->reset();
  if (mStderr) mStderr->reset();

  // Omarchy's clipboard/capture.sh on its own: what is on the clipboard now.
  if (mCommand.size() == 1 && mCommand.first().endsWith(QLatin1String("/plugins/clipboard/capture.sh"))) {
    QTimer::singleShot(0, this, [this] {
      if (!mRunning) return;
      emit started();
      QByteArray text;
      clipboard::current(this, [&text](const QByteArray& line) { text = line; });
      if (mStdout) mStdout->parseBytes(text, true);
      finish(0, 0);
    });
    return;
  }

  const auto verdict = plugins::judge(this, mCommand);
  BuiltinResult builtin;
  if (verdict != plugins::Verdict::Stopped && runBuiltin(mCommand, builtin)) {
    recordCommand(QStringLiteral("builtin"), mCommand);
    QTimer::singleShot(0, this, [this, builtin] {
      if (!mRunning) return;
      emit started();
      if (mStdout) mStdout->parseBytes(builtin.out, true);
      if (mStderr) mStderr->parseBytes(builtin.err, true);
      finish(builtin.exitCode, 0);
    });
    return;
  }

  QString program;
  QStringList args;
  const bool allowed = verdict != plugins::Verdict::Stopped &&
                       (resolveAllowed(mCommand, program, args) || (verdict == plugins::Verdict::Any && resolveAny(mCommand, program, args)));
  if (isEventWatcher(mCommand) || !allowed) {
    recordCommand(QStringLiteral("dry-run"), mCommand);
    if (isEventWatcher(mCommand)) {
      QTimer::singleShot(0, this, [this] {
        if (!mRunning) return;
        mIdleWatcher = true;
        emit started();
      });
      // The clipboard's is real. A plugin of the user's has no business there unasked.
      const qsizetype type = mCommand.indexOf(QStringLiteral("--type"));
      if (mCommand.contains(QStringLiteral("wl-paste")) && type >= 0 && !mClipboard && (verdict == plugins::Verdict::Any || plugins::caller(this).isEmpty())) {
        mClipboard = true;
        clipboard::watch(this, mCommand.value(type + 1), [this](const QByteArray& line) {
          if (mIdleWatcher && mStdout) mStdout->parseBytes(line + '\n', false);
        });
      }
      return;
    }
    // Behave like a command that isn't installed, asynchronously, as a real process would.
    QTimer::singleShot(0, this, [this] {
      if (!mRunning) return;
      emit started();
      if (mStdout) mStdout->parseBytes({}, true);
      if (mStderr) mStderr->parseBytes({}, true);
      finish(127, 0);
    });
    return;
  }

  recordCommand(QStringLiteral("run"), mCommand);
  // Output may carry native paths; deliver it whole, mapped back to POSIX shape.
  mMapOutputPaths = true;
  mBashPaths = program.endsWith(QLatin1String("/winakase.exe"));
  mStdoutBuffer.clear();
  mProcess = new QProcess(this);
  mProcess->setProgram(program);
  mProcess->setArguments(args);
  if (!mWorkingDirectory.isEmpty()) mProcess->setWorkingDirectory(nativePath(mWorkingDirectory));
  QProcessEnvironment env = mClearEnvironment ? QProcessEnvironment() : QProcessEnvironment::systemEnvironment();
  for (auto it = mEnvironment.cbegin(); it != mEnvironment.cend(); ++it) {
    if (it.value().isNull()) env.remove(it.key());
    else env.insert(it.key(), it.value().toString());
  }
  mProcess->setProcessEnvironment(env);

  connect(mProcess, &QProcess::started, this, [this] {
    emit started();
    emit processIdChanged();
  });
  connect(mProcess, &QProcess::readyReadStandardOutput, this, [this] {
    mStdoutBuffer += mProcess->readAllStandardOutput();
    // A program that keeps talking is heard line by line.
    const qsizetype end = std::max(mStdoutBuffer.lastIndexOf('\n'), mStdoutBuffer.lastIndexOf('\0')) + 1;
    if (!end) return;
    const QByteArray lines = mapped(mStdoutBuffer.left(end));
    mStdoutBuffer.remove(0, end);
    if (mStdout) mStdout->parseBytes(lines, false);
  });
  connect(mProcess, &QProcess::readyReadStandardError, this, [this] {
    const QByteArray bytes = mProcess->readAllStandardError();
    if (mStderr) mStderr->parseBytes(bytes, false);
  });
  connect(mProcess, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
    mStdoutBuffer += mProcess->readAllStandardOutput();
    const QByteArray out = mapped(mStdoutBuffer);
    mStdoutBuffer.clear();
    if (qEnvironmentVariableIsSet("WINAKASE_DEBUG_PROCESS"))
      qInfo("debug process: %s exit %d, %d bytes out", qPrintable(mCommand.value(0)), code, int(out.size()));
    if (mStdout) mStdout->parseBytes(out, true);
    if (mStderr) mStderr->parseBytes(mProcess->readAllStandardError(), true);
    mProcess->deleteLater();
    mProcess = nullptr;
    finish(code, status == QProcess::NormalExit ? 0 : 1);
  });
  connect(mProcess, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
    if (error != QProcess::FailedToStart) return;
    qWarning("Process failed to start: %s", qPrintable(mCommand.join(QLatin1Char(' '))));
    mProcess->deleteLater();
    mProcess = nullptr;
    finish(127, 1);
  });
  mProcess->start();
}

void Process::finish(int exitCode, int exitStatus) {
  // Quickshell reports `running` false by the time `exited` fires, so handlers can restart.
  mRunning = false;
  emit exited(exitCode, exitStatus);
  emit runningChanged();
  emit processIdChanged();
}

void Process::startDetached() {
  const auto verdict = plugins::judge(this, mCommand);
  if (verdict == plugins::Verdict::Stopped) {
    recordCommand(QStringLiteral("dry-run"), mCommand);
    return;
  }
  launchDetached(mCommand, verdict == plugins::Verdict::Any);
}

void Process::signal(qint32 signal) {
  if (mProcess && (signal == 9 || signal == 15)) mProcess->kill();
}

void Process::write(const QString& data) {
  if (mProcess && mStdinEnabled) mProcess->write(data.toUtf8());
}

void Process::closeStdin() {
  if (mProcess) mProcess->closeWriteChannel();
}

// --- FileView ---

FileView::FileView(QObject* parent): QObject(parent) {}

void FileView::componentComplete() {
  mComplete = true;
  updateWatch();
  if (mPreload && !mPath.isEmpty()) load(true);
}

void FileView::setPath(const QString& path) {
  if (path == mPath) return;
  mPath = path;
  mLoaded = false;
  mData.clear();
  emit pathChanged();
  if (!mComplete) return;
  updateWatch();
  if (mPreload && !mPath.isEmpty()) load(true);
}

void FileView::setWatchChanges(bool watch) {
  if (watch == mWatchChanges) return;
  mWatchChanges = watch;
  emit optionsChanged();
  if (mComplete) updateWatch();
}

void FileView::load(bool notify) {
  QFile file(nativePath(mPath));
  // Other Linux paths (/run, /etc, ...) resolve to nothing on Windows and simply fail.
  QByteArray linux;
  if (mPath.startsWith(QLatin1String("/proc/")) || mPath.startsWith(QLatin1String("/sys/")) || mPath == QLatin1String("/etc/hostname")) {
    linux = plugins::linuxFile(mPath);
    mLoadRetries = 5; // nothing to wait for
  }
  const bool ok = !linux.isNull() || (!mPath.isEmpty() && file.open(QIODevice::ReadOnly));
  if (!ok && notify && !mPath.isEmpty() && mLoadRetries < 5) {
    // Windows replaces a file in steps another reader can land between: briefly absent,
    // or open in the writer with no sharing. Quickshell on Linux never sees either (rename
    // is atomic there), so a reload keeps the old text and looks again shortly instead of
    // reporting a failure that the plugin would show as an empty record.
    mLoadRetries++;
    QTimer::singleShot(40 * mLoadRetries, this, [this] { load(true); });
    return;
  }
  mLoadRetries = 0;
  if (ok) {
    mData = linux.isNull() ? file.readAll() : linux;
    mLoaded = true;
  } else {
    mData.clear();
    mLoaded = false;
  }
  if (!notify) return;

  auto emitResult = [this, ok] {
    emit loadedChanged();
    if (ok) {
      readAdapter();
      emit textChanged();
      emit dataChanged();
      emit loaded();
    } else {
      if (mPrintErrors) qInfo("FileView: cannot read %s", qPrintable(mPath));
      emit loadFailed(1);
    }
  };
  if (mBlockLoading) emitResult();
  else QTimer::singleShot(0, this, emitResult);
}

QString FileView::text() {
  if (!mLoaded && !mPath.isEmpty()) load(false);
  return QString::fromUtf8(mData);
}

QByteArray FileView::data() {
  if (!mLoaded && !mPath.isEmpty()) load(false);
  return mData;
}

void FileView::reload() { load(true); }

bool FileView::writeAllowed() const { return isUnder(nativePath(mPath), gHome); }

void FileView::setText(const QString& text) { setData(text.toUtf8()); }

void FileView::setData(const QByteArray& data) {
  if (mBlockWrites) return;
  if (!writeAllowed() || !plugins::mayWrite(this, mPath)) {
    recordCommand(QStringLiteral("write-denied"), {QStringLiteral("FileView.setText"), mPath});
    QTimer::singleShot(0, this, [this] { emit saveFailed(2); });
    return;
  }
  QDir().mkpath(QFileInfo(nativePath(mPath)).absolutePath());
  QSaveFile file(nativePath(mPath));
  bool ok = file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
  if (ok) {
    mData = data;
    mLoaded = true;
    emit textChanged();
    emit dataChanged();
  }
  QTimer::singleShot(0, this, [this, ok] { ok ? emit saved() : emit saveFailed(1); });
}

// JsonAdapter: its properties are the file's keys, a JsonObject's in it an object's.
static QList<QMetaProperty> adapterProperties(const QObject* object) {
  QList<QMetaProperty> found;
  for (int i = QObject::staticMetaObject.propertyCount(); i < object->metaObject()->propertyCount(); i++) found << object->metaObject()->property(i);
  return found;
}

static QObject* inner(const QObject* object, const QMetaProperty& property) {
  return property.metaType().flags() & QMetaType::PointerToQObject ? property.read(object).value<QObject*>() : nullptr;
}

static void fill(QObject* object, const QJsonObject& json) {
  for (const QMetaProperty& property : adapterProperties(object)) {
    const auto value = json.constFind(QString::fromLatin1(property.name()));
    if (value == json.constEnd()) continue;
    if (QObject* nested = inner(object, property)) fill(nested, value->toObject());
    else QQmlProperty::write(object, QString::fromLatin1(property.name()), value->toVariant());
  }
}

static QJsonObject collect(const QObject* object) {
  QJsonObject json;
  for (const QMetaProperty& property : adapterProperties(object)) {
    if (const QObject* nested = inner(object, property)) {
      json[QLatin1String(property.name())] = collect(nested);
      continue;
    }
    QVariant value = property.read(object);
    if (value.metaType() == QMetaType::fromType<QJSValue>()) value = value.value<QJSValue>().toVariant();
    if (value.metaType() != QMetaType::fromType<QVariantList>() && value.canConvert<QVariantList>() && value.typeId() != QMetaType::QString && value.typeId() != QMetaType::QByteArray)
      value = value.toList();
    json[QLatin1String(property.name())] = QJsonValue::fromVariant(value);
  }
  return json;
}

void FileView::setAdapter(QObject* adapter) {
  if (adapter == mAdapter) return;
  if (mAdapter) mAdapter->disconnect(this);
  mAdapter = adapter;
  watchAdapter(adapter);
  if (mLoaded) readAdapter();
  emit adapterChanged();
}

void FileView::watchAdapter(QObject* object) {
  if (!object) return;
  static const QMetaMethod changed = staticMetaObject.method(staticMetaObject.indexOfSlot("adapterTouched()"));
  for (const QMetaProperty& property : adapterProperties(object)) {
    if (property.hasNotifySignal()) connect(object, property.notifySignal(), this, changed);
    if (QObject* nested = inner(object, property)) watchAdapter(nested);
  }
}

void FileView::adapterTouched() {
  if (!mReadingAdapter) emit adapterUpdated();
}

void FileView::readAdapter() {
  if (!mAdapter) return;
  const QJsonDocument json = QJsonDocument::fromJson(mData);
  if (!json.isObject()) return;
  mReadingAdapter = true;
  fill(mAdapter, json.object());
  mReadingAdapter = false;
}

void FileView::writeAdapter() {
  if (mAdapter) setData(QJsonDocument(collect(mAdapter)).toJson());
}

void FileView::updateWatch() {
  if (mWatcher) {
    delete mWatcher;
    mWatcher = nullptr;
  }
  if (!mWatchChanges || mPath.isEmpty()) return;
  const QFileInfo info(nativePath(mPath));
  if (!info.absoluteDir().exists()) return;

  mWatcher = new QFileSystemWatcher(this);
  mWatcher->addPath(info.absolutePath());
  if (info.exists()) mWatcher->addPath(info.absoluteFilePath());
  auto changed = [this] {
    // Re-arm on the file: editors replace files, which drops the watch.
    const QFileInfo now(nativePath(mPath));
    if (now.exists() && !mWatcher->files().contains(now.absoluteFilePath())) mWatcher->addPath(now.absoluteFilePath());
    // The file as this view last wrote or read it: its own save, not a change. Reloading
    // on it rebuilt whatever the text feeds (the bar from shell.json, closing an open
    // panel each time it saved a setting).
    if (mLoaded && now.exists() && now.size() == mData.size()) {
      QFile file(now.absoluteFilePath());
      if (file.open(QIODevice::ReadOnly) && file.readAll() == mData) return;
    }
    emit fileChanged();
  };
  connect(mWatcher, &QFileSystemWatcher::fileChanged, this, changed);
  connect(mWatcher, &QFileSystemWatcher::directoryChanged, this, [this, changed](const QString&) {
    const QFileInfo now(nativePath(mPath));
    const bool exists = now.exists();
    const bool watched = mWatcher->files().contains(now.absoluteFilePath());
    if (exists != watched) changed();
  });
}

} // namespace winakase::qs
