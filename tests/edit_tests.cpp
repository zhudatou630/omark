#include <QAbstractTextDocumentLayout>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextLayout>
#include <QtTest>

#include "sourceedit.h"

namespace {

const QVariantMap colors{{"foreground", QColor("#e6e6e9")}, {"accent", QColor("#ffd60a")},
                         {"green", QColor("#9ece6a")},      {"blue", QColor("#7aa2f7")}};

// Text marks the cursor with | or a selection with [ and ]; returns the same
// notation after the key, or "unhandled".
QString press(const QString &marked, int key, int modifiers = Qt::NoModifier) {
    QString text = marked;
    const int bar = text.indexOf('|');
    int anchor = bar, position = bar;
    if (bar >= 0) {
        text.remove(bar, 1);
    } else {
        anchor = text.indexOf('[');
        text.remove(anchor, 1);
        position = text.indexOf(']');
        text.remove(position, 1);
    }
    QTextDocument doc(text);
    SourceEdit highlighter(&doc, colors);
    QTextCursor cursor(&doc);
    cursor.setPosition(anchor);
    cursor.setPosition(position, QTextCursor::KeepAnchor);
    if (!SourceEdit::key(cursor, key, modifiers))
        return "unhandled";
    QString out = doc.toPlainText();
    if (!cursor.hasSelection())
        return out.insert(cursor.position(), '|');
    out.insert(cursor.selectionEnd(), ']');
    return out.insert(cursor.selectionStart(), '[');
}

QTextCharFormat formatAt(const QTextDocument &doc, int line, int column) {
    for (const auto &range : doc.findBlockByNumber(line).layout()->formats())
        if (column >= range.start && column < range.start + range.length)
            return range.format;
    return {};
}

} // namespace

class EditTests : public QObject {
    Q_OBJECT

private slots:
    void keys_data() {
        QTest::addColumn<QString>("before");
        QTest::addColumn<int>("key");
        QTest::addColumn<int>("modifiers");
        QTest::addColumn<QString>("after");
        const int none = Qt::NoModifier, ctrl = Qt::ControlModifier;
        QTest::newRow("bullet") << "- a|" << +Qt::Key_Return << none << "- a\n- |";
        QTest::newRow("enter key") << "* a|" << +Qt::Key_Enter << int(Qt::KeypadModifier) << "* a\n* |";
        QTest::newRow("splits line") << "- ab|cd" << +Qt::Key_Return << none << "- ab\n- |cd";
        QTest::newRow("ordered") << "  9) a|" << +Qt::Key_Return << none << "  9) a\n  10) |";
        QTest::newRow("task") << "- [x] done|" << +Qt::Key_Return << none << "- [x] done\n- [ ] |";
        QTest::newRow("quote") << "> a|" << +Qt::Key_Return << none << "> a\n> |";
        QTest::newRow("quoted list") << "> 1. a|" << +Qt::Key_Return << none << "> 1. a\n> 2. |";
        QTest::newRow("indent") << "    code|" << +Qt::Key_Return << none << "    code\n    |";
        QTest::newRow("plain") << "text|" << +Qt::Key_Return << none << "unhandled";
        QTest::newRow("in prefix") << "|- a" << +Qt::Key_Return << none << "unhandled";
        QTest::newRow("shift return") << "- a|" << +Qt::Key_Return << int(Qt::ShiftModifier) << "unhandled";
        QTest::newRow("exit item") << "a\n  - |" << +Qt::Key_Return << none << "a\n|";
        QTest::newRow("exit task") << "- [ ] |" << +Qt::Key_Return << none << "|";
        QTest::newRow("exit quoted item") << "> - |" << +Qt::Key_Return << none << ">|";
        QTest::newRow("exit quote level") << ">> |" << +Qt::Key_Return << none << ">|";
        QTest::newRow("fence") << "```\n  - a|\n```" << +Qt::Key_Return << none << "```\n  - a\n  |\n```";

        QTest::newRow("tab item") << "- a|" << +Qt::Key_Tab << none << "    - a|";
        QTest::newRow("tab text") << "a|b" << +Qt::Key_Tab << none << "a    |b";
        QTest::newRow("tab lines") << "[a\n\nb]\nc" << +Qt::Key_Tab << none << "[    a\n\n    b]\nc";
        QTest::newRow("tab stops at line start") << "[a\n]b" << +Qt::Key_Tab << none << "[    a]\nb";
        QTest::newRow("backtab") << "      a|" << +Qt::Key_Backtab << int(Qt::ShiftModifier) << "  a|";
        QTest::newRow("backtab lines") << "[  a\n\tb\nc]" << +Qt::Key_Backtab << int(Qt::ShiftModifier) << "[a\nb\nc]";

        QTest::newRow("bold") << "a [b] c" << +Qt::Key_B << ctrl << "a **[b]** c";
        QTest::newRow("unbold") << "a **[b]** c" << +Qt::Key_B << ctrl << "a [b] c";
        QTest::newRow("unbold inside") << "[**b**]" << +Qt::Key_B << ctrl << "[b]";
        QTest::newRow("empty bold") << "a|" << +Qt::Key_B << ctrl << "a**|**";
        QTest::newRow("italic") << "[b]" << +Qt::Key_I << ctrl << "*[b]*";
        QTest::newRow("italic in bold") << "**[b]**" << +Qt::Key_I << ctrl << "***[b]***";
        QTest::newRow("unitalic in both") << "***[b]***" << +Qt::Key_I << ctrl << "**[b]**";
        QTest::newRow("code") << "[x]" << +Qt::Key_QuoteLeft << ctrl << "`[x]`";
        QTest::newRow("uncode") << "`[x]`" << +Qt::Key_QuoteLeft << ctrl << "[x]";
        QTest::newRow("multi block") << "[a\nb]" << +Qt::Key_B << ctrl << "unhandled";
        QTest::newRow("link") << "[text]" << +Qt::Key_K << ctrl << "[text](|)";
        QTest::newRow("link url") << "[https://a.b/c]" << +Qt::Key_K << ctrl << "[|](https://a.b/c)";
        QTest::newRow("empty link") << "|" << +Qt::Key_K << ctrl << "[|]()";
        QTest::newRow("other") << "a|" << +Qt::Key_A << none << "unhandled";
    }

    void keys() {
        QFETCH(QString, before);
        QFETCH(int, key);
        QFETCH(int, modifiers);
        QFETCH(QString, after);
        QCOMPARE(press(before, key, modifiers), after);
    }

    void batchHighlightLayout() {
        QTextDocument doc(QString("## 标题\n正文含 **重点** 与 `code`\n").repeated(500));
        doc.setTextWidth(360);
        doc.setModified(false);
        QSignalSpy updates(doc.documentLayout(), &QAbstractTextDocumentLayout::update);
        SourceEdit highlighter(&doc, colors);
        QVERIFY(doc.isLayoutEnabled());
        QVERIFY(!doc.isModified());
        QVERIFY(doc.size().height() > 10000);
        QCOMPARE(formatAt(doc, 998, 3).fontWeight(), int(QFont::Bold));
        QVERIFY2(updates.size() < 10, qPrintable(QString::number(updates.size())));
    }

    void textHighlight() {
        QTextDocument doc("# comment\n[main]\nname = value\n" + QString(4097, '1'));
        SourceEdit highlighter(&doc, colors, "ini");
        QCOMPARE(formatAt(doc, 2, 7).foreground().color(), QColor("#9ece6a"));
        highlighter.setLanguage("txt");
        QVERIFY(doc.firstBlock().layout()->formats().isEmpty());
        QVERIFY(doc.findBlockByNumber(2).layout()->formats().isEmpty());
        highlighter.setLanguage("json");
        QVERIFY(doc.lastBlock().layout()->formats().isEmpty());
        doc.setPlainText("\"title\"\n" + QString(100000, '1'));
        highlighter.rehighlight();
        QVERIFY(doc.firstBlock().layout()->formats().isEmpty());
    }

    void highlight() {
        QTextDocument doc("# Title\n- [ ] **b** *i* `c` [t](u)\n````js\n# not\n```\n````\n> q\n---");
        doc.documentLayout(); // Without a layout the document announces no edits, as in an editor it would.
        SourceEdit highlighter(&doc, colors);
        const auto ink = [&](int line, int column) { return formatAt(doc, line, column).foreground().color(); };
        QCOMPARE(ink(0, 0), QColor("#ffd60a"));
        QCOMPARE(formatAt(doc, 0, 3).fontWeight(), int(QFont::Bold));
        QCOMPARE(ink(1, 0), QColor("#ffd60a"));
        QCOMPARE(ink(1, 2), QColor("#ffd60a"));
        QCOMPARE(formatAt(doc, 1, 8).fontWeight(), int(QFont::Bold));
        QVERIFY(formatAt(doc, 1, 13).fontItalic());
        const auto code = ink(1, 17);
        QVERIFY(code.red() > 0x9e && code.red() < 0xe6);
        QVERIFY(code.green() > code.red());
        QCOMPARE(ink(1, 21), QColor("#7aa2f7"));
        QCOMPARE(ink(1, 24).rgb(), QColor("#e6e6e9").rgb());
        QVERIFY(ink(1, 24).alphaF() < 1);
        // A shorter fence doesn't close a longer one, and Markdown inside is code.
        QCOMPARE(ink(3, 0), code);
        QCOMPARE(ink(4, 0), code);
        QCOMPARE(doc.findBlockByNumber(4).userState(), 8);
        QCOMPARE(doc.findBlockByNumber(5).userState(), 0);
        QCOMPARE(ink(6, 0), QColor("#ffd60a"));
        QVERIFY(ink(7, 0).alphaF() < 1);

        // Closing the fence later rehighlights the rest incrementally.
        QTextCursor(doc.findBlockByNumber(5)).insertText("x");
        QCOMPARE(ink(6, 0), code);
        highlighter.setColors({{"foreground", QColor("white")}, {"green", QColor("red")}});
        QCOMPARE(ink(6, 0).red(), 255);
        QCOMPARE(ink(6, 0).green(), 128);
    }
};

QTEST_MAIN(EditTests)
#include "edit_tests.moc"
