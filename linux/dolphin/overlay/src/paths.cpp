#include "paths.h"

#include <QDir>
#include <QUrl>
#include <cerrno>
#include <cstring>
#include <sys/stat.h>

QString controlSocketPath(const QProcessEnvironment &env, uint uid) {
    QString runtimeDir = env.value(QStringLiteral("XDG_RUNTIME_DIR"));
    if (!runtimeDir.isEmpty()) {
        if (runtimeDir.endsWith(QLatin1Char('/'))) runtimeDir.chop(1);  // like path.join: no "//"
        return runtimeDir + QStringLiteral("/protondrive/control.sock");
    }
    QString tmp = QStringLiteral("/tmp");
    for (const char *name : {"TMPDIR", "TMP", "TEMP"}) {
        const QString value = env.value(QString::fromLatin1(name));
        if (!value.isEmpty()) {
            tmp = value;
            break;
        }
    }
    if (tmp.endsWith(QLatin1Char('/'))) tmp.chop(1);  // "/" alone becomes "", so the path starts with one slash
    return tmp + QStringLiteral("/protondrive-%1/control.sock").arg(uid);
}

QString socketFolderProblem(const QString &folder, uint uid) {
    struct stat st {};
    if (::lstat(QFile::encodeName(folder).constData(), &st) != 0) {
        return QStringLiteral("Can't check the Proton Drive control socket's folder %1 (%2); not connecting to it")
            .arg(folder, QString::fromLocal8Bit(strerror(errno)));
    }
    if (!S_ISDIR(st.st_mode) || st.st_uid != uid || (st.st_mode & 077) != 0) {
        return QStringLiteral("The Proton Drive control socket's folder %1 isn't private to you (owner %2, mode %3); not connecting to it")
            .arg(folder)
            .arg(st.st_uid)
            .arg(st.st_mode & 07777, 0, 8);
    }
    return {};
}

std::optional<ParentAndName> splitInDrive(const QString &syncDir, const QString &path) {
    if (syncDir.isEmpty() || !QDir::isAbsolutePath(syncDir) || !QDir::isAbsolutePath(path)) return std::nullopt;
    const QString root = QDir::cleanPath(syncDir);
    const QString clean = QDir::cleanPath(path);
    const QString prefix = root.endsWith(QLatin1Char('/')) ? root : root + QLatin1Char('/');
    if (clean == root || !clean.startsWith(prefix)) return std::nullopt;
    const int slash = clean.lastIndexOf(QLatin1Char('/'));
    QString parent = clean.left(slash);
    if (parent.isEmpty()) parent = QStringLiteral("/");
    return ParentAndName{parent, clean.mid(slash + 1)};
}

QByteArray statesQuery(const QString &folder) {
    return QByteArray("/fm/states?path=") + QUrl::toPercentEncoding(folder, "/");
}
