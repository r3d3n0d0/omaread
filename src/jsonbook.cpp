#include "book.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace {

// Render plain text with [start, end, style] spans ("i", "b", "sc") and
// optional [^N] footnote markers into safe HTML for omaread's rich-text view.
QString renderStructuredText(const QString &text, const QJsonArray &spans, int sectionIndex,
                             const QJsonObject &footnotes, QHash<QString, QString> *outNotes) {
    struct Span {
        int start;
        int end;
        QString style;
    };
    QList<Span> parsed;
    QList<int> cuts{0, int(text.size())};
    for (const QJsonValue &v : spans) {
        const QJsonArray arr = v.toArray();
        if (arr.size() < 3)
            continue;
        const int a = std::clamp(arr[0].toInt(), 0, int(text.size()));
        const int b = std::clamp(arr[1].toInt(), 0, int(text.size()));
        const QString st = arr[2].toString();
        if (b <= a || st.isEmpty())
            continue;
        parsed.append({a, b, st});
        if (!cuts.contains(a))
            cuts.append(a);
        if (!cuts.contains(b))
            cuts.append(b);
    }
    std::sort(cuts.begin(), cuts.end());

    QString html;
    html.reserve(text.size() + 64);
    for (int i = 0; i + 1 < cuts.size(); ++i) {
        const int a = cuts[i], b = cuts[i + 1];
        if (b <= a)
            continue;
        bool italic = false, bold = false, smallCaps = false;
        for (const Span &sp : parsed) {
            if (sp.start <= a && sp.end >= b) {
                if (sp.style == u"i")
                    italic = true;
                else if (sp.style == u"b")
                    bold = true;
                else if (sp.style == u"sc")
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

    // Replace inline [^N] markers with interactive omaread footnote links.
    static const QRegularExpression fnRe(QStringLiteral(R"(\[\^(\d+)\])"));
    QString linked;
    qsizetype pos = 0;
    auto it = fnRe.globalMatch(html);
    while (it.hasNext()) {
        const auto m = it.next();
        linked += html.mid(pos, m.capturedStart() - pos);
        const QString num = m.captured(1);
        if (footnotes.contains(num)) {
            const QString frag = QStringLiteral("fn") + num;
            const QString key = QString("%1#%2").arg(sectionIndex).arg(frag);
            if (!outNotes->contains(key)) {
                const QString body = footnotes.value(num).toString().toHtmlEscaped();
                outNotes->insert(key, QString("<p><b>%1.</b> %2</p>").arg(num, body));
            }
            linked += QString("<a href=\"omaread:%1#%2\"><sup>[%3]</sup></a>").arg(sectionIndex).arg(frag, num);
        } else {
            linked += QString("<sup>[%1]</sup>").arg(num);
        }
        pos = m.capturedEnd();
    }
    linked += html.mid(pos);
    return linked;
}

// Render omarchy-library passage text with numeric span style codes:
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

QByteArray findCoverBytes(const QString &jsonPath, const QString &coverField) {
    const QFileInfo fi(jsonPath);
    const QDir dir = fi.absoluteDir();
    QStringList candidates;
    if (!coverField.isEmpty()) {
        if (QFileInfo(coverField).isAbsolute())
            candidates << coverField;
        else {
            candidates << dir.filePath(coverField)
                       << dir.filePath(QStringLiteral("../") + coverField)
                       << dir.filePath(QStringLiteral("../../") + coverField);
            const QString fileName = QFileInfo(coverField).fileName();
            candidates << dir.filePath(fileName)
                       << dir.filePath(QStringLiteral("covers/") + fileName)
                       << dir.filePath(QStringLiteral("../covers/") + fileName);
        }
    }
    candidates << dir.filePath(QStringLiteral("cover.jpg"))
               << dir.filePath(QStringLiteral("cover.png"))
               << dir.filePath(fi.completeBaseName() + QStringLiteral(".jpg"))
               << dir.filePath(fi.completeBaseName() + QStringLiteral(".png"));

    for (const QString &cand : candidates) {
        QFile f(cand);
        if (f.exists() && f.open(QIODevice::ReadOnly))
            return f.readAll();
    }
    return {};
}

// Structured-section book JSON: { title, author?, subtitle?, date?, series?, series_index?,
// sections: [{ title, level?, blocks: [{ type?, paragraph?, text, spans? }] }], footnotes? }.
bool isStructuredBookJson(const QJsonObject &obj) {
    if (obj.value(QStringLiteral("title")).toString().trimmed().isEmpty())
        return false;
    const QJsonArray sections = obj.value(QStringLiteral("sections")).toArray();
    if (sections.isEmpty())
        return false;
    return sections[0].toObject().value(QStringLiteral("blocks")).isArray();
}

// omarchy-library JSON: { id, author, cover?, books: [...], chapterTitles: {...}, chapters: [...] }.
bool isOmarchyLibraryJson(const QJsonObject &obj) {
    return obj.contains(QStringLiteral("chapters")) && obj.value(QStringLiteral("chapters")).isArray()
        && obj.contains(QStringLiteral("books")) && obj.value(QStringLiteral("books")).isArray();
}

} // namespace

bool Book::isJsonBook(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray head = file.read(4096);
    if (head.contains("\"sections\"") && head.contains("\"blocks\"") && head.contains("\"title\""))
        return true;
    if (head.contains("\"chapters\"") && head.contains("\"books\""))
        return true;
    // Long metadata headers (such as chapterTitles) can push chapters/sections past 4 KB.
    if (file.size() <= 8 * 1024 * 1024) {
        const QJsonDocument doc = QJsonDocument::fromJson(head + file.readAll());
        if (doc.isObject())
            return isStructuredBookJson(doc.object()) || isOmarchyLibraryJson(doc.object());
    }
    return false;
}

bool Book::readJsonSeries(const QString &path, QString *series, double *index) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray data = file.size() <= 8 * 1024 * 1024 ? file.readAll() : file.read(4096);
    const QJsonDocument doc = QJsonDocument::fromJson(data);
    if (!doc.isObject())
        return false;
    const QJsonObject obj = doc.object();
    if (!isStructuredBookJson(obj) && !isOmarchyLibraryJson(obj))
        return false;
    const QString s = obj.value(QStringLiteral("series")).toString().trimmed();
    if (!s.isEmpty()) {
        *series = s;
        *index = obj.value(QStringLiteral("series_index")).toDouble(0);
    }
    return true;
}

bool Book::loadJson(Error *error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        *error = Error::Unreadable;
        return false;
    }
    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        *error = Error::Unsupported;
        return false;
    }
    const QJsonObject root = doc.object();

    if (isStructuredBookJson(root)) {
        const QString docTitle = root.value(QStringLiteral("title")).toString().trimmed();
        if (!docTitle.isEmpty())
            title = docTitle;
        author = root.value(QStringLiteral("author")).toString().trimmed();
        series = root.value(QStringLiteral("series")).toString().trimmed();
        seriesIndex = root.value(QStringLiteral("series_index")).toDouble(0);

        const QString subtitle = root.value(QStringLiteral("subtitle")).toString().trimmed();
        const QString date = root.value(QStringLiteral("date")).toString().trimmed();
        const QJsonObject footnotes = root.value(QStringLiteral("footnotes")).toObject();
        const QJsonArray secArr = root.value(QStringLiteral("sections")).toArray();

        if (const QByteArray cov = findCoverBytes(path, root.value(QStringLiteral("cover")).toString()); !cov.isEmpty()) {
            m_resources.insert(QStringLiteral("cover"), cov);
            m_coverPath = QStringLiteral("cover");
        }

        for (int sIdx = 0; sIdx < secArr.size(); ++sIdx) {
            const QJsonObject secObj = secArr[sIdx].toObject();
            const QString secTitle = secObj.value(QStringLiteral("title")).toString().trimmed();
            const int level = std::max(1, secObj.value(QStringLiteral("level")).toInt(1));
            const QJsonArray blocks = secObj.value(QStringLiteral("blocks")).toArray();

            QString html;
            if (sIdx == 0) {
                html += QString("<h1 style=\"text-align: center\">%1</h1>").arg(title.toHtmlEscaped());
                if (!subtitle.isEmpty())
                    html += QString("<p style=\"text-align: center; font-style: italic\">%1</p>").arg(subtitle.toHtmlEscaped());
                QStringList byline;
                if (!author.isEmpty())
                    byline << author.toHtmlEscaped();
                if (!date.isEmpty())
                    byline << date.toHtmlEscaped();
                if (!byline.isEmpty())
                    html += QString("<p style=\"text-align: center; font-variant: small-caps\">%1</p>")
                                .arg(byline.join(QStringLiteral(" &middot; ")));
                html += QStringLiteral("<hr/>");
            }
            if (!secTitle.isEmpty() && !(sIdx == 0 && secTitle.compare(title, Qt::CaseInsensitive) == 0)) {
                const QString htag = level <= 1 ? QStringLiteral("h2") : QStringLiteral("h3");
                html += QString("<%1>%2</%1>").arg(htag, secTitle.toHtmlEscaped());
            }

            const int sectionIdx = int(sections.size());
            for (const QJsonValue &bv : blocks) {
                const QJsonObject blk = bv.toObject();
                const QString btype = blk.value(QStringLiteral("type")).toString(QStringLiteral("paragraph"));
                const QString text = blk.value(QStringLiteral("text")).toString();
                if (text.trimmed().isEmpty())
                    continue;
                const QJsonArray spans = blk.value(QStringLiteral("spans")).toArray();
                const QString rendered = renderStructuredText(text, spans, sectionIdx, footnotes, &notes);

                if (btype == u"heading") {
                    html += QString("<h3>%1</h3>").arg(rendered);
                } else if (btype == u"salutation" || btype == u"closing" || btype == u"epigraph") {
                    html += QString("<p style=\"font-style: italic\">%1</p>").arg(rendered);
                } else if (btype == u"quote") {
                    html += QString("<blockquote><p>%1</p></blockquote>").arg(rendered);
                } else {
                    const QJsonValue pval = blk.value(QStringLiteral("paragraph"));
                    if (!pval.isNull() && pval.isDouble()) {
                        const int pnum = pval.toInt();
                        html += QString("<p id=\"p%1\"><b>%1.</b>&nbsp;%2</p>").arg(pnum).arg(rendered);
                    } else {
                        html += QString("<p>%1</p>").arg(rendered);
                    }
                }
            }

            if (!html.trimmed().isEmpty()) {
                sections << html;
                aspects << 0;
                reading << true;
                if (!secTitle.isEmpty())
                    toc << TocEntry{secTitle, sectionIdx, std::max(0, level - 1), {}};
            }
        }
        return !sections.isEmpty();
    }

    if (isOmarchyLibraryJson(root)) {
        const QJsonArray booksArr = root.value(QStringLiteral("books")).toArray();
        QString bookId = root.value(QStringLiteral("id")).toString();
        if (!booksArr.isEmpty()) {
            const QJsonArray b0 = booksArr[0].toArray();
            if (b0.size() >= 2) {
                if (!b0[0].toString().isEmpty())
                    bookId = b0[0].toString();
                if (!b0[1].toString().isEmpty())
                    title = b0[1].toString();
            }
        }
        author = root.value(QStringLiteral("author")).toString().trimmed();

        if (const QByteArray cov = findCoverBytes(path, root.value(QStringLiteral("cover")).toString()); !cov.isEmpty()) {
            m_resources.insert(QStringLiteral("cover"), cov);
            m_coverPath = QStringLiteral("cover");
        }

        const QJsonObject chTitlesObj = root.value(QStringLiteral("chapterTitles")).toObject();
        const QJsonArray chTitles = chTitlesObj.value(bookId).toArray();
        const QJsonArray chapters = root.value(QStringLiteral("chapters")).toArray();

        for (int cIdx = 0; cIdx < chapters.size(); ++cIdx) {
            const QJsonArray verses = chapters[cIdx].toArray();
            const QString chTitle = cIdx < chTitles.size()
                ? chTitles[cIdx].toString().trimmed()
                : QString("Chapter %1").arg(cIdx + 1);

            QString html;
            if (cIdx == 0) {
                html += QString("<h1 style=\"text-align: center\">%1</h1>").arg(title.toHtmlEscaped());
                if (!author.isEmpty())
                    html += QString("<p style=\"text-align: center; font-variant: small-caps\">%1</p>")
                                .arg(author.toHtmlEscaped());
                html += QStringLiteral("<hr/>");
            }
            if (!chTitle.isEmpty())
                html += QString("<h2>%1</h2>").arg(chTitle.toHtmlEscaped());

            for (const QJsonValue &vv : verses) {
                const QJsonArray v = vv.toArray();
                if (v.size() < 3)
                    continue;
                const QString text = v[2].toString();
                if (text.trimmed().isEmpty())
                    continue;
                const QJsonArray marks = v.size() > 3 ? v[3].toArray() : QJsonArray{};
                const QJsonArray spans = v.size() > 4 ? v[4].toArray() : QJsonArray{};

                bool isQuote = false;
                bool isCentered = false;
                QStringList headings;
                struct LineMark {
                    int offset;
                    bool poetry;
                    int indent;
                };
                QList<LineMark> lineMarks;
                QSet<int> stanzaBreaks;
                const int textLen = int(text.size());

                for (const QJsonValue &mv : marks) {
                    const QJsonArray m = mv.toArray();
                    if (m.size() < 2)
                        continue;
                    const int off = std::clamp(m[0].toInt(), 0, textLen);
                    const int kind = m[1].toInt();
                    if (kind >= 7 && kind <= 9 && m.size() >= 4) {
                        const QString payload = m[3].toString().trimmed();
                        if (!payload.isEmpty())
                            headings << payload;
                    } else if (kind == 11) {
                        isQuote = true;
                    } else if (kind == 2 || kind == 5) {
                        const int indent = m.size() >= 3 ? std::max(0, m[2].toInt()) : 0;
                        lineMarks.append({off, true, indent});
                    } else if (kind == 0) {
                        lineMarks.append({off, false, 0});
                    } else if (kind == 6) {
                        stanzaBreaks.insert(off);
                    } else if (kind == 4) {
                        isCentered = true;
                    }
                }

                const bool hasPoetry = std::any_of(lineMarks.begin(), lineMarks.end(),
                                                   [](const LineMark &lm) { return lm.poetry; });

                if (hasPoetry) {
                    const double baseEm = isQuote ? 1.5 : 1.0;
                    const bool hadHeading = !headings.isEmpty();
                    for (const QString &h : headings) {
                        html += QString("<h3 style=\"margin-left: %1qe; margin-top: 1qe; margin-bottom: 0.2qe; font-size: 1qe\">%2</h3>")
                                    .arg(QString::number(baseEm, 'g', 4), h.toHtmlEscaped());
                    }

                    std::stable_sort(lineMarks.begin(), lineMarks.end(),
                                     [](const LineMark &a, const LineMark &b) { return a.offset < b.offset; });
                    // Collapse duplicate offsets (keeping the last mark at each offset) and drop past-end marks.
                    QList<LineMark> segs;
                    for (const LineMark &lm : lineMarks) {
                        if (lm.offset >= textLen)
                            continue;
                        if (!segs.isEmpty() && segs.last().offset == lm.offset)
                            segs.last() = lm;
                        else
                            segs.append(lm);
                    }
                    if (!segs.isEmpty() && segs.first().offset > 0)
                        segs.prepend({0, false, 0});

                    struct RenderedLine {
                        bool poetry;
                        int indent;
                        bool stanzaBreak;
                        QString html;
                    };
                    QList<RenderedLine> lines;
                    for (int i = 0; i < segs.size(); ++i) {
                        int a = segs[i].offset;
                        int b = (i + 1 < segs.size()) ? segs[i + 1].offset : textLen;
                        while (a < b && text[a].isSpace())
                            ++a;
                        while (b > a && text[b - 1].isSpace())
                            --b;
                        if (b <= a)
                            continue;
                        lines.append({segs[i].poetry, segs[i].indent, stanzaBreaks.contains(segs[i].offset),
                                      renderLibrarySlice(text, spans, a, b)});
                    }

                    // Normalize omarchy-library indent codes:
                    // 1) Standard Ebooks verse blocks mark line 0 with indent=1 and all following lines
                    //    with indent=0 (block-opener flag, not a first-line indent) -> all flush (0).
                    // 2) Otherwise subtract the minimum poetry indent in the stanza so base lines sit at 0
                    //    and explicit sub-indents (e.g. bob-and-wheel, Rossetti canzoni) preserve relative steps.
                    QList<int> poetryIndents;
                    for (const RenderedLine &ln : lines)
                        if (ln.poetry)
                            poetryIndents << ln.indent;
                    const bool openerFlag = poetryIndents.size() >= 2 && poetryIndents[0] == 1
                        && std::all_of(poetryIndents.begin() + 1, poetryIndents.end(),
                                       [](int v) { return v == 0; });
                    const int minIndent = poetryIndents.isEmpty()
                        ? 0
                        : *std::min_element(poetryIndents.begin(), poetryIndents.end());

                    for (int i = 0; i < lines.size(); ++i) {
                        const RenderedLine &ln = lines[i];
                        if (!ln.poetry) {
                            html += QString("<p>%1</p>").arg(ln.html);
                            continue;
                        }
                        const int rel = openerFlag ? 0 : std::max(0, ln.indent - minIndent);
                        double startEm = baseEm;
                        if (rel == 1)
                            startEm = baseEm + 2.5;
                        else if (rel == 2)
                            startEm = baseEm + 5.5;
                        else if (rel >= 3)
                            startEm = baseEm + 5.5 + (rel - 2) * 2.5;
                        const double marginLeft = startEm + 1.0; // paired with -1qe hanging indent
                        const double topMargin = ln.stanzaBreak ? 0.8
                                               : (i == 0 ? (hadHeading ? 0.2 : 0.45) : 0.0);
                        const double bottomMargin = (i + 1 == lines.size()) ? 0.9 : 0.0;
                        html += QString("<div style=\"margin-left: %1qe; text-indent: -1qe; margin-top: %2qe; margin-bottom: %3qe\">%4</div>")
                                    .arg(QString::number(marginLeft, 'g', 4),
                                         QString::number(topMargin, 'g', 4),
                                         QString::number(bottomMargin, 'g', 4),
                                         ln.html);
                    }
                } else {
                    const bool hadHeading = !headings.isEmpty();
                    for (const QString &h : headings)
                        html += QString("<h3 style=\"margin-top: 1qe; margin-bottom: 0.2qe; font-size: 1qe\">%1</h3>")
                                    .arg(h.toHtmlEscaped());
                    const QString rendered = renderLibrarySlice(text, spans, 0, textLen);
                    if (isQuote)
                        html += QString("<blockquote><p>%1</p></blockquote>").arg(rendered);
                    else if (isCentered)
                        html += QString("<p style=\"text-align: center\">%1</p>").arg(rendered);
                    else if (hadHeading)
                        html += QString("<p style=\"margin-top: 0.2qe\">%1</p>").arg(rendered);
                    else
                        html += QString("<p>%1</p>").arg(rendered);
                }
            }

            if (!html.trimmed().isEmpty()) {
                const int sectionIdx = int(sections.size());
                sections << html;
                aspects << 0;
                reading << true;
                if (!chTitle.isEmpty())
                    toc << TocEntry{chTitle, sectionIdx, 0, {}};
            }
        }
        return !sections.isEmpty();
    }

    *error = Error::Unsupported;
    return false;
}
