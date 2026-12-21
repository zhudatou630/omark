#include "backend.h"

#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>

namespace {
// Keep a fingerprint rather than putting document excerpts into the recent-file list.
constexpr int sampleSize = 96;
QString fingerprint(QStringView text, int start) {
    const auto sample = text.sliced(start).left(sampleSize);
    return QString::number(qHash(sample, 0), 16);
}

QString fingerprint(const QTextDocument *doc, int start) {
    // Match toRawText(), including frame markers but excluding the final separator.
    const int size = qMin(sampleSize, doc->characterCount() - 1 - start);
    const auto block = doc->findBlock(start);
    if (start + size < block.position() + block.length()) {
        QTextCursor cursor(block);
        cursor.setPosition(start);
        cursor.setPosition(start + size, QTextCursor::KeepAnchor);
        return fingerprint(cursor.selectedText(), 0);
    }
    QChar sample[sampleSize];
    for (int i = 0; i < size; ++i)
        sample[i] = doc->characterAt(start + i);
    return fingerprint(QStringView(sample, size), 0);
}
}

QVariantMap Backend::anchor(QQuickTextDocument *target, int pos) const {
    const auto *doc = target->textDocument();
    pos = qBound(0, pos, doc->characterCount() - 1);
    auto block = doc->findBlock(pos);
    // Table and frame boundaries end blocks but not raw-text paragraphs.
    while (block.position() > 0 && doc->characterAt(block.position() - 1) != QChar::ParagraphSeparator)
        block = block.previous();
    const int start = block.position();
    return {{"pos", pos}, {"column", pos - start}, {"key", fingerprint(doc, start)}};
}

int Backend::locate(QQuickTextDocument *target, const QVariantMap &anchor) const {
    // A saved source position can be restored without constructing the editor.
    const auto *doc = target ? target->textDocument() : nullptr;
    const auto source = doc ? QString() : editorText().replace('\n', QChar::ParagraphSeparator);
    const int pos = qBound(0, anchor.value("pos").toInt(), doc ? doc->characterCount() - 1 : int(source.size()));
    const int column = qBound(0, anchor.value("column").toInt(), pos);
    const auto key = anchor.value("key").toString();
    if (key.isEmpty() || (doc ? fingerprint(doc, pos - column) : fingerprint(source, pos - column)) == key)
        return pos;
    const auto text = doc ? doc->toRawText() : source;
    int nearest = -1;
    for (int i = 0;;) {
        if (fingerprint(text, i) == key && (nearest < 0 || qAbs(i + column - pos) < qAbs(nearest - pos)))
            nearest = i + column;
        if (nearest >= 0 && i + column >= pos) break;
        const auto end = text.indexOf(QChar::ParagraphSeparator, i);
        if (end < 0) break;
        i = end + 1;
    }
    return nearest < 0 ? pos : qMin(nearest, int(text.size()));
}
