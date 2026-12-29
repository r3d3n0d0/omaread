#include "book.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <sys/stat.h>

#include <algorithm>

namespace {

// Upper bounds so a hostile or non-book JSON file cannot stall or exhaust memory.
constexpr qint64 maxJsonBookBytes = 32ll * 1024 * 1024;
constexpr qint64 maxImageBytes = 16ll * 1024 * 1024;

bool isRegularFileUnder(const QString &rootCanonical, const QString &candidatePath, qint64 maxBytes) {
    if (rootCanonical.isEmpty() || candidatePath.isEmpty())
        return false;
    struct stat st {};
    const QByteArray encoded = QFile::encodeName(candidatePath);
    // Reject FIFOs, device nodes (/dev/zero), sockets and directories before opening.
    if (::stat(encoded.constData(), &st) != 0 || !S_ISREG(st.st_mode))
        return false;
    if (st.st_size <= 0 || st.st_size > maxBytes)
        return false;
    const QString canonical = QFileInfo(candidatePath).canonicalFilePath();
    if (canonical.isEmpty())
        return false;
    const QString prefix = rootCanonical.endsWith('/') ? rootCanonical : rootCanonical + '/';
    return canonical.startsWith(prefix);
}

bool isSafeRelativePath(const QString &relPath) {
    if (relPath.isEmpty() || relPath.startsWith('/') || relPath.startsWith('\\'))
        return false;
    const QString normalized = QString(relPath).replace('\\', '/');
    const QStringList parts = normalized.split('/', Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        if (part == u".." || part.contains(':'))
            return false;
    }
    return !parts.isEmpty();
}

bool isValidRasterImage(const QByteArray &data) {
    if (data.isEmpty())
        return false;
    QByteArray copy = data;
    QBuffer buffer(&copy);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    const QByteArray format = reader.format().toLower();
    return !format.isEmpty() && !format.startsWith("svg") && reader.size().isValid();
}

// Read a regular image file strictly inside the book's own folder.
QByteArray readSafeImage(const QDir &bookDir, const QString &rootCanonical, const QStringList &candidates) {
    for (const QString &candidate : candidates) {
        if (!isRegularFileUnder(rootCanonical, candidate, maxImageBytes))
            continue;
        QFile f(candidate);
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QByteArray data = f.read(maxImageBytes + 1);
        if (data.size() <= maxImageBytes && isValidRasterImage(data))
            return data;
    }
    Q_UNUSED(bookDir)
    return {};
}

QByteArray findCoverBytes(const QString &jsonPath, const QString &coverField) {
    const QFileInfo fi(jsonPath);
    const QDir dir = fi.absoluteDir();
    const QString rootCanonical = dir.canonicalPath();
    if (rootCanonical.isEmpty())
        return {};

    QStringList candidates;
    if (isSafeRelativePath(coverField)) {
        candidates << dir.filePath(coverField);
        const QString fileName = QFileInfo(coverField).fileName();
        if (isSafeRelativePath(fileName)) {
            candidates << dir.filePath(fileName)
                       << dir.filePath(QStringLiteral("covers/") + fileName);
        }
    }
    candidates << dir.filePath(QStringLiteral("cover.jpg"))
               << dir.filePath(QStringLiteral("cover.jpeg"))
               << dir.filePath(QStringLiteral("cover.png"))
               << dir.filePath(QStringLiteral("cover.webp"))
               << dir.filePath(fi.completeBaseName() + QStringLiteral(".jpg"))
               << dir.filePath(fi.completeBaseName() + QStringLiteral(".png"));

    return readSafeImage(dir, rootCanonical, candidates);
}

QByteArray findInlineImageBytes(const QString &jsonPath, const QString &imageField) {
    if (!isSafeRelativePath(imageField))
        return {};
    const QFileInfo fi(jsonPath);
    const QDir dir = fi.absoluteDir();
    const QString rootCanonical = dir.canonicalPath();
    if (rootCanonical.isEmpty())
        return {};

    QStringList candidates{dir.filePath(imageField)};
    const QString fileName = QFileInfo(imageField).fileName();
    if (isSafeRelativePath(fileName))
        candidates << dir.filePath(fileName) << dir.filePath(QStringLiteral("images/") + fileName);
    return readSafeImage(dir, rootCanonical, candidates);
}

// Validate omarchy-library JSON structure strictly:
//   books: [[id, name, abbr, chapters, firstChapter?, source?], ...]
//   chapters: [[[num, numEnd, text, marks?, spans?], ...], ...]
bool isOmarchyLibraryJson(const QJsonObject &obj) {
    const QJsonValue booksVal = obj.value(QStringLiteral("books"));
    const QJsonValue chaptersVal = obj.value(QStringLiteral("chapters"));
    if (!booksVal.isArray() || !chaptersVal.isArray())
        return false;
    const QJsonArray books = booksVal.toArray();
    const QJsonArray chapters = chaptersVal.toArray();
    if (books.isEmpty() || chapters.isEmpty())
        return false;

    const QJsonArray firstBook = books[0].toArray();
    if (firstBook.size() < 4 || !firstBook[0].isString() || firstBook[0].toString().trimmed().isEmpty()
        || !firstBook[1].isString() || firstBook[1].toString().trimmed().isEmpty()
        || !firstBook[3].isDouble() || firstBook[3].toInt() < 1)
        return false;

    for (const QJsonValue &chVal : chapters) {
        if (!chVal.isArray())
            return false;
        const QJsonArray ch = chVal.toArray();
        if (ch.isEmpty())
            continue;
        const QJsonArray passage = ch[0].toArray();
        return passage.size() >= 3 && passage[2].isString();
    }
    return false;
}

// Render a slice [from, to) of passage text with omarchy-library span style codes:
// 1/3/4 = italic, 5 = bold, 2/6 = small-caps.
QString renderLibrarySlice(const QString &text, const QJsonArray &spans, int from, int to) {
    if (to <= from)
        return {};
    struct Span {
        int start;
        int end;
        int style;
    };
    QList<Span> parsed;
    QList<int> cuts{from, to};
    for (const QJsonValue &v : spans) {
        const QJsonArray arr = v.toArray();
        if (arr.size() < 3)
            continue;
        const int a = std::clamp(arr[0].toInt(), from, to);
        const int b = std::clamp(arr[1].toInt(), from, to);
        const int st = arr[2].toInt();
        if (b <= a)
            continue;
        parsed.append({a, b, st});
        if (!cuts.contains(a))
            cuts.append(a);
        if (!cuts.contains(b))
            cuts.append(b);
    }
    std::sort(cuts.begin(), cuts.end());

    QString html;
    html.reserve(to - from + 32);
    for (int i = 0; i + 1 < cuts.size(); ++i) {
        const int a = cuts[i], b = cuts[i + 1];
        if (b <= a)
            continue;
        bool bold = false, italic = false, smallCaps = false;
        for (const Span &sp : parsed) {
            if (sp.start <= a && sp.end >= b) {
                if (sp.style == 5)
                    bold = true;
                else if (sp.style == 1 || sp.style == 3 || sp.style == 4)
                    italic = true;
                else if (sp.style == 2 || sp.style == 6)
                    smallCaps = true;
            }
        }
        if (bold)
            html += QStringLiteral("<b>");
        if (italic)
            html += QStringLiteral("<i>");
        if (smallCaps)
            html += QStringLiteral("<span style=\"font-variant: small-caps\">");
        html += text.mid(a, b - a).toHtmlEscaped();
        if (smallCaps)
            html += QStringLiteral("</span>");
        if (italic)
            html += QStringLiteral("</i>");
        if (bold)
            html += QStringLiteral("</b>");
    }
    return html;
}

// Render one passage honouring omarchy-library mark offsets:
//   0/1: paragraph, 2/5: poetry/list line at level, 3: right-aligned line,
//   4: centered line, 6: stanza break, 7..9: heading payload, 10: image, 11: blockquote.
QString renderPassage(const QString &text, const QJsonArray &marks, const QJsonArray &spans,
                      const QString &jsonPath, int bookId, QHash<QString, QByteArray> *resources,
                      int *imageCounter) {
    struct Mark {
        int offset;
        int kind;
        int level;
        QString payload;
    };

    // Image passage (kind 10): embed local image if present safely under the book's folder.
    for (const QJsonValue &mv : marks) {
        const QJsonArray m = mv.toArray();
        if (m.size() >= 4 && m[1].toInt() == 10) {
            const QString src = m[3].toString().trimmed();
            QString out;
            if (const QByteArray bytes = findInlineImageBytes(jsonPath, src); !bytes.isEmpty()) {
                const QString key = QString("img_%1_%2").arg((*imageCounter)++).arg(QFileInfo(src).fileName());
                resources->insert(key, bytes);
                out += QString("<p style=\"text-align: center\"><img src=\"%1\" alt=\"%2\"/></p>")
                           .arg(Book::resourceUrl(bookId, key), text.trimmed().toHtmlEscaped());
            }
            if (!text.trimmed().isEmpty())
                out += QString("<p style=\"text-align: center; font-style: italic\">%1</p>")
                           .arg(renderLibrarySlice(text, spans, 0, int(text.size())));
            return out;
        }
    }

    if (text.trimmed().isEmpty())
        return {};

    int quoteLevel = 0;
    QHash<int, QList<Mark>> atOffset;
    QList<int> offsets{0};
    for (const QJsonValue &mv : marks) {
        const QJsonArray m = mv.toArray();
        if (m.size() < 2)
            continue;
        const int off = std::clamp(m[0].toInt(), 0, int(text.size()));
        const int kind = m[1].toInt();
        const int level = m.size() > 2 ? m[2].toInt() : 0;
        const QString payload = m.size() > 3 ? m[3].toString().trimmed() : QString();
        if (off == 0 && kind == 11)
            quoteLevel = std::max(quoteLevel, std::max(1, level));
        if (!atOffset.contains(off))
            offsets.append(off);
        atOffset[off].append({off, kind, level, payload});
    }
    std::sort(offsets.begin(), offsets.end());

    QString html;
    QString openTag;
    bool gapBefore = false;
    auto closeBlock = [&] {
        if (!openTag.isEmpty()) {
            html += openTag;
            openTag.clear();
        }
    };

    for (int i = 0; i < offsets.size(); ++i) {
        int from = offsets[i];
        int to = i + 1 < offsets.size() ? offsets[i + 1] : int(text.size());
        const QList<Mark> here = atOffset.value(from);

        int kind = -1;
        int level = 0;
        for (const Mark &m : here) {
            if (m.kind == 6) {
                gapBefore = true;
            } else if (m.kind >= 7 && m.kind <= 9 && !m.payload.isEmpty()) {
                closeBlock();
                const QString htag = m.kind == 7 ? QStringLiteral("h3") : QStringLiteral("h4");
                html += QString("<%1>%2</%1>").arg(htag, m.payload.toHtmlEscaped());
                gapBefore = false;
            } else if (m.kind >= 0 && m.kind <= 5) {
                kind = m.kind;
                level = m.level;
            }
        }

        while (from < to && text[from].isSpace())
            ++from;
        while (to > from && text[to - 1].isSpace())
            --to;
        if (from >= to) {
            if (kind >= 0)
                closeBlock();
            continue;
        }

        const QString slice = renderLibrarySlice(text, spans, from, to);
        const QString topMargin = gapBefore ? QStringLiteral("margin-top: 0.9em; ") : QString();
        gapBefore = false;

        if (kind == 2 || kind == 5) {
            closeBlock();
            const int indent = std::max(1, level);
            html += QString("<p style=\"%1margin-left: %2em; margin-bottom: 0.15em\">%3</p>")
                        .arg(topMargin)
                        .arg(indent * 1.5, 0, 'f', 1)
                        .arg(slice);
        } else if (kind == 3) {
            closeBlock();
            html += QString("<p style=\"%1text-align: right\">%2</p>").arg(topMargin, slice);
        } else if (kind == 4) {
            closeBlock();
            html += QString("<p style=\"%1text-align: center\">%2</p>").arg(topMargin, slice);
        } else if (quoteLevel > 0) {
            closeBlock();
            html += QString("<blockquote><p style=\"%1\">%2</p></blockquote>").arg(topMargin, slice);
        } else if (kind == 0 || kind == 1 || openTag.isEmpty()) {
            closeBlock();
            if (topMargin.isEmpty())
                html += QString("<p>%1").arg(slice);
            else
                html += QString("<p style=\"%1\">%2").arg(topMargin, slice);
            openTag = QStringLiteral("</p>");
        } else {
            html += ' ' + slice;
        }
    }
    closeBlock();
    return html;
}

} // namespace

bool Book::isJsonBook(const QString &path) {
    struct stat st {};
    if (::stat(QFile::encodeName(path).constData(), &st) != 0 || !S_ISREG(st.st_mode))
        return false;
    if (st.st_size <= 0 || st.st_size > maxJsonBookBytes)
        return false;

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray data = file.read(maxJsonBookBytes + 1);
    if (data.size() > maxJsonBookBytes)
        return false;
    // Fast raw-byte pre-check avoids parsing arbitrary large JSON files.
    if (!data.contains("\"books\"") || !data.contains("\"chapters\""))
        return false;

    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
    return parseError.error == QJsonParseError::NoError && doc.isObject() && isOmarchyLibraryJson(doc.object());
}

bool Book::loadJson(Error *error) {
    struct stat st {};
    if (::stat(QFile::encodeName(path).constData(), &st) != 0 || !S_ISREG(st.st_mode)) {
        *error = Error::Unreadable;
        return false;
    }
    if (st.st_size <= 0 || st.st_size > maxJsonBookBytes) {
        *error = Error::Unsupported;
        return false;
    }

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = Error::Unreadable;
        return false;
    }
    const QByteArray data = file.read(maxJsonBookBytes + 1);
    if (data.size() > maxJsonBookBytes) {
        *error = Error::Unsupported;
        return false;
    }
    if (!data.contains("\"books\"") || !data.contains("\"chapters\"")) {
        *error = Error::Unsupported;
        return false;
    }

    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        *error = Error::Unsupported;
        return false;
    }
    const QJsonObject root = doc.object();
    if (!isOmarchyLibraryJson(root)) {
        *error = Error::Unsupported;
        return false;
    }

    const QJsonArray booksArr = root.value(QStringLiteral("books")).toArray();
    const QJsonArray chapters = root.value(QStringLiteral("chapters")).toArray();
    const QJsonObject chTitlesObj = root.value(QStringLiteral("chapterTitles")).toObject();
    const bool multiBook = booksArr.size() > 1;

    if (multiBook) {
        const QString colTitle = root.value(QStringLiteral("name")).toString().trimmed();
        if (!colTitle.isEmpty())
            title = colTitle;
    } else {
        const QJsonArray b0 = booksArr[0].toArray();
        if (b0.size() >= 2 && !b0[1].toString().trimmed().isEmpty())
            title = b0[1].toString().trimmed();
    }
    author = root.value(QStringLiteral("author")).toString().trimmed();

    if (const QByteArray cov = findCoverBytes(path, root.value(QStringLiteral("cover")).toString()); !cov.isEmpty()) {
        m_resources.insert(QStringLiteral("cover"), cov);
        m_coverPath = QStringLiteral("cover");
    }

    int chapterCursor = 0;
    int imageCounter = 0;
    for (int bIdx = 0; bIdx < booksArr.size() && chapterCursor < chapters.size(); ++bIdx) {
        const QJsonArray bEntry = booksArr[bIdx].toArray();
        if (bEntry.size() < 4)
            continue;
        const QString bookId = bEntry[0].toString().trimmed();
        const QString bookName = bEntry[1].toString().trimmed();
        const int count = std::max(0, bEntry[3].toInt());
        const int firstChapter = bEntry.size() > 4 && bEntry[4].isDouble() ? bEntry[4].toInt(1) : 1;
        const QJsonArray chTitles = chTitlesObj.value(bookId).toArray();

        bool addedBookToc = false;
        for (int localIdx = 0; localIdx < count && chapterCursor < chapters.size(); ++localIdx, ++chapterCursor) {
            const QJsonArray verses = chapters[chapterCursor].toArray();
            const QString chTitle = localIdx < chTitles.size() && !chTitles[localIdx].toString().trimmed().isEmpty()
                ? chTitles[localIdx].toString().trimmed()
                : QCoreApplication::translate("Backend", "Chapter %1").arg(firstChapter + localIdx);

            QString html;
            if (sections.isEmpty()) {
                html += QString("<h1 style=\"text-align: center\">%1</h1>").arg(title.toHtmlEscaped());
                if (!author.isEmpty())
                    html += QString("<p style=\"text-align: center; font-variant: small-caps\">%1</p>")
                                .arg(author.toHtmlEscaped());
                html += QStringLiteral("<hr/>");
            }
            if (multiBook && localIdx == 0 && !bookName.isEmpty())
                html += QString("<h2>%1</h2>").arg(bookName.toHtmlEscaped());
            if (!chTitle.isEmpty()) {
                const QString htag = multiBook ? QStringLiteral("h3") : QStringLiteral("h2");
                html += QString("<%1>%2</%1>").arg(htag, chTitle.toHtmlEscaped());
            }

            for (const QJsonValue &vv : verses) {
                const QJsonArray v = vv.toArray();
                if (v.size() < 3)
                    continue;
                const QString text = v[2].toString();
                const QJsonArray marks = v.size() > 3 ? v[3].toArray() : QJsonArray{};
                const QJsonArray spans = v.size() > 4 ? v[4].toArray() : QJsonArray{};
                html += renderPassage(text, marks, spans, path, id, &m_resources, &imageCounter);
            }

            if (!html.trimmed().isEmpty()) {
                const int sectionIdx = int(sections.size());
                sections << html;
                aspects << 0;
                reading << true;
                if (multiBook && !addedBookToc && !bookName.isEmpty()) {
                    toc << TocEntry{bookName, sectionIdx, 0, {}};
                    addedBookToc = true;
                }
                if (!chTitle.isEmpty())
                    toc << TocEntry{chTitle, sectionIdx, multiBook ? 1 : 0, {}};
            }
        }
    }

    return !sections.isEmpty();
}
