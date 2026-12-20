#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QDateTime>
#include <QTimer>
#include <QThreadPool>
#include <QStringList>
#include <atomic>
#include <memory>

class DirectoryModel final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QString path READ path WRITE setPath NOTIFY pathChanged)
    Q_PROPERTY(QString requestedPath READ requestedPath NOTIFY requestedPathChanged)
    Q_PROPERTY(QString errorString READ errorString NOTIFY errorStringChanged)
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(bool showHidden READ showHidden WRITE setShowHidden NOTIFY showHiddenChanged)
    Q_PROPERTY(bool directoriesFirst READ directoriesFirst WRITE setDirectoriesFirst NOTIFY sortChanged)
    Q_PROPERTY(QString sortField READ sortField WRITE setSortField NOTIFY sortChanged)
    Q_PROPERTY(bool ascending READ ascending WRITE setAscending NOTIFY sortChanged)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)

public:
    enum Role { NameRole = Qt::UserRole + 1, PathRole, NativeNameRole, NativePathRole, IsDirectoryRole, IsFileRole,
                IsSymlinkRole, IsBrokenSymlinkRole, IsReadableRole, IsWritableRole, IsExecutableRole,
                SizeRole, ModifiedRole, IsHiddenRole, IsSpecialRole, IconKeyRole };
    Q_ENUM(Role)
    explicit DirectoryModel(QObject *parent = nullptr);
    ~DirectoryModel() override;
    QString path() const; QString requestedPath() const; QString errorString() const; QString state() const;
    bool showHidden() const; bool directoriesFirst() const; QString sortField() const; bool ascending() const; QString filter() const;
    Q_INVOKABLE void setPath(const QString &path); Q_INVOKABLE void enter(int row);
    Q_INVOKABLE void back(); Q_INVOKABLE void forward(); Q_INVOKABLE void parentDirectory(); Q_INVOKABLE void home(); Q_INVOKABLE void refresh();
    Q_INVOKABLE QStringList breadcrumbs() const;
    void setShowHidden(bool); void setDirectoriesFirst(bool); void setSortField(const QString &); void setAscending(bool); void setFilter(const QString &);
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &, int role) const override;
    QHash<int, QByteArray> roleNames() const override;
signals:
    void pathChanged(); void requestedPathChanged(); void errorStringChanged(); void stateChanged();
    void showHiddenChanged(); void sortChanged(); void filterChanged();
private:
    struct Entry { QByteArray nativeName, nativePath; QString name; QString path; bool directory=false, file=false, symlink=false, broken=false;
        bool readable=false, writable=false, executable=false, hidden=false, special=false; qint64 size=0; QDateTime modified; QString icon; };
    void request(const QString &, int historyAction, const QByteArray &nativePath = {}); void rebuildVisible(); void installWatch(const QByteArray &);
    void commitPath(const QString &, const QByteArray &, int historyAction);
    void appendBatch(QList<Entry>, const QString &, const QByteArray &, int historyAction, bool first);
    QString m_path, m_requestedPath, m_error, m_state=QStringLiteral("loading"), m_sortField=QStringLiteral("name"), m_filter;
    QByteArray m_nativePath;
    bool m_showHidden=false, m_directoriesFirst=true, m_ascending=true, m_refreshPending=false;
    QList<Entry> m_entries, m_visible; QStringList m_history; QList<QByteArray> m_nativeHistory; int m_historyIndex=-1;
    QThreadPool m_pool; std::shared_ptr<std::atomic_bool> m_cancel; quint64 m_generation=0;
    std::shared_ptr<std::atomic_bool> m_viewCancel; quint64 m_viewGeneration=0;
    int m_inotify=-1, m_watch=-1; QByteArray m_watchPath; QTimer *m_watchTimer=nullptr;
};
