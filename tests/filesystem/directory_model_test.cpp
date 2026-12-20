#include "filesystem/directory_model.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

class DirectoryModelTest final : public QObject {
    Q_OBJECT

private slots:
    void listsDirectoryEntries() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QVERIFY(QDir(directory.path()).mkdir(QStringLiteral("folder")));
        QFile file(directory.filePath(QStringLiteral("note.txt")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();

        DirectoryModel model;
        model.setPath(directory.path());
        QCOMPARE(model.rowCount(), 2);
        QCOMPARE(model.data(model.index(0), DirectoryModel::NameRole).toString(), QStringLiteral("folder"));
        QVERIFY(model.data(model.index(0), DirectoryModel::IsDirectoryRole).toBool());
        QCOMPARE(model.errorString(), QString());
    }

    void rejectsMissingAndNonDirectoryPaths() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        DirectoryModel model;
        model.setPath(directory.filePath(QStringLiteral("missing")));
        QCOMPARE(model.rowCount(), 0);
        QVERIFY(!model.errorString().isEmpty());

        QFile file(directory.filePath(QStringLiteral("file")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        model.setPath(file.fileName());
        QCOMPARE(model.rowCount(), 0);
        QCOMPARE(model.errorString(), QStringLiteral("Location is not a directory"));
    }

    void handlesUnreadableDirectory() {
        QTemporaryDir parent;
        QVERIFY(parent.isValid());
        const QString path = parent.filePath(QStringLiteral("closed"));
        QVERIFY(QDir().mkdir(path));
        QVERIFY(QFile::setPermissions(path, QFileDevice::WriteOwner | QFileDevice::ExeOwner));

        DirectoryModel model;
        model.setPath(path);
        QCOMPARE(model.rowCount(), 0);
        QCOMPARE(model.errorString(), QStringLiteral("Location is not accessible"));

        QVERIFY(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
        model.setPath(path);
        QCOMPARE(model.errorString(), QStringLiteral("Location is not accessible"));

        QVERIFY(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                           QFileDevice::ExeOwner));
    }
};

QTEST_GUILESS_MAIN(DirectoryModelTest)
#include "directory_model_test.moc"
