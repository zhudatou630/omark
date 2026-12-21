#pragma once

#include <QImage>
#include <QHash>
#include <QList>
#include <QByteArray>

// Called only by the file worker. Empty results leave the source visible.
QHash<QByteArray, QImage> renderMath(const QList<QByteArray> &expressions, const QHash<QByteArray, QImage> &cached = {});
QImage renderDrawing(const QByteArray &source, bool mermaid);
