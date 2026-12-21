#include "library.h"

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

class LibraryTests : public QObject {
    Q_OBJECT
    QTemporaryDir dir;

    QString touch(const QString &name) {
        const QString path = dir.filePath(name);
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly))
            qFatal("cannot write fixture");
        return path;
    }
    QString state(const QString &name) { return dir.filePath("state/" + name); }
    static QStringList paths(const Library &library) {
        QStringList list;
        for (const auto &e : library.entries())
            list << e.toMap()["path"].toString();
        return list;
    }

private slots:
    void recentIsDedupedOrderedAndCapped() {
        Library library(state("recent.json"));
        QStringList files;
        for (int i = 0; i < 22; ++i)
            files << touch(QString("r%1.md").arg(i));
        for (const auto &f : files)
            library.visit(f);
        library.visit(files[5]);
        library.visit(dir.path()); // folders are not recent files
        library.visit(dir.filePath("missing.md"));
        const QStringList list = paths(library);
        QCOMPARE(list.size(), 20);
        QCOMPARE(list.first(), files[5]);
        QCOMPARE(list[1], files[21]);
        QCOMPARE(list.count(files[5]), 1);
        QCOMPARE(paths(Library(state("recent.json"))), list);

        library.forget(files[5]);
        QCOMPARE(paths(library).size(), 19);
        library.clearRecent();
        QVERIFY(library.entries().isEmpty());
    }

    void favoritesComeFirstWithoutDuplicates() {
        Library library(state("favorites.json"));
        const QString a = touch("a.md"), b = touch("b.md");
        library.visit(a);
        library.visit(b);
        library.toggle(a, false);
        library.toggle(dir.path(), true);
        QCOMPARE(paths(library), (QStringList{dir.path(), a, b}));
        const QVariantMap fav = library.entries()[1].toMap();
        QVERIFY(fav["favorite"].toBool() && fav["recent"].toBool() && !fav["folder"].toBool());
        QCOMPARE(fav["name"].toString(), "a.md");
        QCOMPARE(fav["parentPath"].toString(), dir.path());
        QVERIFY(fav["markdown"].toBool());
        QVERIFY(library.entries()[0].toMap()["folder"].toBool());

        library.clearRecent();
        QCOMPARE(paths(library), (QStringList{dir.path(), a}));
        library.toggle(a, false);
        QCOMPARE(paths(library), QStringList{dir.path()});
    }

    void windowsDoNotOverwriteEachOther() {
        Library one(state("shared.json")), two(state("shared.json"));
        const QString a = touch("w1.md"), b = touch("w2.md");
        one.visit(a);
        two.toggle(b, false);
        QCOMPARE(paths(two), (QStringList{b, a}));
        QSignalSpy changed(&one, &Library::changed);
        one.refresh();
        QCOMPARE(changed.count(), 1);
        QCOMPARE(paths(one), (QStringList{b, a}));
    }

    void positionsFollowListedFiles() {
        Library library(state("positions.json"));
        const QString a = touch("p1.md"), b = touch("p2.md"), c = touch("p3.md");
        const QVariantMap anchor{{"line", 42}};
        library.remember(c, anchor); // untracked: ignored
        QVERIFY(library.position(c).isEmpty());
        library.visit(a);
        library.visit(b);
        library.toggle(b, false);
        library.toggle(a, true); // A folder favorite alone cannot retain a file position.
        library.remember(a, anchor);
        library.remember(b, anchor);
        QCOMPARE(Library(state("positions.json")).position(a)["line"].toInt(), 42);
        library.clearRecent();
        QVERIFY(library.position(a).isEmpty());
        QCOMPARE(library.position(b), anchor);
    }

    void displayShortensHome() {
        Library library(state("home.json"));
        library.toggle(QDir::homePath() + "/notes/x.md", false);
        QCOMPARE(library.entries()[0].toMap()["display"].toString(), "~/notes/x.md");
    }

    void unreadableStatePreservesFavoritesOnDisk() {
        const auto path = dir.filePath("partial.json");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray partial = R"({"favorites":[)";
        QCOMPARE(file.write(partial), partial.size());
        file.close();
        Library library(path);
        QSignalSpy failure(&library, &Library::failed);
        library.visit(touch("a.md"));
        QCOMPARE(failure.size(), 1);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), partial);
    }

    void saveFailureIsReported() {
        Library library(touch("blocker") + "/library.json"); // parent is a file
        QSignalSpy failed(&library, &Library::failed);
        library.toggle(dir.path(), true);
        QCOMPARE(failed.count(), 1);
    }
};

QTEST_GUILESS_MAIN(LibraryTests)
#include "library_tests.moc"
