#pragma once

#include <QAbstractListModel>
#include <QDir>
#include <QString>

class DirectoryModel final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QString path READ path WRITE setPath NOTIFY pathChanged)
    Q_PROPERTY(QString errorString READ errorString NOTIFY errorStringChanged)

public:
    enum Role { NameRole = Qt::UserRole + 1, IsDirectoryRole, IsReadableRole };
    Q_ENUM(Role)

    explicit DirectoryModel(QObject *parent = nullptr);
    QString path() const;
    QString errorString() const;
    void setPath(const QString &path);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void pathChanged();
    void errorStringChanged();

private:
    struct Entry { QString name; bool directory; bool readable; };
    QString m_path;
    QString m_errorString;
    QList<Entry> m_entries;
};
