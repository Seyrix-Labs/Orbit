#include "filesystem/directory_model.h"

#include <QFileInfo>

DirectoryModel::DirectoryModel(QObject *parent) : QAbstractListModel(parent) {
    setPath(QDir::homePath());
}

QString DirectoryModel::path() const { return m_path; }
QString DirectoryModel::errorString() const { return m_errorString; }

void DirectoryModel::setPath(const QString &path) {
    const QFileInfo info(path);
    const QString cleanedPath = QDir::cleanPath(info.absoluteFilePath());
    QList<Entry> entries;
    QString error;
    if (!info.exists()) {
        error = QStringLiteral("Location does not exist");
    } else if (!info.isDir()) {
        error = QStringLiteral("Location is not a directory");
    } else if (!info.isReadable() || !info.isExecutable()) {
        error = QStringLiteral("Location is not accessible");
    } else {
        const QDir directory(cleanedPath);
        const QFileInfoList files = directory.entryInfoList(
            QDir::AllEntries | QDir::NoDotAndDotDot,
            QDir::DirsFirst | QDir::Name | QDir::IgnoreCase);
        for (const QFileInfo &file : files)
            entries.append({file.fileName(), file.isDir(), file.isReadable()});
    }

    const bool changedPath = m_path != cleanedPath;
    const bool changedError = m_errorString != error;
    beginResetModel();
    m_path = cleanedPath;
    m_errorString = error;
    m_entries = std::move(entries);
    endResetModel();
    if (changedPath) emit pathChanged();
    if (changedError) emit errorStringChanged();
}

int DirectoryModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_entries.size());
}

QVariant DirectoryModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_entries.size()) return {};
    const Entry &entry = m_entries.at(index.row());
    switch (role) {
    case NameRole: return entry.name;
    case IsDirectoryRole: return entry.directory;
    case IsReadableRole: return entry.readable;
    default: return {};
    }
}

QHash<int, QByteArray> DirectoryModel::roleNames() const {
    return {{NameRole, "name"}, {IsDirectoryRole, "isDirectory"}, {IsReadableRole, "isReadable"}};
}
