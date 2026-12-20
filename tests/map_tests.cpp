#include <QElapsedTimer>
#include <QFile>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextFrame>
#include <QtTest>

#include "backend.h"
#include "sourcemap.h"
#include "theme.h"

namespace {

class TestPicker : public FilePicker {
public:
    void openFile(const QString &) override {}
};

// Index of the k-th occurrence, or -1.
int nth(const QString &text, const QString &needle, int k) {
    int at = -1;
    for (int i = 0; i <= k; ++i)
        if ((at = text.indexOf(needle, at + 1)) < 0)
            return -1;
    return at;
}

// Renders Markdown the way the window does and keeps the document alive.
struct Rendered {
    QTemporaryDir root;
    TestPicker picker;
    Backend backend{picker};
    QQmlEngine engine;
    QScopedPointer<QObject> view;
    QTextDocument *doc = nullptr;
    QString source;
    QString raw;
    SourceMap map;

    bool render(const QByteArray &text, const QString &image = {}) {
        if (!image.isEmpty()) {
            if (!QDir(root.path()).mkdir("share") || !QFile::copy(image, root.filePath("share/ridge.png")))
                return false;
        }
        QFile file(root.filePath("doc.md"));
        if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size())
            return false;
        file.close();
        backend.open(QUrl::fromLocalFile(file.fileName()));
        if (!QTest::qWaitFor([&] { return !backend.name().isEmpty(); }, 30000))
            return false;
        QQmlComponent component(&engine);
        component.setData("import QtQuick\nTextEdit { readOnly: true; width: 600; textFormat: TextEdit.RichText }", QUrl());
        view.reset(component.create());
        if (!view)
            return false;
        auto *target = view->property("textDocument").value<QQuickTextDocument *>();
        doc = target->textDocument();
        Theme theme(root.path());
        backend.render(target, false, Qt::gray, Qt::blue, theme.colors());
        source = backend.source();
        raw = doc->toRawText();
        map.build(source, doc);
        return true;
    }

    // Every visible character maps onto the same source character and back.
    int mismatches() const {
        int bad = 0;
        for (int p = 0; p < raw.size(); ++p) {
            const auto c = raw[p].unicode();
            if (raw[p].isSpace() || c == QChar::ObjectReplacementCharacter || c == 0xfdd0 || c == 0xfdd1)
                continue;   // separators, pictures and frame markers have no single source character
            const int s = map.toSource(p);
            if (s >= source.size() || source[s] != raw[p] || map.toRendered(s) != p) {
                if (++bad <= 5)
                    qWarning() << "mismatch at" << p << raw.mid(qMax(0, p - 10), 20) << "->" << source.mid(qMax(0, s - 10), 20);
            }
        }
        return bad;
    }

    // The k-th rendered needle sits at the j-th source needle, both ways.
    bool same(const QString &needle, int k, int j) const {
        const int r = nth(raw, needle, k), s = nth(source, needle, j);
        const bool ok = r >= 0 && s >= 0 && map.toSource(r) == s && map.toRendered(s) == r
                        && map.toSource(r + int(needle.size()) - 1) == s + needle.size() - 1;
        if (!ok)
            qWarning() << needle << k << j << r << s << map.toSource(r) << map.toRendered(s);
        return ok;
    }
};

} // namespace

class MapTests : public QObject {
    Q_OBJECT

private slots:
    void showcase() {
        QFile file(QFINDTESTDATA("../showcase.md"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        Rendered r;
        QVERIFY(r.render(file.readAll(), QFINDTESTDATA("../share/ridge.png")));
        QCOMPARE(r.mismatches(), 0);
        QCOMPARE(r.map.toRendered(5), 0);                 // inside frontmatter
        QVERIFY(r.same("山径上的观测站", 0, 1));            // the heading, not the title field
        QVERIFY(r.same("湿度", 0, 0));                     // **bold**
        QVERIFY(r.same("UTF-8", 0, 0));                    // `code`
        QVERIFY(r.same("1,240 m", 0, 0));                  // table cell
        QVERIFY(r.same("现场记录", 0, 0));                  // link label, not its #现场记录
        QVERIFY(r.same("附在后面", 0, 0));                  // after the link destination
        QVERIFY(r.same("现场记录", 1, 2));                  // the later heading
        QVERIFY(r.same("mean = sum(samples)", 0, 0));      // code block
        QVERIFY(r.same("samples = [16.8", 0, 0));
        QVERIFY(r.same("# 每个观测点", 0, 0));               // first code line, after ```python
        QVERIFY(r.same("const station", 0, 0));
        QVERIFY(!r.raw.contains("T_i") || r.same("T_i", 0, 0));  // formula text or image
        QVERIFY(r.same("每条读数", 0, 0));                  // after the display formula
        QVERIFY(r.same("上传过程", 0, 0));                  // after the first diagram
        QVERIFY(r.same("校准温度计", 0, 0));
        QVERIFY(r.same("阵风", 0, 0));
        QVERIFY(r.same("异常", 1, 1));                      // ~~strike~~, after 异常值 in prose
        QVERIFY(r.same("核对山脊", 0, 0));                  // task list
        QVERIFY(r.same("收回记录卡", 0, 0));                // ordered list
        QVERIFY(r.same("localhost:4321", 0, 0));
        QVERIFY(r.same("返回读数", 0, 0));
        // The photo is one object character covering ![...](...).
        const int photo = int(r.raw.indexOf(QChar::ObjectReplacementCharacter, nth(r.raw, "现场记录", 1)));
        const int start = int(r.source.indexOf("![清晨")), end = int(r.source.indexOf("ridge.png)")) + 10;
        QVERIFY(photo > 0);
        QCOMPARE(r.map.toSource(photo), start);
        QCOMPARE(r.map.toSource(photo + 1), end);
        QCOMPARE(r.map.toRendered(start + 3), photo);
        QCOMPARE(r.map.toRendered(end), photo + 1);
    }

    void emptyFrontmatterKeepsBody() {
        Rendered r;
        QVERIFY(r.render("---\n---\n# 第一章\n\n这是正文。\n\n---\n第二章\n"));
        QCOMPARE(r.backend.outline().size(), 1);
        QVERIFY(r.backend.frontmatter().isEmpty());
        QVERIFY(r.same("第一章", 0, 0));
        QVERIFY(r.same("这是正文", 0, 0));
        QVERIFY(r.same("第二章", 0, 0));
    }

    void repeatedBlocks() {
        const QByteArray part = "# 标题\n\n重复 **段落** 和 [链接](https://example.org/重复段落) 结束。\n"
                                "第二行 `code` 与 &amp; 实体\\*。\n\n"
                                "| 列 | 值 |\n| --- | --- |\n| 重复 | 1 |\n\n"
                                "```python\nprint(\"重复\")\n```\n\n"
                                "| a |\n| - |\n| 2 |\n\n1. 1 apple\n- [x] x-ray\n\n> 引用 $x^2$ 公式\n\n[ref]: https://example.org/重复\n\n";
        Rendered r;
        QVERIFY(r.render("---\ntitle: 重复\n---\n" + part.repeated(3)));
        QCOMPARE(r.mismatches(), 0);
        for (int k = 0; k < 3; ++k) {
            QVERIFY(r.same("段落", k, 2 * k));          // each label skips its own destination
            QVERIFY(r.same("结束", k, k));
            QVERIFY(r.same("print(\"重复\")", k, k));
            QVERIFY(r.same("1 apple", k, k));
            QVERIFY(r.same("x-ray", k, k));
            QVERIFY(r.same("实体", k, k));
            QCOMPARE(r.map.toSource(nth(r.raw, "&", k)), nth(r.source, "&amp;", k));      // entity
            QCOMPARE(r.map.toSource(nth(r.raw, "*", k)), nth(r.source, "\\*", k) + 1);   // escape
            QVERIFY(r.same("引用", k, k));
        }
    }

    void objects() {
        // Mimic Backend's formula image and drawing frame, which need the offline renderers.
        const QString source = "a $x^2$ b\n\n~~~mermaid\ngraph\n~~~\n\nend\n";
        QTextDocument doc;
        QTextCursor cursor(&doc);
        cursor.insertText("a ");
        QTextImageFormat formula;
        formula.setName("f");
        formula.setProperty(QTextFormat::ImageAltText, "$x^2$");
        cursor.insertImage(formula);
        cursor.insertText(" b");
        cursor.insertBlock();
        QTextFrameFormat frame;
        frame.setProperty(QTextFormat::UserProperty, "graph");
        cursor.insertFrame(frame);
        QTextImageFormat drawing;
        drawing.setName("d");
        cursor.insertImage(drawing);
        cursor = doc.rootFrame()->lastCursorPosition();
        cursor.insertText("end");
        SourceMap map;
        map.build(source, &doc);
        const auto raw = doc.toRawText();
        const int f = int(raw.indexOf(QChar::ObjectReplacementCharacter));
        const int d = int(raw.lastIndexOf(QChar::ObjectReplacementCharacter));
        QCOMPARE(map.toSource(0), 0);
        QCOMPARE(map.toSource(f), 2);
        QCOMPARE(map.toSource(f + 1), 7);
        QCOMPARE(map.toRendered(4), f);
        QCOMPARE(map.toSource(f + 2), 8);
        QCOMPARE(map.toSource(d), int(source.indexOf("graph")));
        QCOMPARE(map.toSource(int(raw.indexOf("end"))), int(source.indexOf("end")));
        QCOMPARE(map.toRendered(int(source.indexOf("end"))), int(raw.indexOf("end")));
    }

    void largeDocument() {
        QFile file(QFINDTESTDATA("../showcase.md"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray text = file.readAll().repeated(250);
        Rendered r;
        QVERIFY(r.render(text));
        QElapsedTimer timer;
        timer.start();
        r.map.build(r.source, r.doc);
        const auto elapsed = timer.elapsed();
        qInfo() << r.source.size() << "chars mapped in" << elapsed << "ms";
        QVERIFY(elapsed < 1000);
        QCOMPARE(r.mismatches(), 0);
        QVERIFY(r.same("清晨六点", 200, 200));
        QVERIFY(r.same("单独标记", 249, 249));
    }
};

QTEST_MAIN(MapTests)
#include "map_tests.moc"
