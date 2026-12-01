#pragma once
#include <QByteArray>
#include <QProcessEnvironment>
#include <QString>
#include <optional>

// The daemon's control socket, by the rule of its defaultControlSocketPath(): $XDG_RUNTIME_DIR/protondrive/control.sock,
// else <tmpdir>/protondrive-<uid>/control.sock with tmpdir as Node's os.tmpdir() finds it.
QString controlSocketPath(const QProcessEnvironment &env, uint uid);

// Why the folder holding the control socket can't be trusted, or an empty string if it can. It must be a real folder
// (a symlink is refused: lstat), the user's own, and closed to group and others. A missing one is a problem too: there is
// nothing to connect to.
QString socketFolderProblem(const QString &folder, uint uid);

struct ParentAndName {
    QString parent;
    QString name;
};

// Splits a path inside the sync folder into its folder and name, with ".." and "." resolved lexically (no symlinks).
// Nothing for a relative path, the sync folder itself, or a path outside it.
std::optional<ParentAndName> splitInDrive(const QString &syncDir, const QString &path);

// The /fm/states request target for a folder: the path percent-encoded except for "/" and unreserved characters.
QByteArray statesQuery(const QString &folder);
