#include "filesystem/directory_model.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>
#include <fcntl.h>
#include <sys/stat.h>
#include <QThread>
#include <unistd.h>

class DirectoryModelTest final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { qRegisterMetaType<QAbstractItemModel::LayoutChangeHint>(); }
    void listsDirectoryEntries() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QVERIFY(QDir(directory.path()).mkdir(QStringLiteral("folder")));
        QFile file(directory.filePath(QStringLiteral("note.txt")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();

        DirectoryModel model;
        model.setPath(directory.path());
        QTRY_COMPARE_WITH_TIMEOUT(model.state(), QStringLiteral("ready"), 5000);
        QCOMPARE(model.rowCount(), 2);
        QCOMPARE(model.data(model.index(0), DirectoryModel::NameRole).toString(), QStringLiteral("folder"));
        QVERIFY(model.data(model.index(0), DirectoryModel::IsDirectoryRole).toBool());
        QCOMPARE(model.data(model.index(0), DirectoryModel::PathRole).toString(),directory.filePath(QStringLiteral("folder")));
        QVERIFY(model.data(model.index(1), DirectoryModel::IsFileRole).toBool());
        QVERIFY(model.data(model.index(1), DirectoryModel::IsReadableRole).toBool());
        QCOMPARE(model.data(model.index(1), DirectoryModel::IconKeyRole).toString(),QStringLiteral("file-text"));
        QCOMPARE(model.errorString(), QString());
    }

    void rejectsMissingAndNonDirectoryPaths() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        DirectoryModel model;
        model.setPath(directory.filePath(QStringLiteral("missing")));
        QTRY_COMPARE_WITH_TIMEOUT(model.state(), QStringLiteral("error"), 5000);
        QVERIFY(!model.errorString().isEmpty());

        QFile file(directory.filePath(QStringLiteral("file")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        model.setPath(file.fileName());
        QTRY_COMPARE_WITH_TIMEOUT(model.state(), QStringLiteral("error"), 5000);
        QVERIFY(!model.errorString().isEmpty());
    }

    void handlesUnreadableDirectory() {
        QTemporaryDir parent;
        QVERIFY(parent.isValid());
        const QString path = parent.filePath(QStringLiteral("closed"));
        QVERIFY(QDir().mkdir(path));
        QVERIFY(QFile::setPermissions(path, QFileDevice::WriteOwner | QFileDevice::ExeOwner));

        DirectoryModel model;
        model.setPath(path);
        QTRY_COMPARE_WITH_TIMEOUT(model.state(), QStringLiteral("error"), 5000);

        QVERIFY(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
        model.setPath(path);
        QTRY_COMPARE_WITH_TIMEOUT(model.state(), QStringLiteral("ready"), 5000);

        QVERIFY(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                           QFileDevice::ExeOwner));
    }

    void staleResultsAndFiltering() {
        QTemporaryDir root;
        QVERIFY(root.isValid());
        const QString first=root.filePath(QStringLiteral("first"));
        const QString second=root.filePath(QStringLiteral("second"));
        const QString stale=root.filePath(QStringLiteral("stale"));
        QVERIFY(QDir().mkdir(first)); QVERIFY(QDir().mkdir(second)); QVERIFY(QDir().mkdir(stale));
        QFile a(QDir(first).filePath(QStringLiteral("alpha.txt"))); QVERIFY(a.open(QIODevice::WriteOnly)); a.close();
        QFile b(QDir(second).filePath(QStringLiteral("beta.txt"))); QVERIFY(b.open(QIODevice::WriteOnly)); b.close();
        QFile c(QDir(stale).filePath(QStringLiteral("wrong.txt"))); QVERIFY(c.open(QIODevice::WriteOnly)); c.close();
        DirectoryModel model; QSignalSpy changed(&model,&DirectoryModel::pathChanged);
        model.setPath(first);QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);
        model.setPath(stale);model.setPath(second);
        QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);
        QCOMPARE(model.path(),second); QCOMPARE(model.rowCount(),1);
        QCOMPARE(model.data(model.index(0),DirectoryModel::NameRole).toString(),QStringLiteral("beta.txt"));
        model.back();QTRY_COMPARE_WITH_TIMEOUT(model.path(),first,5000);QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);
        model.forward();QTRY_COMPARE_WITH_TIMEOUT(model.path(),second,5000);QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);
        model.setPath(root.filePath(QStringLiteral("missing")));QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("error"),5000);QCOMPARE(model.path(),second);
        model.setFilter(QStringLiteral("no-match")); QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(),0,5000);
        model.setFilter(QString()); QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(),1,5000);
        model.setPath(QStringLiteral("../first"));QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);QCOMPARE(model.path(),first);
        QCOMPARE(changed.count(),5);
    }

    void largeDirectoryAndHiddenEntries() {
        QTemporaryDir root; QVERIFY(root.isValid());
        for(int i=0;i<1000;++i){QFile f(root.filePath(QStringLiteral("item-%1").arg(i,4,10,QLatin1Char('0'))));QVERIFY(f.open(QIODevice::WriteOnly));f.close();}
        QFile hidden(root.filePath(QStringLiteral(".hidden")));QVERIFY(hidden.open(QIODevice::WriteOnly));hidden.close();
        DirectoryModel model;QElapsedTimer scale;scale.start();model.setPath(root.path());QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),10000);qInfo()<<"1000-entry enumeration + model sort ms:"<<scale.elapsed();
        QCOMPARE(model.rowCount(),1000);model.setShowHidden(true);QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(),1001,5000);
        model.setSortField(QStringLiteral("name"));model.setAscending(false);QTRY_COMPARE_WITH_TIMEOUT(model.data(model.index(0),DirectoryModel::NameRole).toString(),QStringLiteral("item-0999"),5000);
        model.setAscending(true);QTRY_COMPARE_WITH_TIMEOUT(model.data(model.index(0),DirectoryModel::NameRole).toString(),QStringLiteral(".hidden"),5000);
        model.setSortField(QStringLiteral("size"));model.setAscending(false);model.setFilter(QStringLiteral("item-00"));QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(),100,5000);
        for(int i=1000;i<10000;++i){QFile f(root.filePath(QStringLiteral("item-%1").arg(i,4,10,QLatin1Char('0'))));QVERIFY(f.open(QIODevice::WriteOnly));f.close();}
        model.setFilter(QString());scale.restart();model.refresh();QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),10000);QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(),10001,10000);qInfo()<<"10000-entry enumeration + model sort ms:"<<scale.elapsed();
        scale.restart();model.setFilter(QStringLiteral("item-09"));QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(),100,5000);qInfo()<<"10000-entry filter ms:"<<scale.elapsed();model.setFilter(QString());QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(),10001,5000);
    }

    void hundredThousandEntriesAndMonitoring() {
        QTemporaryDir root; QVERIFY(root.isValid());
        for(int i=0;i<100000;++i){QFile f(root.filePath(QStringLiteral("e%1").arg(i,6,10,QLatin1Char('0'))));QVERIFY(f.open(QIODevice::WriteOnly));f.close();}
        DirectoryModel model;int insertBatches=0;bool ownerThread=true;qint64 firstBatchMs=-1;
        QElapsedTimer elapsed;elapsed.start();
        connect(&model,&QAbstractItemModel::rowsInserted,&model,[&]{if(firstBatchMs<0)firstBatchMs=elapsed.elapsed();++insertBatches;ownerThread&=QThread::currentThread()==model.thread();});
        model.setPath(root.path());
        QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),60000);
        qInfo().noquote()<<"100000-entry first batch ms:"<<firstBatchMs<<"complete with sort ms:"<<elapsed.elapsed();
        QCOMPARE(model.rowCount(),100000);
        QVERIFY(insertBatches>1);QVERIFY(ownerThread);
        QFile added(root.filePath(QStringLiteral("created")));QVERIFY(added.open(QIODevice::WriteOnly));added.close();
        QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(),100001,5000);
        const QString renamed=root.filePath(QStringLiteral("renamed"));QVERIFY(added.rename(renamed));
        QTRY_VERIFY_WITH_TIMEOUT([&]{for(int i=0;i<model.rowCount();++i)if(model.data(model.index(i),DirectoryModel::NameRole).toString()==QStringLiteral("renamed"))return true;return false;}(),5000);
        QVERIFY(QFile::remove(renamed));QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(),100000,5000);
    }

    void shutdownDuringEnumeration() {
        QTemporaryDir root;QVERIFY(root.isValid());
        for(int i=0;i<10000;++i){QFile f(root.filePath(QStringLiteral("x%1").arg(i,5,10,QLatin1Char('0'))));QVERIFY(f.open(QIODevice::WriteOnly));f.close();}
        QElapsedTimer elapsed;elapsed.start();
        { DirectoryModel model;model.setPath(root.path());QCOMPARE(model.state(),QStringLiteral("loading")); }
        QVERIFY(elapsed.elapsed()<10000);
    }

    void preservesUnusualNamesAndBrokenLinks() {
        QTemporaryDir root;QVERIFY(root.isValid());
        const QByteArray native=QFile::encodeName(root.path())+"/bad-\xff";
        const int fd=open(native.constData(),O_CREAT|O_WRONLY|O_CLOEXEC,0600);QVERIFY(fd>=0);close(fd);
        QFile unicode(root.filePath(QStringLiteral("日本語.txt")));QVERIFY(unicode.open(QIODevice::WriteOnly));unicode.close();
        const QByteArray oddDirectory=QFile::encodeName(root.path())+"/dir-\xfe";QVERIFY(::mkdir(oddDirectory.constData(),0700)==0);
        const QByteArray broken=QFile::encodeName(root.path())+"/broken";
        QVERIFY(::symlink("missing-target",broken.constData())==0);
        const QByteArray fifo=QFile::encodeName(root.path())+"/pipe";QVERIFY(::mkfifo(fifo.constData(),0600)==0);
        DirectoryModel model;model.setPath(root.path());QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);
        QCOMPARE(model.rowCount(),5);bool foundRaw=false,foundBroken=false,foundUnicode=false,foundSpecial=false;int directoryRow=-1;
        for(int i=0;i<model.rowCount();++i){const QByteArray name=model.data(model.index(i),DirectoryModel::NativeNameRole).toByteArray();foundRaw|=name==QByteArray("bad-\xff");foundBroken|=model.data(model.index(i),DirectoryModel::IsBrokenSymlinkRole).toBool();foundUnicode|=model.data(model.index(i),DirectoryModel::NameRole).toString()==QStringLiteral("日本語.txt");foundSpecial|=name==QByteArray("pipe")&&model.data(model.index(i),DirectoryModel::IsSpecialRole).toBool();if(name==QByteArray("dir-\xfe"))directoryRow=i;}
        QVERIFY(foundRaw);QVERIFY(foundBroken);QVERIFY(directoryRow>=0);
        QVERIFY(foundUnicode);QVERIFY(foundSpecial);model.enter(directoryRow);QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);model.parentDirectory();QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);QCOMPARE(model.rowCount(),5);
        QVERIFY(::unlink(native.constData())==0);QVERIFY(::unlink(broken.constData())==0);QVERIFY(::unlink(fifo.constData())==0);QVERIFY(::rmdir(oddDirectory.constData())==0);QVERIFY(unicode.remove());
    }
};

QTEST_GUILESS_MAIN(DirectoryModelTest)
#include "directory_model_test.moc"
