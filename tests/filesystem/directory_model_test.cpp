#include "filesystem/directory_model.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>
#include <algorithm>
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

    void typeSortMatchesQtSuffixRules() {
        QTemporaryDir root; QVERIFY(root.isValid());
        const QStringList names={QStringLiteral("plain"),QStringLiteral(".profile"),QStringLiteral("archive.tar.gz"),
                                 QStringLiteral("trailing."),QStringLiteral("note.TXT"),QStringLiteral("日本語.md")};
        for(const QString &name:names){QFile file(root.filePath(name));QVERIFY(file.open(QIODevice::WriteOnly));file.close();}
        QStringList expected=names;
        std::sort(expected.begin(),expected.end(),[](const QString &a,const QString &b){
            const int suffix=QString::compare(QFileInfo(a).suffix(),QFileInfo(b).suffix(),Qt::CaseInsensitive);
            return suffix==0?a<b:suffix<0;
        });
        DirectoryModel model;model.setShowHidden(true);model.setPath(root.path());QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);
        model.setSortField(QStringLiteral("type"));QTRY_COMPARE_WITH_TIMEOUT(model.data(model.index(0),DirectoryModel::NameRole).toString(),expected.first(),5000);
        QStringList actual;for(int row=0;row<model.rowCount();++row)actual.append(model.data(model.index(row),DirectoryModel::NameRole).toString());
        QCOMPARE(actual,expected);
    }

    void filtersDuringBatchedEnumeration() {
        QTemporaryDir root;QVERIFY(root.isValid());
        for(int i=0;i<10000;++i){QFile file(root.filePath(QStringLiteral("item-%1").arg(i,5,10,QLatin1Char('0'))));QVERIFY(file.open(QIODevice::WriteOnly));file.close();}
        DirectoryModel model;bool changedFilter=false;
        connect(&model,&QAbstractItemModel::rowsInserted,&model,[&]{if(!changedFilter){changedFilter=true;model.setFilter(QStringLiteral("item-000"));}});
        model.setPath(root.path());QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),10000);
        QVERIFY(changedFilter);QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(),100,5000);
        model.setFilter(QString());QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(),10000,5000);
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
        QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(),100001,15000);
        const QString renamed=root.filePath(QStringLiteral("renamed"));QVERIFY(added.rename(renamed));
        QTRY_VERIFY_WITH_TIMEOUT([&]{for(int i=0;i<model.rowCount();++i)if(model.data(model.index(i),DirectoryModel::NameRole).toString()==QStringLiteral("renamed"))return true;return false;}(),15000);
        QVERIFY(QFile::remove(renamed));QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(),100000,15000);
    }

    void shutdownDuringEnumeration() {
        QTemporaryDir root;QVERIFY(root.isValid());
        for(int i=0;i<10000;++i){QFile f(root.filePath(QStringLiteral("x%1").arg(i,5,10,QLatin1Char('0'))));QVERIFY(f.open(QIODevice::WriteOnly));f.close();}
        QElapsedTimer elapsed;elapsed.start();
        { DirectoryModel model;model.setPath(root.path());QCOMPARE(model.state(),QStringLiteral("loading")); }
        QVERIFY(elapsed.elapsed()<10000);
    }

    void generationsReleaseMappedArenaOnNavigationAndDestruction() {
        QTemporaryDir root;QVERIFY(root.isValid());
        const QString large=root.filePath(QStringLiteral("large"));
        const QString empty=root.filePath(QStringLiteral("empty"));
        QVERIFY(QDir().mkdir(large));QVERIFY(QDir().mkdir(empty));
        for(int i=0;i<1024;++i){QFile file(QDir(large).filePath(QStringLiteral("entry-%1").arg(i,4,10,QLatin1Char('0'))));QVERIFY(file.open(QIODevice::WriteOnly));file.close();}

        const qsizetype baselineGenerations=DirectoryModel::liveGenerationCount();
        const qsizetype baselineMappedBytes=DirectoryModel::liveGenerationMappedBytes();
        for(int iteration=0;iteration<3;++iteration){
            {
                DirectoryModel model;
                model.setPath(large);
                QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),30000);
                QCOMPARE(model.rowCount(),1024);
                QTRY_COMPARE_WITH_TIMEOUT(DirectoryModel::liveGenerationCount(),baselineGenerations+1,15000);
                QVERIFY(DirectoryModel::liveGenerationMappedBytes()>baselineMappedBytes);

                model.setPath(empty);
                QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),15000);
                QCOMPARE(model.rowCount(),0);
                QTRY_COMPARE_WITH_TIMEOUT(DirectoryModel::liveGenerationCount(),baselineGenerations,15000);
                QTRY_COMPARE_WITH_TIMEOUT(DirectoryModel::liveGenerationMappedBytes(),baselineMappedBytes,15000);
            }
            QTRY_COMPARE_WITH_TIMEOUT(DirectoryModel::liveGenerationCount(),baselineGenerations,15000);
            QTRY_COMPARE_WITH_TIMEOUT(DirectoryModel::liveGenerationMappedBytes(),baselineMappedBytes,15000);
        }
    }

    void monitoringDeletionRelocationReplacementAndBursts() {
        QTemporaryDir root; QVERIFY(root.isValid());
        const QString watched=root.filePath(QStringLiteral("watched"));
        QVERIFY(QDir().mkdir(watched));
        DirectoryModel model; model.setPath(watched);
        QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);

        for(int i=0;i<256;++i){QFile f(QDir(watched).filePath(QStringLiteral("create-%1").arg(i)));QVERIFY(f.open(QIODevice::WriteOnly));f.close();}
        QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(),256,10000);
        for(int i=0;i<128;++i)QVERIFY(QFile::rename(QDir(watched).filePath(QStringLiteral("create-%1").arg(i)),QDir(watched).filePath(QStringLiteral("renamed-%1").arg(i))));
        for(int i=128;i<256;++i)QVERIFY(QFile::remove(QDir(watched).filePath(QStringLiteral("create-%1").arg(i))));
        QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(),128,10000);
        QCOMPARE(model.path(),watched);

        const QString moved=root.filePath(QStringLiteral("moved"));
        QVERIFY(QDir().rename(watched,moved));
        QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("error"),10000);
        QVERIFY(QDir().rename(moved,watched));
        model.setPath(watched);
        QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),10000);
        QCOMPARE(model.rowCount(),128);

        QVERIFY(QDir(watched).removeRecursively());
        QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("error"),10000);
        QVERIFY(QDir().mkdir(watched));
        QFile replacement(QDir(watched).filePath(QStringLiteral("replacement")));
        QVERIFY(replacement.open(QIODevice::WriteOnly)); replacement.close();
        model.setPath(watched);
        QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),10000);
        QCOMPARE(model.rowCount(),1);

        const QString alias=root.filePath(QStringLiteral("alias"));
        QVERIFY(::symlink(QFile::encodeName(watched).constData(),QFile::encodeName(alias).constData())==0);
        model.setPath(alias);
        QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),10000);
        QFile throughAlias(QDir(watched).filePath(QStringLiteral("through-alias")));
        QVERIFY(throughAlias.open(QIODevice::WriteOnly)); throughAlias.close();
        QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(),2,10000);

        // Keep the owner event loop blocked until a burst larger than the common
        // inotify queue limit is queued, then require reconciliation to converge.
        for(int i=0;i<20000;++i){QFile f(QDir(watched).filePath(QStringLiteral("overflow-%1").arg(i,5,10,QLatin1Char('0'))));QVERIFY(f.open(QIODevice::WriteOnly));f.close();}
        QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(),20002,30000);
        QCOMPARE(QDir(watched).entryList(QDir::AllEntries|QDir::NoDotAndDotDot).size(),model.rowCount());
    }

    void repeatedNavigationAndPendingEvents() {
        QTemporaryDir root; QVERIFY(root.isValid());
        QList<QString> paths;
        for(int d=0;d<4;++d){
            const QString path=root.filePath(QStringLiteral("dir-%1").arg(d)); QVERIFY(QDir().mkdir(path)); paths.append(path);
            const int count=d==0?10:d==1?100:d==2?1000:10000;
            for(int i=0;i<count;++i){QFile f(QDir(path).filePath(QStringLiteral("item-%1").arg(i,5,10,QLatin1Char('0'))));QVERIFY(f.open(QIODevice::WriteOnly));f.close();}
        }
        DirectoryModel model;
        QList<qint64> delays; QTimer heartbeat; heartbeat.setInterval(1); QElapsedTimer ticks; ticks.start(); qint64 previous=0;
        connect(&heartbeat,&QTimer::timeout,&model,[&]{const qint64 now=ticks.elapsed();delays.append(std::max<qint64>(0,now-previous-1));previous=now;}); heartbeat.start();
        for(int transition=0;transition<100;++transition){
            const QString &path=paths.at(transition%paths.size()); model.setPath(path);
            if(transition==99)for(int i=0;i<32;++i){QFile f(QDir(path).filePath(QStringLiteral("item-pending-%1").arg(i)));QVERIFY(f.open(QIODevice::WriteOnly));f.close();}
            QTRY_COMPARE_WITH_TIMEOUT(model.path(),path,10000);
            QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),10000);
            const int expected=transition%4==0?10:transition%4==1?100:transition%4==2?1000:transition==99?10032:10000;
            QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(),expected,10000);
            model.setSortField(transition%2?QStringLiteral("size"):QStringLiteral("name"));
            model.setFilter(transition%3?QStringLiteral("item-"):QString());
            QTRY_COMPARE_WITH_TIMEOUT(model.rowCount(),expected,10000);
        }
        QVERIFY(!delays.isEmpty());
        QCOMPARE(model.path(),paths.at(3));
        QCOMPARE(model.rowCount(),10032);
        std::sort(delays.begin(),delays.end());
        qInfo()<<"1 ms GUI event-loop heartbeat delay ms median/p95/p99/max:"
               <<delays.at(delays.size()/2)<<delays.at(delays.size()*95/100)<<delays.at(delays.size()*99/100)<<delays.constLast();
        model.back(); QTRY_COMPARE_WITH_TIMEOUT(model.path(),paths.at(2),10000);
        QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),10000); QCOMPARE(model.rowCount(),1000);
        model.forward(); QTRY_COMPARE_WITH_TIMEOUT(model.path(),paths.at(3),10000);
        QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),10000); QCOMPARE(model.rowCount(),10032);
    }

    void boundedNavigationHistory() {
        QTemporaryDir root; QVERIFY(root.isValid());
        QStringList paths;
        for(int i=0;i<257;++i){const QString path=root.filePath(QStringLiteral("dir-%1").arg(i,3,10,QLatin1Char('0')));QVERIFY(QDir().mkdir(path));paths.append(path);}
        DirectoryModel model;
        for(int i=0;i<1024;++i){const QString &path=paths.at(i%paths.size());model.setPath(path);QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);QCOMPARE(model.path(),path);if(i==253)QCOMPARE(model.historySize(),254);if(i==254)QCOMPARE(model.historySize(),255);if(i==255){QCOMPARE(model.historySize(),256);QCOMPARE(model.historyIndex(),255);}if(i==256){QCOMPARE(model.historySize(),256);QCOMPARE(model.historyIndex(),255);}}
        QCOMPARE(model.historySize(),256);QCOMPARE(model.historyIndex(),255);QCOMPARE(model.path(),paths.at(1023%257));
        const QString newest=model.path();model.setPath(newest);QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);QCOMPARE(model.historySize(),256);
        model.setPath(root.filePath(QStringLiteral("missing")));QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("error"),5000);QCOMPARE(model.historySize(),256);QCOMPARE(model.historyIndex(),255);
        const QString large=root.filePath(QStringLiteral("large"));QVERIFY(QDir().mkdir(large));
        for(int i=0;i<10000;++i){QFile file(QDir(large).filePath(QStringLiteral("item-%1").arg(i)));QVERIFY(file.open(QIODevice::WriteOnly));file.close();}
        model.setPath(large);model.setPath(newest);QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),10000);
        QCOMPARE(model.path(),newest);QCOMPARE(model.historySize(),256);QCOMPARE(model.historyIndex(),255);
        model.refresh();QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);QCOMPARE(model.historySize(),256);QCOMPARE(model.historyIndex(),255);

        for(int i=0;i<255;++i){model.back();QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);}
        QCOMPARE(model.path(),paths.at(254));
        QCOMPARE(model.historyIndex(),0);
        for(int i=0;i<255;++i){model.forward();QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);}
        QCOMPARE(model.path(),paths.at(1023%257));QCOMPARE(model.historyIndex(),255);
        for(int i=0;i<200;++i){model.back();QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);}
        model.setPath(paths.at(10));QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);
        QCOMPARE(model.historySize(),57);QCOMPARE(model.historyIndex(),56);
        model.forward();QCOMPARE(model.historyIndex(),56);

        DirectoryModel independent;
        const QString other=paths.at(100);
        independent.setPath(other);QTRY_COMPARE_WITH_TIMEOUT(independent.state(),QStringLiteral("ready"),5000);
        QCOMPARE(independent.historySize(),1);QCOMPARE(model.historySize(),57);
    }

    void preservesInvalidUtf8NavigationHistory() {
        QTemporaryDir root;QVERIFY(root.isValid());
        const QByteArray raw=QFile::encodeName(root.path())+QByteArray("/bad-\xff");
        QVERIFY(::mkdir(raw.constData(),0700)==0);
        const QByteArray child=raw+QByteArray("/inside");const int fd=open(child.constData(),O_CREAT|O_WRONLY|O_CLOEXEC,0600);QVERIFY(fd>=0);close(fd);
        const QString elsewhere=root.filePath(QStringLiteral("elsewhere"));QVERIFY(QDir().mkdir(elsewhere));
        DirectoryModel model;model.setPath(root.path());QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);
        int row=-1;for(int i=0;i<model.rowCount();++i)if(model.data(model.index(i),DirectoryModel::NativeNameRole).toByteArray()==QByteArray("bad-\xff"))row=i;
        QVERIFY(row>=0);model.enter(row);QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);
        QCOMPARE(model.data(model.index(0),DirectoryModel::NativePathRole).toByteArray(),child);
        model.setPath(elsewhere);QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);
        model.back();QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);
        QCOMPARE(model.data(model.index(0),DirectoryModel::NativePathRole).toByteArray(),child);
        QVERIFY(::unlink(child.constData())==0);QVERIFY(::rmdir(raw.constData())==0);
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
        for(int i=0;i<model.rowCount();++i){const QModelIndex index=model.index(i);const QByteArray name=model.data(index,DirectoryModel::NativeNameRole).toByteArray();foundRaw|=name==QByteArray("bad-\xff");if(name==QByteArray("bad-\xff")){QCOMPARE(model.data(index,DirectoryModel::NativePathRole).toByteArray(),QFile::encodeName(root.path())+QByteArray("/bad-\xff"));QCOMPARE(model.data(index,DirectoryModel::PathRole).toString(),root.filePath(QStringLiteral("bad-\\xff")));}foundBroken|=model.data(index,DirectoryModel::IsBrokenSymlinkRole).toBool();foundUnicode|=model.data(index,DirectoryModel::NameRole).toString()==QStringLiteral("日本語.txt");foundSpecial|=name==QByteArray("pipe")&&model.data(index,DirectoryModel::IsSpecialRole).toBool();if(name==QByteArray("dir-\xfe"))directoryRow=i;}
        QVERIFY(foundRaw);QVERIFY(foundBroken);QVERIFY(directoryRow>=0);
        QVERIFY(foundUnicode);QVERIFY(foundSpecial);model.enter(directoryRow);QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);model.parentDirectory();QTRY_COMPARE_WITH_TIMEOUT(model.state(),QStringLiteral("ready"),5000);QCOMPARE(model.rowCount(),5);
        QVERIFY(::unlink(native.constData())==0);QVERIFY(::unlink(broken.constData())==0);QVERIFY(::unlink(fifo.constData())==0);QVERIFY(::rmdir(oddDirectory.constData())==0);QVERIFY(unicode.remove());
    }
};

QTEST_GUILESS_MAIN(DirectoryModelTest)
#include "directory_model_test.moc"
