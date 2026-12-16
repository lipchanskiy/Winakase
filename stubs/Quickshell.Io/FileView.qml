import Quickshell.Io

// Quickshell's own split (src/io/FileView.qml): text() and data() are QML functions
// over the C++ __text/__data properties, so a binding that calls them tracks the file.
FileViewInternal {
  function text(): string {
    return this.__text
  }

  function data(): var {
    return this.__data
  }
}
