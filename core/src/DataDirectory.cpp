#include "DataDirectory.h"

#include <QDir>
#include <QStandardPaths>

namespace QtLLM {

static QString& customDataDirectory()
{
    static QString dir;
    return dir;
}

void setDataDirectory(const QString& path)
{
    customDataDirectory() = path.isEmpty() ? QString() : QDir(path).absolutePath(); // absolute: a later cwd change must not move it
}

QString dataDirectory()
{
    const QString& dir = customDataDirectory();
    if (!dir.isEmpty())
        return dir;
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
           + QStringLiteral("/QtLLM");
}

} // namespace QtLLM
