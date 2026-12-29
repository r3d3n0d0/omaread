import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// A quiet, text-first catalog view modeled on sero.library:
// Continue Reading at top, Papal Encyclicals sub-grouped by Pope (newest first,
// collapsible), Classics, and Other Books — with a calm preview pane beside it.
Item {
    id: root

    required property var books
    required property int uiSize
    required property color foreground
    required property color background
    required property color muted
    required property color edge
    required property color panel
    required property color accent
    required property color selection
    required property color selectionInk
    property string readingFont: ""
    property var coverLookup: null

    signal openBook(string path)
    signal contextMenuRequested(var book, Item item, real x, real y)

    readonly property bool editing: searchField.activeFocus
    property string query: ""
    // Keys of expanded collapsible groups. Both top-level collections start
    // folded so the library opens as a calm two-line index; searching auto-expands matches.
    property var expanded: ({})
    property int currentIndex: 0
    readonly property int count: rows.length
    readonly property var currentRow: {
        const list = rows
        const idx = currentIndex
        return idx >= 0 && idx < list.length ? list[idx] : null
    }
    readonly property var currentBook: currentRow && currentRow.type === "book" ? currentRow.book : null

    function focusSearch() {
        searchField.forceActiveFocus()
        searchField.selectAll()
    }

    function clearSearch() {
        searchField.text = ""
        root.forceActiveFocus()
    }

    function fold(str) {
        return String(str || "").normalize("NFD").replace(/[\u0300-\u036f]/g, "").toLowerCase()
    }

    function yearOf(book) {
        const m = String(book.fileName || "").match(/^(\d{4})\s*-\s*/)
        return m && m[1] !== "0000" ? m[1] : ""
    }

    function topFolderInfo(book) {
        const p = String(book.path || "")
        const m = p.match(/^(.*\/Books)\/([^/]+)\/.+$/)
        if (!m)
            return null
        return { root: m[1], name: m[2], folderPath: m[1] + "/" + m[2] }
    }

    function popeInfo(book) {
        const p = String(book.path || "")
        const m = p.match(/^(.*\/Books\/Encyclicals)\/(\d+)\s*-\s*([^/]+)\//)
        if (m) {
            return {
                order: parseInt(m[2], 10),
                key: "pope:" + parseInt(m[2], 10),
                label: book.author || ("Pope " + m[3]),
                folderPath: m[1] + "/" + m[2] + " - " + m[3],
                encRoot: m[1]
            }
        }
        const m2 = p.match(/^(.*\/Books\/Encyclicals)\//)
        if (m2) {
            const name = book.author || qsTr("Papal Encyclicals")
            return { order: 0, key: "pope:" + name, label: name, folderPath: "", encRoot: m2[1] }
        }
        return null
    }

    function resolveFolderCover(folderPath) {
        if (!folderPath || !root.coverLookup)
            return ""
        return root.coverLookup(folderPath) || ""
    }

    function matches(book, tokens) {
        if (tokens.length === 0)
            return true
        const hay = fold([book.title, book.author, book.series, book.fileName, book.path].join(" "))
        for (let i = 0; i < tokens.length; ++i) {
            if (hay.indexOf(tokens[i]) < 0)
                return false
        }
        return true
    }

    function isExpanded(key) {
        if (query.trim() !== "")
            return true
        return expanded[key] === true
    }

    function toggleGroup(key) {
        const next = Object.assign({}, expanded)
        next[key] = !isExpanded(key)
        expanded = next
    }

    function setGroupExpanded(key, open) {
        if (isExpanded(key) === open)
            return
        const next = Object.assign({}, expanded)
        next[key] = open
        expanded = next
    }

    readonly property var rows: {
        const all = root.books || []
        const tokens = fold(query).split(/\s+/).filter(w => w.length > 0)
        const searching = tokens.length > 0
        const out = []

        // 1. Continue reading (only when not searching)
        if (!searching) {
            const recent = all.filter(b => b.started && !b.finished)
                              .sort((a, b) => (b.recent || 0) - (a.recent || 0))
                              .slice(0, 5)
            if (recent.length > 0) {
                out.push({ type: "section", title: qsTr("Continue reading"), count: recent.length })
                for (let i = 0; i < recent.length; ++i)
                    out.push({ type: "book", book: recent[i], groupKey: "recent", isEncyclical: popeInfo(recent[i]) !== null, year: yearOf(recent[i]) })
            }
        }

        // Partition remaining books into Encyclicals (by Pope), top-level ~/Books/<Folder> collections, and loose root files.
        const popeMap = {}
        let encRootPath = ""
        const folderMap = {}
        const loose = []

        for (let i = 0; i < all.length; ++i) {
            const b = all[i]
            if (!matches(b, tokens))
                continue
            const pi = popeInfo(b)
            if (pi) {
                if (!encRootPath && pi.encRoot)
                    encRootPath = pi.encRoot
                if (!popeMap[pi.key])
                    popeMap[pi.key] = { key: pi.key, order: pi.order, label: pi.label, folderPath: pi.folderPath, books: [] }
                popeMap[pi.key].books.push(b)
            } else {
                const tf = topFolderInfo(b)
                if (tf) {
                    if (!folderMap[tf.name])
                        folderMap[tf.name] = { name: tf.name, folderPath: tf.folderPath, books: [] }
                    folderMap[tf.name].books.push(b)
                } else {
                    loose.push(b)
                }
            }
        }

        // 2. Papal Encyclicals (collapsible collection -> collapsible Pope sub-groups, newest first)
        const popes = Object.values(popeMap).sort((a, b) => b.order - a.order || a.label.localeCompare(b.label))
        if (popes.length > 0) {
            let totalEnc = 0
            for (let i = 0; i < popes.length; ++i)
                totalEnc += popes[i].books.length
            const encOpen = isExpanded("group:encyclicals")
            out.push({ type: "section", title: qsTr("Papal Encyclicals"), count: totalEnc })
            out.push({
                type: "group",
                key: "group:encyclicals",
                parentKey: "",
                depth: 0,
                title: qsTr("Papal Encyclicals"),
                count: totalEnc,
                span: "1740–2026",
                folderPath: encRootPath,
                expanded: encOpen
            })
            if (encOpen) {
                for (let i = 0; i < popes.length; ++i) {
                    const pg = popes[i]
                    pg.books.sort((a, b) => {
                        const ya = yearOf(a) || "0000"
                        const yb = yearOf(b) || "0000"
                        if (ya !== yb)
                            return yb.localeCompare(ya)
                        return (a.title || "").localeCompare(b.title || "")
                    })
                    const years = pg.books.map(b => yearOf(b)).filter(y => y !== "")
                    const span = years.length > 1 ? (years[years.length - 1] + "–" + years[0])
                               : years.length === 1 ? years[0] : ""
                    const open = isExpanded(pg.key)
                    out.push({
                        type: "group",
                        key: pg.key,
                        parentKey: "group:encyclicals",
                        depth: 1,
                        title: pg.label,
                        count: pg.books.length,
                        span: span,
                        folderPath: pg.folderPath,
                        expanded: open
                    })
                    if (open) {
                        for (let j = 0; j < pg.books.length; ++j)
                            out.push({ type: "book", book: pg.books[j], groupKey: pg.key, depth: 2, isEncyclical: true, year: yearOf(pg.books[j]) })
                    }
                }
            }
        }

        // 3. Every other top-level folder under ~/Books/ (Classics first, then any custom folders alphabetically)
        const folders = Object.values(folderMap).sort((a, b) => {
            if (a.name === "Classics" && b.name !== "Classics") return -1
            if (b.name === "Classics" && a.name !== "Classics") return 1
            return a.name.localeCompare(b.name)
        })
        for (let f = 0; f < folders.length; ++f) {
            const fg = folders[f]
            fg.books.sort((a, b) => (a.title || "").localeCompare(b.title || ""))
            const gKey = "folder:" + fg.name
            const open = isExpanded(gKey)
            const displayTitle = fg.name === "Classics" ? qsTr("Public-domain classics") : fg.name
            out.push({ type: "section", title: fg.name === "Classics" ? qsTr("Classics") : fg.name, count: fg.books.length })
            out.push({
                type: "group",
                key: gKey,
                parentKey: "",
                depth: 0,
                title: displayTitle,
                count: fg.books.length,
                span: "",
                folderPath: fg.folderPath,
                expanded: open
            })
            if (open) {
                for (let i = 0; i < fg.books.length; ++i)
                    out.push({ type: "book", book: fg.books[i], groupKey: gKey, depth: 1, isEncyclical: false, year: "" })
            }
        }

        // 4. Loose files in ~/Books/ root (outside any collection folder)
        if (loose.length > 0) {
            loose.sort((a, b) => (a.title || "").localeCompare(b.title || ""))
            const open = searching || expanded["group:other"] !== false
            out.push({ type: "section", title: qsTr("Other books"), count: loose.length })
            out.push({
                type: "group",
                key: "group:other",
                parentKey: "",
                depth: 0,
                title: qsTr("Library files"),
                count: loose.length,
                span: "",
                folderPath: "",
                expanded: open
            })
            if (open) {
                for (let i = 0; i < loose.length; ++i)
                    out.push({ type: "book", book: loose[i], groupKey: "group:other", depth: 1, isEncyclical: false, year: "" })
            }
        }

        return out
    }

    readonly property int matchedBooksCount: {
        const all = root.books || []
        const tokens = fold(query).split(/\s+/).filter(w => w.length > 0)
        if (tokens.length === 0)
            return all.length
        let n = 0
        for (let i = 0; i < all.length; ++i)
            if (matches(all[i], tokens))
                n++
        return n
    }

    function selectable(idx) {
        return idx >= 0 && idx < rows.length && rows[idx].type !== "section"
    }

    function firstSelectable(from) {
        for (let i = Math.max(0, from); i < rows.length; ++i)
            if (selectable(i))
                return i
        for (let i = Math.min(rows.length - 1, from); i >= 0; --i)
            if (selectable(i))
                return i
        return -1
    }

    onRowsChanged: Qt.callLater(() => {
        if (rows.length === 0) {
            currentIndex = -1
            return
        }
        // When searching, jump to the first matching book if available.
        if (query.trim() !== "") {
            for (let i = 0; i < rows.length; ++i) {
                if (rows[i].type === "book") {
                    currentIndex = i
                    catalogList.positionViewAtIndex(i, ListView.Contain)
                    return
                }
            }
        }
        if (!selectable(currentIndex))
            currentIndex = firstSelectable(Math.min(Math.max(0, currentIndex), rows.length - 1))
    })

    function step(delta) {
        if (rows.length === 0)
            return
        let idx = currentIndex
        do {
            idx += delta
        } while (idx >= 0 && idx < rows.length && !selectable(idx))
        if (selectable(idx)) {
            currentIndex = idx
            catalogList.positionViewAtIndex(idx, ListView.Contain)
        }
    }

    function move(key) {
        if (rows.length === 0)
            return
        if (key === Qt.Key_Down) {
            step(1)
        } else if (key === Qt.Key_Up) {
            step(-1)
        } else if (key === Qt.Key_Right) {
            const row = currentRow
            if (!row)
                return
            if (row.type === "group") {
                if (!row.expanded)
                    setGroupExpanded(row.key, true)
                else
                    step(1)
            }
        } else if (key === Qt.Key_Left) {
            const row = currentRow
            if (!row)
                return
            if (row.type === "group" && row.expanded && query.trim() === "") {
                setGroupExpanded(row.key, false)
            } else {
                const targetKey = row.type === "group" ? (row.parentKey || "") : (row.groupKey || "")
                if (targetKey !== "") {
                    for (let i = currentIndex - 1; i >= 0; --i) {
                        if (rows[i].type === "group" && rows[i].key === targetKey) {
                            currentIndex = i
                            catalogList.positionViewAtIndex(i, ListView.Contain)
                            break
                        }
                    }
                }
            }
        } else if (key === Qt.Key_Home) {
            currentIndex = firstSelectable(0)
            if (currentIndex >= 0)
                catalogList.positionViewAtIndex(currentIndex, ListView.Beginning)
        } else if (key === Qt.Key_End) {
            for (let i = rows.length - 1; i >= 0; --i) {
                if (selectable(i)) {
                    currentIndex = i
                    catalogList.positionViewAtIndex(i, ListView.End)
                    break
                }
            }
        } else if (key === Qt.Key_PageDown || key === Qt.Key_PageUp) {
            const jump = Math.max(1, Math.floor(catalogList.height / Math.max(28, root.uiSize * 2.6)) - 1)
            const target = key === Qt.Key_PageDown ? Math.min(rows.length - 1, currentIndex + jump)
                                                   : Math.max(0, currentIndex - jump)
            const landed = firstSelectable(target)
            if (landed >= 0) {
                currentIndex = landed
                catalogList.positionViewAtIndex(landed, ListView.Contain)
            }
        }
    }

    function activate() {
        const row = currentRow
        if (!row)
            return
        if (row.type === "group") {
            toggleGroup(row.key)
        } else if (row.type === "book" && row.book) {
            root.openBook(row.book.path)
        }
    }

    function formatProgress(book) {
        if (!book)
            return ""
        if (book.finished)
            return qsTr("Finished")
        if (!book.started)
            return ""
        const p = book.progress || 0
        return p < 0.01 ? qsTr("Started") : Math.round(p * 100) + "%"
    }

    function formatWords(words) {
        if (!words || words <= 0)
            return ""
        const mins = Math.max(1, Math.round(words / 250))
        const wStr = words >= 1000 ? (Math.round(words / 100) / 10).toFixed(1) + "k" : String(Math.round(words))
        return qsTr("%1 words  ·  ~%2 min").arg(wStr).arg(mins)
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 14

        // Top understated search bar (hairline underline, no heavy box)
        Item {
            Layout.fillWidth: true
            implicitHeight: Math.round(root.uiSize * 2.6)

            RowLayout {
                anchors.fill: parent
                spacing: 12

                TextInput {
                    id: searchField
                    objectName: "catalogSearch"
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignVCenter
                    color: root.foreground
                    selectionColor: root.selection
                    selectedTextColor: root.selectionInk
                    font.pixelSize: Math.round(root.uiSize * 1.1)
                    clip: true
                    onTextChanged: root.query = text

                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.left: parent.left
                        text: qsTr("Find by title, author, pope, or folder…")
                        color: root.muted
                        font.pixelSize: searchField.font.pixelSize
                        visible: searchField.text === ""
                    }

                    Keys.onPressed: event => {
                        if (event.key === Qt.Key_Down) {
                            root.move(Qt.Key_Down)
                            event.accepted = true
                        } else if (event.key === Qt.Key_Up) {
                            root.move(Qt.Key_Up)
                            event.accepted = true
                        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                            root.activate()
                            event.accepted = true
                        } else if (event.key === Qt.Key_Escape) {
                            if (searchField.text !== "")
                                searchField.text = ""
                            else
                                root.forceActiveFocus()
                            event.accepted = true
                        }
                    }
                }

                Label {
                    Layout.alignment: Qt.AlignVCenter
                    text: root.query.trim() === ""
                        ? qsTr("%1 books").arg(root.matchedBooksCount)
                        : qsTr("%1 matches").arg(root.matchedBooksCount)
                    color: root.muted
                    font.pixelSize: Math.round(root.uiSize * 0.88)
                }

                Label {
                    Layout.alignment: Qt.AlignVCenter
                    visible: searchField.text !== ""
                    text: qsTr("Clear")
                    color: clearMouse.containsMouse ? root.foreground : root.accent
                    font.pixelSize: Math.round(root.uiSize * 0.88)
                    MouseArea {
                        id: clearMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.clearSearch()
                    }
                }
            }

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: searchField.activeFocus ? root.accent : root.edge
                opacity: searchField.activeFocus ? 0.8 : 0.7
            }
        }

        // Main two-pane catalog + preview
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // Left pane: quiet grouped list
            ListView {
                id: catalogList
                objectName: "catalogList"
                Layout.fillWidth: true
                Layout.preferredWidth: 48
                Layout.fillHeight: true
                clip: true
                model: root.rows.length
                currentIndex: root.currentIndex
                highlightMoveDuration: 0
                keyNavigationEnabled: false
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}

                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: point => {
                        if (catalogList.indexAt(point.position.x, point.position.y + catalogList.contentY) < 0)
                            root.contextMenuRequested(null, catalogList, point.position.x, point.position.y)
                    }
                }

                delegate: Item {
                    id: rowItem
                    required property int index
                    readonly property var row: root.rows[index] || ({ type: "section" })
                    readonly property bool selected: root.currentIndex === index && row.type !== "section"

                    width: catalogList.width - 12
                    height: row.type === "section" ? Math.round(root.uiSize * 2.5)
                          : row.type === "group" ? Math.round(root.uiSize * 2.45)
                          : Math.round(root.uiSize * 3.1)

                    // Section divider (small-caps, hairline rule)
                    Item {
                        anchors.fill: parent
                        visible: rowItem.row.type === "section"

                        RowLayout {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            anchors.bottomMargin: 6
                            anchors.leftMargin: 4
                            anchors.rightMargin: 8

                            Label {
                                text: String(rowItem.row.title || "").toLocaleUpperCase()
                                color: root.muted
                                font.pixelSize: Math.round(root.uiSize * 0.76)
                                font.letterSpacing: 1.5
                                font.weight: Font.DemiBold
                                Layout.fillWidth: true
                            }
                            Label {
                                text: rowItem.row.count > 0 ? String(rowItem.row.count) : ""
                                color: root.muted
                                opacity: 0.75
                                font.pixelSize: Math.round(root.uiSize * 0.76)
                            }
                        }

                        Rectangle {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            height: 1
                            color: root.edge
                            opacity: 0.6
                        }
                    }

                    // Collapsible group row (Pope or Classics)
                    Rectangle {
                        anchors.fill: parent
                        visible: rowItem.row.type === "group"
                        color: rowItem.selected ? root.selection : "transparent"

                        Rectangle {
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            width: 2
                            height: parent.height - 10
                            color: root.selectionInk
                            visible: rowItem.selected
                        }

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 10 + (rowItem.row.depth || 0) * 16
                            anchors.rightMargin: 10
                            spacing: 8

                            Label {
                                text: rowItem.row.expanded ? "▾" : "▸"
                                color: rowItem.selected ? root.selectionInk : root.muted
                                font.pixelSize: Math.round(root.uiSize * 0.9)
                                Layout.preferredWidth: 12
                            }
                            Label {
                                text: rowItem.row.title || ""
                                color: rowItem.selected ? root.selectionInk : root.foreground
                                font.pixelSize: Math.round(root.uiSize * 0.98)
                                font.weight: Font.Medium
                                elide: Text.ElideRight
                                Layout.fillWidth: true
                            }
                            Label {
                                text: rowItem.row.span ? (rowItem.row.span + "  ·  " + rowItem.row.count) : String(rowItem.row.count || "")
                                color: rowItem.selected ? root.selectionInk : root.muted
                                font.pixelSize: Math.round(root.uiSize * 0.82)
                            }
                        }

                        MouseArea {
                            anchors.fill: parent
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            onClicked: mouse => {
                                root.currentIndex = rowItem.index
                                if (mouse.button === Qt.RightButton) {
                                    const at = mapToItem(catalogList, mouse.x, mouse.y)
                                    root.contextMenuRequested(null, catalogList, at.x, at.y)
                                } else {
                                    root.toggleGroup(rowItem.row.key)
                                }
                            }
                        }
                    }

                    // Book row (quiet text, indented under group)
                    Rectangle {
                        anchors.fill: parent
                        visible: rowItem.row.type === "book"
                        color: rowItem.selected ? root.selection : "transparent"

                        Rectangle {
                            anchors.left: parent.left
                            anchors.verticalCenter: parent.verticalCenter
                            width: 2
                            height: parent.height - 10
                            color: root.selectionInk
                            visible: rowItem.selected
                        }

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: rowItem.row.groupKey === "recent" ? 12 : (14 + (rowItem.row.depth || 1) * 14)
                            anchors.rightMargin: 10
                            spacing: 10

                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 1

                                Label {
                                    Layout.fillWidth: true
                                    text: rowItem.row.book ? rowItem.row.book.title : ""
                                    color: rowItem.selected ? root.selectionInk : root.foreground
                                    font.pixelSize: Math.round(root.uiSize * 0.98)
                                    font.weight: rowItem.selected ? Font.DemiBold : Font.Normal
                                    elide: Text.ElideRight
                                }
                                Label {
                                    Layout.fillWidth: true
                                    visible: text !== ""
                                    text: {
                                        if (!rowItem.row.book)
                                            return ""
                                        if (rowItem.row.groupKey === "recent")
                                            return rowItem.row.book.author || ""
                                        if (rowItem.row.isEncyclical)
                                            return rowItem.row.year || ""
                                        return rowItem.row.book.author || ""
                                    }
                                    color: rowItem.selected ? root.selectionInk : root.muted
                                    font.pixelSize: Math.round(root.uiSize * 0.82)
                                    elide: Text.ElideRight
                                }
                            }

                            Label {
                                readonly property string prog: root.formatProgress(rowItem.row.book)
                                visible: prog !== ""
                                text: prog
                                color: rowItem.selected ? root.selectionInk : root.muted
                                font.pixelSize: Math.round(root.uiSize * 0.8)
                            }
                        }

                        MouseArea {
                            anchors.fill: parent
                            acceptedButtons: Qt.LeftButton | Qt.RightButton
                            onClicked: mouse => {
                                root.currentIndex = rowItem.index
                                if (mouse.button === Qt.RightButton) {
                                    const at = mapToItem(catalogList, mouse.x, mouse.y)
                                    root.contextMenuRequested(rowItem.row.book, catalogList, at.x, at.y)
                                }
                            }
                            onDoubleClicked: mouse => {
                                if (mouse.button === Qt.LeftButton && rowItem.row.book) {
                                    root.currentIndex = rowItem.index
                                    root.openBook(rowItem.row.book.path)
                                }
                            }
                        }
                    }
                }
            }

            // Quiet hairline divider
            Rectangle {
                Layout.fillHeight: true
                Layout.preferredWidth: 1
                Layout.leftMargin: 12
                Layout.rightMargin: 28
                color: root.edge
                opacity: 0.65
            }

            // Right pane: calm editorial book / group preview
            Item {
                Layout.fillWidth: true
                Layout.preferredWidth: 52
                Layout.fillHeight: true

                // Preview for a selected book
                ColumnLayout {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.rightMargin: 12
                    spacing: 16
                    visible: root.currentBook !== null

                    readonly property var book: root.currentBook || ({})
                    readonly property string bookYear: root.currentBook ? root.yearOf(root.currentBook) : ""
                    readonly property bool hasCover: Boolean(book.cover && book.cover !== "")

                    // Real cover image when available (Classics / EPUBs)
                    Rectangle {
                        visible: parent.hasCover
                        Layout.alignment: Qt.AlignLeft
                        Layout.preferredHeight: Math.min(260, Math.round(root.height * 0.36))
                        Layout.preferredWidth: Math.round(Layout.preferredHeight * (parent.book.aspect > 0 ? parent.book.aspect : 0.67))
                        color: "transparent"
                        border.width: 1
                        border.color: root.edge

                        Image {
                            anchors.fill: parent
                            anchors.margins: 1
                            source: parent.parent.book.cover || ""
                            fillMode: Image.PreserveAspectFit
                            asynchronous: true
                            smooth: true
                        }
                    }

                    // Understated small-caps byline (Pope / Author)
                    Label {
                        Layout.fillWidth: true
                        visible: text !== ""
                        text: String(parent.book.author || "").toLocaleUpperCase()
                        color: root.muted
                        font.pixelSize: Math.round(root.uiSize * 0.82)
                        font.letterSpacing: 1.6
                        font.weight: Font.DemiBold
                        wrapMode: Text.Wrap
                    }

                    // Hairline rule above title (missal / editorial touch when no cover)
                    Rectangle {
                        visible: !parent.hasCover
                        Layout.preferredWidth: 48
                        Layout.preferredHeight: 1
                        color: root.accent
                        opacity: 0.75
                    }

                    // Title
                    Label {
                        Layout.fillWidth: true
                        text: parent.book.title || ""
                        color: root.foreground
                        font.family: root.readingFont !== "" ? root.readingFont : font.family
                        font.pixelSize: Math.round(root.uiSize * 1.85)
                        font.weight: Font.DemiBold
                        wrapMode: Text.Wrap
                        lineHeight: 1.18
                    }

                    // Series & Year line
                    Label {
                        Layout.fillWidth: true
                        visible: text !== ""
                        text: [
                            parent.bookYear,
                            parent.book.series ? (parent.book.series + (parent.book.seriesIndex > 0 ? "  ·  No. " + Math.round(parent.book.seriesIndex) : "")) : ""
                        ].filter(t => t !== "").join("   ·   ")
                        color: root.muted
                        font.pixelSize: Math.round(root.uiSize * 0.95)
                        wrapMode: Text.Wrap
                    }

                    // Length & reading progress
                    Label {
                        Layout.fillWidth: true
                        visible: text !== ""
                        text: [
                            root.formatWords(parent.book.length),
                            root.formatProgress(parent.book)
                        ].filter(t => t !== "").join("   ·   ")
                        color: root.muted
                        font.pixelSize: Math.round(root.uiSize * 0.88)
                        wrapMode: Text.Wrap
                    }

                    // Subtle hairline open button
                    Rectangle {
                        Layout.topMargin: 8
                        implicitWidth: openLabel.implicitWidth + 32
                        implicitHeight: Math.round(root.uiSize * 2.5)
                        color: openArea.containsMouse ? root.selection : "transparent"
                        border.width: 1
                        border.color: openArea.containsMouse ? root.accent : root.edge

                        Label {
                            id: openLabel
                            anchors.centerIn: parent
                            text: parent.parent.book.started && !parent.parent.book.finished
                                ? qsTr("Continue reading")
                                : qsTr("Open")
                            color: openArea.containsMouse ? root.selectionInk : root.foreground
                            font.pixelSize: Math.round(root.uiSize * 0.95)
                            font.letterSpacing: 0.5
                        }

                        MouseArea {
                            id: openArea
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: if (root.currentBook) root.openBook(root.currentBook.path)
                        }
                    }

                    Label {
                        text: qsTr("Enter to open  ·  / to filter  ·  ← → to fold  ·  V to change view")
                        color: root.muted
                        opacity: 0.75
                        font.pixelSize: Math.round(root.uiSize * 0.8)
                        Layout.topMargin: 12
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                }

                // Preview for a selected Pope / Collection group header
                ColumnLayout {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.rightMargin: 12
                    spacing: 14
                    visible: root.currentRow !== null && root.currentRow.type === "group"

                    readonly property string groupCover: root.currentRow && root.currentRow.type === "group"
                        ? root.resolveFolderCover(root.currentRow.folderPath) : ""

                    Rectangle {
                        visible: parent.groupCover !== ""
                        Layout.alignment: Qt.AlignLeft
                        Layout.preferredHeight: Math.min(280, Math.round(root.height * 0.42))
                        Layout.preferredWidth: Math.round(Layout.preferredHeight * 0.67)
                        color: "transparent"
                        border.width: 1
                        border.color: root.edge

                        Image {
                            anchors.fill: parent
                            anchors.margins: 1
                            source: parent.parent.groupCover
                            fillMode: Image.PreserveAspectFit
                            asynchronous: true
                            smooth: true
                        }
                    }

                    Label {
                        text: qsTr("COLLECTION").toLocaleUpperCase()
                        color: root.muted
                        font.pixelSize: Math.round(root.uiSize * 0.78)
                        font.letterSpacing: 1.6
                        font.weight: Font.DemiBold
                    }

                    Rectangle {
                        visible: parent.groupCover === ""
                        Layout.preferredWidth: 48
                        Layout.preferredHeight: 1
                        color: root.accent
                        opacity: 0.75
                    }

                    Label {
                        Layout.fillWidth: true
                        text: root.currentRow ? (root.currentRow.title || "") : ""
                        color: root.foreground
                        font.family: root.readingFont !== "" ? root.readingFont : font.family
                        font.pixelSize: Math.round(root.uiSize * 1.85)
                        font.weight: Font.DemiBold
                        wrapMode: Text.Wrap
                    }

                    Label {
                        text: {
                            if (!root.currentRow)
                                return ""
                            const parts = []
                            if (root.currentRow.span)
                                parts.push(root.currentRow.span)
                            parts.push(qsTr("%1 works").arg(root.currentRow.count || 0))
                            return parts.join("   ·   ")
                        }
                        color: root.muted
                        font.pixelSize: Math.round(root.uiSize * 0.95)
                    }

                    Label {
                        text: root.currentRow && root.currentRow.expanded
                            ? qsTr("Enter or ← to collapse  ·  ↓ to browse")
                            : qsTr("Enter or → to expand")
                        color: root.muted
                        opacity: 0.75
                        font.pixelSize: Math.round(root.uiSize * 0.82)
                        Layout.topMargin: 8
                    }
                }
            }
        }
    }
}
