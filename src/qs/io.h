#pragma once

// Quickshell.Io: Process, StdioCollector, SplitParser, FileView.

#include <QFileSystemWatcher>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QQmlParserStatus>
#include <QVariant>

// Quickshell names Process properties `stdout` / `stderr`; the CRT defines both as macros.
#ifdef stdout
#undef stdout
#endif
#ifdef stderr
#undef stderr
#endif

namespace winakase::qs {

class DataStreamParser : public QObject {
  Q_OBJECT
public:
  using QObject::QObject;
  virtual void parseBytes(const QByteArray& bytes, bool streamEnded) = 0;
  virtual void reset() {}

signals:
  void read(const QString& data);
};

class StdioCollector : public DataStreamParser {
  Q_OBJECT
  Q_PROPERTY(QString text READ text NOTIFY dataChanged)
  Q_PROPERTY(QByteArray data READ data NOTIFY dataChanged)
  Q_PROPERTY(bool waitForEnd MEMBER mWaitForEnd NOTIFY waitForEndChanged)

public:
  using DataStreamParser::DataStreamParser;
  void parseBytes(const QByteArray& bytes, bool streamEnded) override;
  void reset() override { mBuffer.clear(); mData.clear(); }
  QString text() const { return QString::fromUtf8(mData); }
  QByteArray data() const { return mData; }

signals:
  void dataChanged();
  void waitForEndChanged();
  void streamFinished();

private:
  QByteArray mBuffer;
  QByteArray mData;
  bool mWaitForEnd = true;
};

class SplitParser : public DataStreamParser {
  Q_OBJECT
  Q_PROPERTY(QString splitMarker MEMBER mSplitMarker NOTIFY splitMarkerChanged)

public:
  using DataStreamParser::DataStreamParser;
  void parseBytes(const QByteArray& bytes, bool streamEnded) override;
  void reset() override { mBuffer.clear(); }

signals:
  void splitMarkerChanged();

private:
  QString mSplitMarker = QStringLiteral("\n");
  QByteArray mBuffer;
};

class Process : public QObject, public QQmlParserStatus {
  Q_OBJECT
  Q_INTERFACES(QQmlParserStatus)
  Q_PROPERTY(bool running READ isRunning WRITE setRunning NOTIFY runningChanged)
  Q_PROPERTY(QVariant processId READ processId NOTIFY processIdChanged)
  Q_PROPERTY(QStringList command MEMBER mCommand NOTIFY commandChanged)
  Q_PROPERTY(QString workingDirectory MEMBER mWorkingDirectory NOTIFY workingDirectoryChanged)
  Q_PROPERTY(QVariantHash environment MEMBER mEnvironment NOTIFY environmentChanged)
  Q_PROPERTY(bool clearEnvironment MEMBER mClearEnvironment NOTIFY environmentChanged)
  Q_PROPERTY(winakase::qs::DataStreamParser* stdout READ stdoutParser WRITE setStdoutParser NOTIFY stdoutParserChanged)
  Q_PROPERTY(winakase::qs::DataStreamParser* stderr READ stderrParser WRITE setStderrParser NOTIFY stderrParserChanged)
  Q_PROPERTY(bool stdinEnabled MEMBER mStdinEnabled NOTIFY stdinEnabledChanged)

public:
  explicit Process(QObject* parent = nullptr);
  ~Process() override;

  void classBegin() override {}
  void componentComplete() override;

  bool isRunning() const { return mRunning; }
  void setRunning(bool running);
  QVariant processId() const;
  DataStreamParser* stdoutParser() const { return mStdout; }
  void setStdoutParser(DataStreamParser* parser);
  DataStreamParser* stderrParser() const { return mStderr; }
  void setStderrParser(DataStreamParser* parser);

  Q_INVOKABLE void startDetached();
  Q_INVOKABLE void exec(const QVariant& context);
  Q_INVOKABLE void signal(qint32 signal);
  Q_INVOKABLE void write(const QString& data);
  Q_INVOKABLE void closeStdin();

signals:
  void started();
  void exited(qint32 exitCode, qint32 exitStatus);
  void runningChanged();
  void processIdChanged();
  void commandChanged();
  void workingDirectoryChanged();
  void environmentChanged();
  void stdoutParserChanged();
  void stderrParserChanged();
  void stdinEnabledChanged();

private:
  void start();
  void finish(int exitCode, int exitStatus);

  bool mComplete = false;
  bool mRunning = false;
  bool mIdleWatcher = false; // a watcher that doesn't exist here, kept "running"
  bool mClipboard = false;   // watches the clipboard while mIdleWatcher
  QStringList mCommand;
  QString mWorkingDirectory;
  QVariantHash mEnvironment;
  bool mClearEnvironment = false;
  bool mStdinEnabled = false;
  QPointer<DataStreamParser> mStdout;
  QPointer<DataStreamParser> mStderr;
  QProcess* mProcess = nullptr;
  bool mMapOutputPaths = false;
  bool mBashPaths = false; // the command ran in Git's bash
  QByteArray mapped(const QByteArray& bytes) const;
  QByteArray mStdoutBuffer;
};

class FileView : public QObject, public QQmlParserStatus {
  Q_OBJECT
  Q_INTERFACES(QQmlParserStatus)
  Q_PROPERTY(QString path READ path WRITE setPath NOTIFY pathChanged)
  Q_PROPERTY(bool preload MEMBER mPreload NOTIFY optionsChanged)
  Q_PROPERTY(bool blockLoading MEMBER mBlockLoading NOTIFY optionsChanged)
  Q_PROPERTY(bool blockAllReads MEMBER mBlockAllReads NOTIFY optionsChanged)
  Q_PROPERTY(bool blockWrites MEMBER mBlockWrites NOTIFY optionsChanged)
  Q_PROPERTY(bool atomicWrites MEMBER mAtomicWrites NOTIFY optionsChanged)
  Q_PROPERTY(bool printErrors MEMBER mPrintErrors NOTIFY optionsChanged)
  Q_PROPERTY(bool watchChanges READ watchChanges WRITE setWatchChanges NOTIFY optionsChanged)
  Q_PROPERTY(bool loaded READ isLoaded NOTIFY loadedChanged)
  Q_PROPERTY(QObject* adapter READ adapter WRITE setAdapter NOTIFY adapterChanged)
  Q_CLASSINFO("DefaultProperty", "adapter")
  // What text()/data() read in QML (stubs/Quickshell.Io/FileView.qml), as in Quickshell:
  // a property, so bindings that call text() re-evaluate when the file changes.
  Q_PROPERTY(QString __text READ text NOTIFY textChanged)
  Q_PROPERTY(QByteArray __data READ data NOTIFY dataChanged)

public:
  explicit FileView(QObject* parent = nullptr);

  void classBegin() override {}
  void componentComplete() override;

  QString path() const { return mPath; }
  void setPath(const QString& path);
  bool watchChanges() const { return mWatchChanges; }
  void setWatchChanges(bool watch);
  bool isLoaded() const { return mLoaded; }
  QObject* adapter() const { return mAdapter; }
  void setAdapter(QObject* adapter);

  QString text();
  QByteArray data();
  Q_INVOKABLE void reload();
  Q_INVOKABLE void setText(const QString& text);
  Q_INVOKABLE void setData(const QByteArray& data);
  Q_INVOKABLE void writeAdapter();
  Q_INVOKABLE bool waitForJob() { return true; }

signals:
  void pathChanged();
  void optionsChanged();
  void loadedChanged();
  void adapterChanged();
  void textChanged();
  void dataChanged();
  void loaded();
  void loadFailed(int error);
  void saved();
  void saveFailed(int error);
  void fileChanged();
  void adapterUpdated();

private slots:
  void adapterTouched();

private:
  bool mReadingAdapter = false;
  void load(bool notify);
  void readAdapter();
  void watchAdapter(QObject* object);
  void updateWatch();
  bool writeAllowed() const;

  bool mComplete = false;
  QString mPath;
  QByteArray mData;
  bool mLoaded = false;
  int mLoadRetries = 0;
  bool mPreload = true;
  bool mBlockLoading = false;
  bool mBlockAllReads = false;
  bool mBlockWrites = false;
  bool mAtomicWrites = true;
  bool mPrintErrors = true;
  bool mWatchChanges = false;
  QPointer<QObject> mAdapter;
  QFileSystemWatcher* mWatcher = nullptr;
};

// Where Process may really run things / FileView may write. Everything else is recorded.
void setSandbox(const QString& omarchyPath, const QString& home);

// QML sees POSIX-shaped absolute paths ("/C:/x"); Windows APIs need "C:/x".
QString nativePath(const QString& path);
QString posixPath(const QString& path);

} // namespace winakase::qs
