#include "GalleryWidget.h"

#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QIcon>
#include <QNetworkReply>
#include <QPixmap>
#include <QSaveFile>
#include <QSettings>
#include <QSplitter>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <memory>

namespace lumix {

GalleryWidget::GalleryWidget(LumixClient *client, QWidget *parent)
    : QWidget(parent), m_client(client) {
    auto *root = new QVBoxLayout(this);

    // Top bar
    auto *topRow = new QHBoxLayout();
    m_refreshBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("view-refresh")), tr("Refresh SD Card"), this);
    m_filterCombo = new QComboBox(this);
    m_filterCombo->addItems({tr("All Media"), tr("Photos (JPG)"), tr("RAW (RW2)"), tr("Videos (MP4/MOV)")});

    const QString defaultDir = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation) + QStringLiteral("/LumiRelay");
    m_destDirEdit = new QLineEdit(defaultDir, this);
    m_destDirEdit->setPlaceholderText(tr("Download folder..."));
    auto *browseBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("folder-open")), tr("Folder..."), this);

    m_dlSelectedBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("download")), tr("Download Selected"), this);
    m_dlAllBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("folder-download")), tr("Download All New"), this);

    m_selectModeBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("edit-select")), tr("Select Multiple"), this);
    m_selectModeBtn->setCheckable(true);
    m_selectModeBtn->setToolTip(tr("Toggle checkboxes on gallery items to pick multiple photos for batch download"));

    m_selectAllBtn = new QPushButton(tr("All"), this);
    m_clearSelBtn = new QPushButton(tr("Clear"), this);
    m_selectAllBtn->setVisible(false);
    m_clearSelBtn->setVisible(false);

    m_downloadFormatCombo = new QComboBox(this);
    m_downloadFormatCombo->setToolTip(tr("Available download formats for the selected media"));
    updateDownloadFormatOptions();

    topRow->addWidget(m_refreshBtn);
    topRow->addWidget(m_filterCombo);
    topRow->addWidget(m_selectModeBtn);
    topRow->addWidget(m_selectAllBtn);
    topRow->addWidget(m_clearSelBtn);
    topRow->addWidget(new QLabel(tr("Save to:"), this));
    topRow->addWidget(m_destDirEdit, 1);
    topRow->addWidget(browseBtn);
    topRow->addWidget(m_downloadFormatCombo);
    topRow->addWidget(m_dlSelectedBtn);
    topRow->addWidget(m_dlAllBtn);
    root->addLayout(topRow);

    // Main splitter: Thumbnail grid (+ pagination bar) + Preview & Metadata
    m_splitter = new QSplitter(Qt::Horizontal, this);

    auto *leftPane = new QWidget(m_splitter);
    auto *leftLayout = new QVBoxLayout(leftPane);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(4);

    m_grid = new QListWidget(leftPane);
    m_grid->setViewMode(QListView::IconMode);
    m_grid->setIconSize(QSize(160, 112));
    m_grid->setGridSize(QSize(184, 150));
    m_grid->setResizeMode(QListView::Adjust);
    m_grid->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_grid->setMovement(QListView::Static);
    m_grid->setSpacing(6);
    leftLayout->addWidget(m_grid, 1);

    m_pageBar = new QWidget(leftPane);
    auto *pageLayout = new QHBoxLayout(m_pageBar);
    pageLayout->setContentsMargins(0, 2, 0, 2);
    pageLayout->setSpacing(6);
    m_prevPageBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("go-previous")), tr("Previous"), m_pageBar);
    m_nextPageBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("go-next")), tr("Next"), m_pageBar);
    m_pageLabel = new QLabel(m_pageBar);
    m_showAllBtn = new QPushButton(tr("Show All"), m_pageBar);
    m_showAllBtn->setCheckable(true);
    m_showAllBtn->setToolTip(tr("Show all matching items at once instead of 18 per page"));
    pageLayout->addWidget(m_prevPageBtn);
    pageLayout->addWidget(m_pageLabel);
    pageLayout->addWidget(m_nextPageBtn);
    pageLayout->addStretch(1);
    pageLayout->addWidget(m_showAllBtn);
    m_pageBar->setVisible(false);
    leftLayout->addWidget(m_pageBar);

    auto *rightPane = new QWidget(m_splitter);
    auto *rightLayout = new QVBoxLayout(rightPane);
    m_previewLabel = new QLabel(tr("Select an item to preview"), rightPane);
    m_previewLabel->setAlignment(Qt::AlignCenter);
    m_previewLabel->setMinimumSize(280, 200);
    m_previewLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    m_previewLabel->setFrameShape(QFrame::StyledPanel);
    m_previewLabel->installEventFilter(this);

    m_metaLabel = new QLabel(rightPane);
    m_metaLabel->setWordWrap(true);
    m_metaLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);

    rightLayout->addWidget(m_previewLabel, 1);
    rightLayout->addWidget(m_metaLabel);

    m_splitter->addWidget(leftPane);
    m_splitter->addWidget(rightPane);
    m_splitter->setStretchFactor(0, 3);
    m_splitter->setStretchFactor(1, 2);
    root->addWidget(m_splitter, 1);

    // Bottom transfer progress bar
    auto *botRow = new QHBoxLayout();
    m_statusLabel = new QLabel(tr("Click 'Refresh SD Card' to list photos & videos via UPnP."), this);
    m_progress = new QProgressBar(this);
    m_progress->setVisible(false);
    m_progress->setMaximumWidth(260);
    botRow->addWidget(m_statusLabel, 1);
    botRow->addWidget(m_progress);
    root->addLayout(botRow);

    connect(m_refreshBtn, &QPushButton::clicked, this, &GalleryWidget::refreshGallery);
    connect(m_filterCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &GalleryWidget::onFilterChanged);
    connect(m_selectModeBtn, &QPushButton::toggled, this, &GalleryWidget::onSelectModeToggled);
    connect(m_selectAllBtn, &QPushButton::clicked, this, &GalleryWidget::selectAllChecked);
    connect(m_clearSelBtn, &QPushButton::clicked, this, &GalleryWidget::clearAllChecked);
    connect(m_prevPageBtn, &QPushButton::clicked, this, &GalleryWidget::onPrevPage);
    connect(m_nextPageBtn, &QPushButton::clicked, this, &GalleryWidget::onNextPage);
    connect(m_showAllBtn, &QPushButton::toggled, this, &GalleryWidget::onShowAllToggled);
    connect(browseBtn, &QPushButton::clicked, this, &GalleryWidget::chooseDownloadDir);
    connect(m_dlSelectedBtn, &QPushButton::clicked, this, &GalleryWidget::downloadSelected);
    connect(m_dlAllBtn, &QPushButton::clicked, this, &GalleryWidget::downloadAllNew);
    connect(m_grid, &QListWidget::itemSelectionChanged, this, &GalleryWidget::onSelectionChanged);
    connect(m_grid, &QListWidget::itemChanged, this, &GalleryWidget::onItemChanged);

    if (m_client) {
        m_lastConnected = m_client->state().connected;
        m_lastMockMode = m_client->state().mockMode;
        connect(m_client, &LumixClient::mediaListReady, this, &GalleryWidget::onMediaListReady);
        connect(m_client, &LumixClient::mediaPageReady, this, &GalleryWidget::onMediaPageReady);
        connect(m_client, &LumixClient::mediaListProgress, this, [this](int loaded, int total) {
            m_statusLabel->setText(tr("Loading SD card... %1 / %2 items").arg(loaded).arg(total));
        });
        connect(m_client, &LumixClient::stateChanged, this, [this](const CameraState &st) {
            const bool disconnectedNow = m_lastConnected && !st.connected;
            const bool mockChanged = st.mockMode != m_lastMockMode;
            m_lastConnected = st.connected;
            m_lastMockMode = st.mockMode;
            if (disconnectedNow || mockChanged) {
                clearCaches();
                m_pageCache.clear();
                m_hasFullList = false;
                m_totalCardItems = 0;
                if (mockChanged) {
                    m_allItems.clear();
                    rebuildGrid();
                }
            }
        });
    }
    restoreSettings();
}

void GalleryWidget::clearCaches() {
    ++m_thumbGen;
    m_thumbQueue.clear();
    m_thumbCache.clear();
    m_previewCache.clear();
    m_sizeCache.clear();
    m_rawSizeCache.clear();
    m_dateCache.clear();
    m_resCache.clear();
}

void GalleryWidget::saveSettings() {
    QSettings s;
    s.beginGroup(QStringLiteral("Gallery"));
    if (m_splitter) {
        s.setValue(QStringLiteral("splitterState"), m_splitter->saveState());
    }
    s.setValue(QStringLiteral("downloadDir"), m_destDirEdit->text());
    s.setValue(QStringLiteral("downloadFormat"), m_downloadFormatCombo->currentData().toString());
    s.endGroup();
}

void GalleryWidget::restoreSettings() {
    QSettings s;
    s.beginGroup(QStringLiteral("Gallery"));
    if (m_splitter && s.contains(QStringLiteral("splitterState"))) {
        m_splitter->restoreState(s.value(QStringLiteral("splitterState")).toByteArray());
    }
    const QString savedDir = s.value(QStringLiteral("downloadDir")).toString();
    if (!savedDir.isEmpty()) {
        m_destDirEdit->setText(savedDir);
    }
    const QString savedFmt = s.value(QStringLiteral("downloadFormat"), QStringLiteral("orig")).toString();
    const int idx = m_downloadFormatCombo->findData(savedFmt);
    if (idx >= 0) {
        m_downloadFormatCombo->setCurrentIndex(idx);
    }
    s.endGroup();
}

void GalleryWidget::refreshGallery() {
    if (!m_client) {
        return;
    }
    clearCaches();
    m_pageCache.clear();
    m_hasFullList = false;
    m_pendingDownloadAllNew = false;
    m_currentPage = 0;
    if (!m_showAll && m_filterCombo->currentIndex() == 0) {
        m_statusLabel->setText(tr("Loading newest %1 items from SD card...").arg(kPageSize));
        m_client->listMediaPage(0, kPageSize);
    } else {
        m_statusLabel->setText(tr("Switching to Playback mode & loading all items from SD card..."));
        m_client->listMedia(0, 2000);
    }
}

void GalleryWidget::onMediaListReady(const QVector<MediaItem> &items) {
    m_allItems = items;
    m_hasFullList = true;
    m_totalCardItems = items.size();
    m_currentPage = 0;
    rebuildGrid();
    if (m_pendingDownloadAllNew) {
        m_pendingDownloadAllNew = false;
        if (!m_filteredItems.isEmpty()) {
            startDownloadQueue(m_filteredItems, true);
        }
    }
}

void GalleryWidget::onMediaPageReady(const QVector<MediaItem> &items, int pageIndex, int /*pageSize*/, int totalItems) {
    m_totalCardItems = totalItems;
    m_currentPage = pageIndex;
    m_pageCache.insert(pageIndex, items);
    if (m_showAll || m_filterCombo->currentIndex() != 0) {
        // User switched to Show All or a filter while page was in flight
        return;
    }
    const int startOffset = pageIndex * kPageSize;
    populateGridSlice(items, startOffset, totalItems);
}

void GalleryWidget::requestPageOrRender(int pageIndex) {
    m_currentPage = qMax(0, pageIndex);
    if (m_hasFullList) {
        rebuildGrid();
        return;
    }
    if (m_pageCache.contains(m_currentPage)) {
        populateGridSlice(m_pageCache.value(m_currentPage), m_currentPage * kPageSize, m_totalCardItems);
        return;
    }
    if (m_client) {
        m_statusLabel->setText(tr("Loading page %1 from SD card...").arg(m_currentPage + 1));
        m_client->listMediaPage(m_currentPage, kPageSize);
    }
}

void GalleryWidget::onFilterChanged() {
    m_currentPage = 0;
    if (m_filterCombo->currentIndex() != 0 && !m_hasFullList && m_client && m_totalCardItems > 0) {
        m_statusLabel->setText(tr("Loading all %1 items to apply filter...").arg(m_totalCardItems));
        m_client->listMedia(0, 2000);
        return;
    }
    if (!m_hasFullList) {
        requestPageOrRender(0);
        return;
    }
    rebuildGrid();
}

void GalleryWidget::onPrevPage() {
    if (m_showAll || m_currentPage <= 0) {
        return;
    }
    requestPageOrRender(m_currentPage - 1);
}

void GalleryWidget::onNextPage() {
    if (m_showAll) {
        return;
    }
    const int total = m_hasFullList ? m_filteredItems.size() : m_totalCardItems;
    const int totalPages = qMax(1, (total + kPageSize - 1) / kPageSize);
    if (m_currentPage + 1 >= totalPages) {
        return;
    }
    requestPageOrRender(m_currentPage + 1);
}

void GalleryWidget::onShowAllToggled(bool showAll) {
    if (m_showAll == showAll) {
        return;
    }
    m_showAll = showAll;
    if (m_showAll) {
        if (!m_hasFullList && m_client) {
            m_statusLabel->setText(tr("Loading all %1 items from SD card...").arg(m_totalCardItems));
            m_client->listMedia(0, 2000);
            return;
        }
        rebuildGrid();
    } else {
        m_currentPage = 0;
        requestPageOrRender(0);
    }
}

bool GalleryWidget::matchesFilter(const MediaItem &item) const {
    const int idx = m_filterCombo->currentIndex();
    const QString upper = item.title.toUpper();
    if (idx == 1) { // Photos (JPG)
        return upper.endsWith(QLatin1String(".JPG")) || upper.endsWith(QLatin1String(".JPEG"));
    }
    if (idx == 2) { // RAW (RW2) — includes paired DO*.RW2 files unless confirmed absent
        if (upper.endsWith(QLatin1String(".RW2"))) {
            return true;
        }
        if (item.rawUrl.isEmpty()) {
            return false;
        }
        return m_rawSizeCache.value(item.id, 0) != -1;
    }
    if (idx == 3) { // Videos
        return item.mediaType == QLatin1String("video") ||
               upper.endsWith(QLatin1String(".MP4")) ||
               upper.endsWith(QLatin1String(".MOV")) ||
               upper.endsWith(QLatin1String(".MTS"));
    }
    return true;
}

QVector<MediaItem> GalleryWidget::activeSelectionItems() const {
    QVector<MediaItem> out;
    if (!m_grid) {
        return out;
    }
    if (m_selectMode) {
        for (int i = 0; i < m_grid->count(); ++i) {
            QListWidgetItem *lw = m_grid->item(i);
            if (lw->checkState() == Qt::Checked) {
                const int idx = lw->data(Qt::UserRole).toInt();
                if (idx >= 0 && idx < m_filteredItems.size()) {
                    out.append(m_filteredItems[idx]);
                }
            }
        }
        return out;
    }
    for (QListWidgetItem *lw : m_grid->selectedItems()) {
        const int idx = lw->data(Qt::UserRole).toInt();
        if (idx >= 0 && idx < m_filteredItems.size()) {
            out.append(m_filteredItems[idx]);
        }
    }
    return out;
}

void GalleryWidget::onSelectModeToggled(bool enabled) {
    m_selectMode = enabled;
    m_selectAllBtn->setVisible(enabled);
    m_clearSelBtn->setVisible(enabled);
    m_grid->blockSignals(true);
    for (int i = 0; i < m_grid->count(); ++i) {
        QListWidgetItem *lw = m_grid->item(i);
        if (enabled) {
            lw->setFlags(lw->flags() | Qt::ItemIsUserCheckable);
            lw->setCheckState(lw->isSelected() ? Qt::Checked : Qt::Unchecked);
        } else {
            lw->setFlags(lw->flags() & ~Qt::ItemIsUserCheckable);
            lw->setData(Qt::CheckStateRole, QVariant());
        }
    }
    m_grid->blockSignals(false);
    updateCheckedCountUi();
    updateDownloadFormatOptions();
}

void GalleryWidget::onItemChanged(QListWidgetItem *) {
    if (!m_selectMode) {
        return;
    }
    updateCheckedCountUi();
    updateDownloadFormatOptions();
}

void GalleryWidget::selectAllChecked() {
    if (!m_selectMode) return;
    m_grid->blockSignals(true);
    for (int i = 0; i < m_grid->count(); ++i) {
        m_grid->item(i)->setCheckState(Qt::Checked);
    }
    m_grid->blockSignals(false);
    updateCheckedCountUi();
    updateDownloadFormatOptions();
}

void GalleryWidget::clearAllChecked() {
    if (!m_selectMode) return;
    m_grid->blockSignals(true);
    for (int i = 0; i < m_grid->count(); ++i) {
        m_grid->item(i)->setCheckState(Qt::Unchecked);
    }
    m_grid->blockSignals(false);
    updateCheckedCountUi();
    updateDownloadFormatOptions();
}

void GalleryWidget::updateCheckedCountUi() {
    if (!m_dlSelectedBtn) return;
    if (m_selectMode) {
        const int n = activeSelectionItems().size();
        m_dlSelectedBtn->setText(n > 0 ? tr("Download Checked (%1)").arg(n) : tr("Download Checked"));
    } else {
        m_dlSelectedBtn->setText(tr("Download Selected"));
    }
}

void GalleryWidget::updateDownloadFormatOptions() {
    if (!m_downloadFormatCombo) {
        return;
    }
    const QString prevKey = m_downloadFormatCombo->currentData().toString();
    const QVector<MediaItem> scope = activeSelectionItems();

    bool hasJpg = false;
    bool hasVideo = false;
    bool hasRaw = false;

    if (scope.isEmpty()) {
        // No explicit selection yet: reflect whatever exists in current gallery view
        for (const auto &it : m_filteredItems) {
            if (it.mediaType == QLatin1String("video")) {
                hasVideo = true;
            } else {
                if (!it.url.toUpper().endsWith(QLatin1String(".RW2"))) {
                    hasJpg = true;
                }
                if (!it.rawUrl.isEmpty() && m_rawSizeCache.value(it.id, 0) != -1) {
                    hasRaw = true;
                }
            }
        }
        if (!hasJpg && !hasVideo && !hasRaw) {
            hasJpg = true;
            hasRaw = true;
        }
    } else {
        for (const auto &it : scope) {
            if (it.mediaType == QLatin1String("video")) {
                hasVideo = true;
            } else {
                if (!it.url.toUpper().endsWith(QLatin1String(".RW2"))) {
                    hasJpg = true;
                }
                if (!it.rawUrl.isEmpty() && m_rawSizeCache.value(it.id, 0) != -1) {
                    hasRaw = true;
                }
            }
        }
    }

    m_downloadFormatCombo->blockSignals(true);
    m_downloadFormatCombo->clear();

    if (hasVideo && !hasJpg && !hasRaw) {
        m_downloadFormatCombo->addItem(tr("Video (Original)"), QStringLiteral("orig"));
    } else if (hasRaw && !hasJpg && !hasVideo) {
        m_downloadFormatCombo->addItem(tr("RAW (.RW2)"), QStringLiteral("raw"));
    } else if (hasJpg && !hasRaw && !hasVideo) {
        m_downloadFormatCombo->addItem(tr("JPEG (.JPG)"), QStringLiteral("orig"));
    } else {
        const QString origLabel = (hasJpg && hasVideo) ? tr("JPG / Video")
                                  : (hasVideo ? tr("Video") : tr("JPEG (.JPG)"));
        m_downloadFormatCombo->addItem(origLabel, QStringLiteral("orig"));
        if (hasRaw) {
            m_downloadFormatCombo->addItem(tr("RAW (.RW2)"), QStringLiteral("raw"));
            m_downloadFormatCombo->addItem(tr("Both (JPG + RAW)"), QStringLiteral("both"));
        }
    }

    const int restoreIdx = m_downloadFormatCombo->findData(prevKey);
    m_downloadFormatCombo->setCurrentIndex(restoreIdx >= 0 ? restoreIdx : 0);
    m_downloadFormatCombo->blockSignals(false);
}

void GalleryWidget::populateGridSlice(const QVector<MediaItem> &items, int startOffsetInAll, int totalCount) {
    ++m_thumbGen;
    m_thumbQueue.clear();
    m_grid->clear();
    m_filteredItems = items;
    const QIcon placeholderIcon = QIcon::fromTheme(QStringLiteral("image-x-generic"));

    for (int i = 0; i < items.size(); ++i) {
        const MediaItem &item = items[i];
        auto *lwItem = new QListWidgetItem(placeholderIcon, item.title);
        lwItem->setData(Qt::UserRole, i);
        lwItem->setToolTip(item.title);
        if (m_selectMode) {
            lwItem->setFlags(lwItem->flags() | Qt::ItemIsUserCheckable);
            lwItem->setCheckState(Qt::Unchecked);
        }
        m_grid->addItem(lwItem);

        if (m_thumbCache.contains(item.id)) {
            lwItem->setIcon(QIcon(m_thumbCache.value(item.id)));
        } else if (m_client && !item.thumbnailUrl.isEmpty()) {
            m_thumbQueue.append({i, item.id, item.thumbnailUrl});
        }
    }

    updatePaginationUi();

    if (totalCount == 0 || items.isEmpty()) {
        m_statusLabel->setText(tr("Showing 0 of %1 items on camera SD card.").arg(totalCount));
    } else if (!m_showAll && totalCount > kPageSize) {
        m_statusLabel->setText(tr("Showing newest %1–%2 of %3 items on camera SD card.")
                                   .arg(startOffsetInAll + 1)
                                   .arg(startOffsetInAll + items.size())
                                   .arg(totalCount));
    } else {
        m_statusLabel->setText(tr("Showing %1 of %2 items on camera SD card.")
                                   .arg(items.size())
                                   .arg(totalCount));
    }
    updateCheckedCountUi();
    updateDownloadFormatOptions();
    pumpThumbQueue();
}

void GalleryWidget::rebuildGrid() {
    ++m_thumbGen;
    m_thumbQueue.clear();
    m_grid->clear();
    m_filteredItems.clear();
    const QIcon placeholderIcon = QIcon::fromTheme(QStringLiteral("image-x-generic"));

    for (const auto &item : m_allItems) {
        if (matchesFilter(item)) {
            m_filteredItems.append(item);
        }
    }

    const int totalFiltered = m_filteredItems.size();
    const int totalPages = qMax(1, (totalFiltered + kPageSize - 1) / kPageSize);
    m_currentPage = qBound(0, m_currentPage, totalPages - 1);

    const int startIdx = m_showAll ? 0 : (m_currentPage * kPageSize);
    const int endIdx = m_showAll ? totalFiltered : qMin(totalFiltered, startIdx + kPageSize);

    for (int filteredIdx = startIdx; filteredIdx < endIdx; ++filteredIdx) {
        const MediaItem &item = m_filteredItems[filteredIdx];
        const int gridRow = m_grid->count();

        auto *lwItem = new QListWidgetItem(placeholderIcon, item.title);
        lwItem->setData(Qt::UserRole, filteredIdx);
        lwItem->setToolTip(item.title);
        if (m_selectMode) {
            lwItem->setFlags(lwItem->flags() | Qt::ItemIsUserCheckable);
            lwItem->setCheckState(Qt::Unchecked);
        }
        m_grid->addItem(lwItem);

        // Use cached thumbnail immediately if available, else queue bounded fetch
        if (m_thumbCache.contains(item.id)) {
            lwItem->setIcon(QIcon(m_thumbCache.value(item.id)));
        } else if (m_client && !item.thumbnailUrl.isEmpty()) {
            m_thumbQueue.append({gridRow, item.id, item.thumbnailUrl});
        }
    }

    updatePaginationUi();

    if (totalFiltered == 0) {
        m_statusLabel->setText(tr("Showing 0 of %1 items on camera SD card.").arg(m_allItems.size()));
    } else if (!m_showAll && totalFiltered > kPageSize) {
        m_statusLabel->setText(tr("Showing %1–%2 of %3 matching items (%4 total on SD card).")
                                   .arg(startIdx + 1)
                                   .arg(endIdx)
                                   .arg(totalFiltered)
                                   .arg(m_allItems.size()));
    } else {
        m_statusLabel->setText(tr("Showing %1 of %2 items on camera SD card.")
                                   .arg(totalFiltered)
                                   .arg(m_allItems.size()));
    }
    updateCheckedCountUi();
    updateDownloadFormatOptions();
    pumpThumbQueue();
}

void GalleryWidget::updatePaginationUi() {
    if (!m_pageBar) {
        return;
    }
    const int totalCount = m_hasFullList ? m_filteredItems.size() : m_totalCardItems;
    const bool needsPaging = totalCount > kPageSize;
    m_pageBar->setVisible(needsPaging);
    if (!needsPaging) {
        return;
    }
    const int totalPages = qMax(1, (totalCount + kPageSize - 1) / kPageSize);
    m_prevPageBtn->setVisible(!m_showAll);
    m_nextPageBtn->setVisible(!m_showAll);
    m_prevPageBtn->setEnabled(!m_showAll && m_currentPage > 0);
    m_nextPageBtn->setEnabled(!m_showAll && (m_currentPage + 1) < totalPages);

    if (m_showAll) {
        m_pageLabel->setText(tr("Showing all %1 items").arg(totalCount));
    } else {
        const int startNum = m_currentPage * kPageSize + 1;
        const int endNum = qMin(totalCount, (m_currentPage + 1) * kPageSize);
        m_pageLabel->setText(tr("Page %1 / %2  (%3–%4 of %5)")
                                 .arg(m_currentPage + 1)
                                 .arg(totalPages)
                                 .arg(startNum)
                                 .arg(endNum)
                                 .arg(totalCount));
    }
}

void GalleryWidget::pumpThumbQueue() {
    constexpr int kMaxThumbConcurrency = 4;
    while (m_client && m_thumbInFlight < kMaxThumbConcurrency && !m_thumbQueue.isEmpty()) {
        const ThumbTask task = m_thumbQueue.takeFirst();
        auto applyIconIfMatching = [this, &task](const QPixmap &pm) {
            if (task.rowIdx >= 0 && task.rowIdx < m_grid->count()) {
                QListWidgetItem *lw = m_grid->item(task.rowIdx);
                const int fi = lw->data(Qt::UserRole).toInt();
                if (fi >= 0 && fi < m_filteredItems.size() && m_filteredItems[fi].id == task.itemId) {
                    lw->setIcon(QIcon(pm));
                }
            }
        };
        if (m_thumbCache.contains(task.itemId)) {
            applyIconIfMatching(m_thumbCache.value(task.itemId));
            continue;
        }
        ++m_thumbInFlight;
        const quint64 gen = m_thumbGen;
        m_client->fetchMedia(
            task.url,
            [this, task, gen](bool ok, const QByteArray &data, const QString &, const QString &) {
                m_thumbInFlight = qMax(0, m_thumbInFlight - 1);
                if (ok && gen == m_thumbGen) {
                    QPixmap pm;
                    if (pm.loadFromData(data)) {
                        const QPixmap scaled = pm.scaled(160, 112, Qt::KeepAspectRatio, Qt::FastTransformation);
                        m_thumbCache.insert(task.itemId, scaled);
                        if (task.rowIdx >= 0 && task.rowIdx < m_grid->count()) {
                            QListWidgetItem *lw = m_grid->item(task.rowIdx);
                            const int fi = lw->data(Qt::UserRole).toInt();
                            if (fi >= 0 && fi < m_filteredItems.size() && m_filteredItems[fi].id == task.itemId) {
                                lw->setIcon(QIcon(scaled));
                            }
                        }
                    }
                }
                pumpThumbQueue();
            });
    }
}

QString GalleryWidget::formatBytes(qint64 bytes) {
    if (bytes <= 0) {
        return QString();
    }
    if (bytes >= 1024 * 1024) {
        return QStringLiteral("%1 MB").arg(QString::number(bytes / (1024.0 * 1024.0), 'f', 2));
    }
    return QStringLiteral("%1 KB").arg(qMax<qint64>(1, bytes / 1024));
}

bool GalleryWidget::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_previewLabel && event->type() == QEvent::Resize) {
        updatePreviewDisplay();
    }
    return QWidget::eventFilter(watched, event);
}

void GalleryWidget::updatePreviewDisplay() {
    if (m_currentPreviewPixmap.isNull()) {
        return;
    }
    const QSize targetSize = m_previewLabel->size() - QSize(12, 12);
    if (targetSize.width() > 10 && targetSize.height() > 10) {
        m_previewLabel->setPixmap(
            m_currentPreviewPixmap.scaled(targetSize, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
}

void GalleryWidget::updateMetadataLabel(
    const MediaItem &item,
    qint64 knownSize,
    qint64 knownRawSize,
    const QString &knownDate,
    const QString &knownRes,
    bool sizePending) {
    const QString upper = item.title.toUpper();
    QString kindLabel = tr("JPEG Photo");
    if (upper.endsWith(QLatin1String(".RW2"))) {
        kindLabel = tr("Panasonic RAW (RW2)");
    } else if (item.mediaType == QLatin1String("video") || upper.endsWith(QLatin1String(".MP4")) || upper.endsWith(QLatin1String(".MOV"))) {
        kindLabel = tr("Video (%1)").arg(item.mimeType);
    }

    QStringList lines;
    lines << QStringLiteral("<b>%1</b>").arg(item.title.toHtmlEscaped());
    lines << tr("Format: %1").arg(kindLabel.toHtmlEscaped());
    if (knownSize > 0) {
        lines << tr("Full File Size: %1").arg(formatBytes(knownSize));
    } else if (sizePending) {
        lines << tr("Full File Size: Querying camera...");
    }
    if (!item.rawUrl.isEmpty() && item.rawUrl != item.url) {
        if (knownRawSize > 0) {
            lines << tr("RAW (.RW2): Available (%1)").arg(formatBytes(knownRawSize));
        } else if (knownRawSize == -1) {
            lines << tr("RAW (.RW2): Not on card (JPEG only)");
        }
    }
    if (!knownRes.isEmpty()) {
        lines << tr("Resolution: %1").arg(knownRes.toHtmlEscaped());
    }
    if (!knownDate.isEmpty()) {
        lines << tr("Date: %1").arg(knownDate.toHtmlEscaped());
    }
    m_metaLabel->setText(lines.join(QStringLiteral("<br>")));
}

void GalleryWidget::onSelectionChanged() {
    updateDownloadFormatOptions();
    const auto selected = m_grid->selectedItems();
    if (selected.isEmpty()) {
        m_selectedItemId.clear();
        m_currentPreviewPixmap = QPixmap();
        m_previewLabel->setPixmap(QPixmap());
        m_previewLabel->setText(tr("Select an item to preview"));
        m_metaLabel->clear();
        return;
    }
    const int idx = selected.last()->data(Qt::UserRole).toInt();
    if (idx < 0 || idx >= m_filteredItems.size()) {
        return;
    }
    const MediaItem &item = m_filteredItems[idx];
    const QString itemId = item.id;
    m_selectedItemId = itemId;

    const qint64 knownSize = item.size > 0 ? item.size : m_sizeCache.value(itemId, 0);
    const qint64 knownRawSize = m_rawSizeCache.value(itemId, 0);
    const QString knownDate = !item.date.isEmpty() ? item.date : m_dateCache.value(itemId);
    const QString knownRes = !item.resolution.isEmpty() ? item.resolution : m_resCache.value(itemId);
    const bool needSizeProbe = (m_client && knownSize == 0 && !item.url.isEmpty() && !m_sizeCache.contains(itemId));
    updateMetadataLabel(item, knownSize, knownRawSize, knownDate, knownRes, needSizeProbe);

    // 1. Instant preview from cache (0 ms switching!)
    if (m_previewCache.contains(itemId)) {
        m_currentPreviewPixmap = m_previewCache.value(itemId);
        updatePreviewDisplay();
    } else if (m_thumbCache.contains(itemId)) {
        m_currentPreviewPixmap = m_thumbCache.value(itemId);
        updatePreviewDisplay();
    } else {
        m_currentPreviewPixmap = QPixmap();
        m_previewLabel->setPixmap(QPixmap());
        m_previewLabel->setText(tr("Loading preview..."));
    }

    // 2. Fetch crisp screen-nail preview (DS* / DL* / previewUrl, NOT the huge original) if not cached
    const QString prevUrl = !item.previewUrl.isEmpty() ? item.previewUrl : item.thumbnailUrl;
    if (m_client && !m_previewCache.contains(itemId) && !prevUrl.isEmpty()) {
        m_client->fetchMedia(
            prevUrl,
            [this, itemId](bool ok, const QByteArray &data, const QString &, const QString &) {
                if (!ok) {
                    return;
                }
                QPixmap pm;
                if (!pm.loadFromData(data)) {
                    return;
                }
                m_previewCache.insert(itemId, pm);
                if (m_selectedItemId == itemId) {
                    m_currentPreviewPixmap = pm;
                    updatePreviewDisplay();
                }
            });
    }

    // 3. Probe real full-resolution file size & capture date via Range GET, then chain RAW probe
    auto probeRaw = [this, item, itemId]() {
        if (!m_client || item.rawUrl.isEmpty() || item.rawUrl == item.url || m_rawSizeCache.contains(itemId)) {
            return;
        }
        m_client->fetchMediaHead(
            item.rawUrl,
            [this, item, itemId](bool ok, qint64 rawLen, const QString &recDate, bool notFound) {
                if (ok && rawLen > 0) {
                    m_rawSizeCache.insert(itemId, rawLen);
                } else if (notFound) {
                    // Only cache "not on card" on a definitive HTTP 404, never on transient 503/timeout!
                    m_rawSizeCache.insert(itemId, -1);
                }
                if (!recDate.isEmpty() && !m_dateCache.contains(itemId)) {
                    m_dateCache.insert(itemId, recDate);
                }
                if (m_selectedItemId == itemId) {
                    const qint64 sz = item.size > 0 ? item.size : m_sizeCache.value(itemId, 0);
                    const QString res = !item.resolution.isEmpty() ? item.resolution : m_resCache.value(itemId);
                    const QString dt = !item.date.isEmpty() ? item.date : m_dateCache.value(itemId);
                    updateMetadataLabel(item, sz > 0 ? sz : 0, m_rawSizeCache.value(itemId, 0), dt, res, false);
                    updateDownloadFormatOptions();
                }
            });
    };

    if (needSizeProbe) {
        m_client->fetchMediaHead(
            item.url,
            [this, item, itemId, probeRaw](bool ok, qint64 contentLength, const QString &recDate, bool notFound) {
                if (ok && contentLength > 0) {
                    m_sizeCache.insert(itemId, contentLength);
                } else if (notFound) {
                    m_sizeCache.insert(itemId, -1);
                }
                if (!recDate.isEmpty()) {
                    m_dateCache.insert(itemId, recDate);
                }
                if (m_selectedItemId == itemId) {
                    const QString res = !item.resolution.isEmpty() ? item.resolution : m_resCache.value(itemId);
                    const QString dt = !item.date.isEmpty() ? item.date : m_dateCache.value(itemId);
                    const qint64 sz = m_sizeCache.value(itemId, 0);
                    updateMetadataLabel(item, sz > 0 ? sz : 0, m_rawSizeCache.value(itemId, 0), dt, res, false);
                }
                probeRaw();
            });
    } else {
        probeRaw();
    }
}

void GalleryWidget::chooseDownloadDir() {
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Choose Download Directory"), m_destDirEdit->text());
    if (!dir.isEmpty()) {
        m_destDirEdit->setText(dir);
    }
}

void GalleryWidget::downloadSelected() {
    const QVector<MediaItem> queue = activeSelectionItems();
    if (queue.isEmpty()) {
        m_statusLabel->setText(m_selectMode
                                   ? tr("Check one or more items first.")
                                   : tr("Select one or more items first."));
        return;
    }
    startDownloadQueue(queue, false);
}

void GalleryWidget::downloadAllNew() {
    if (!m_hasFullList && m_client && m_totalCardItems > m_filteredItems.size()) {
        m_pendingDownloadAllNew = true;
        m_statusLabel->setText(tr("Loading full SD card list (%1 items) before downloading all new...").arg(m_totalCardItems));
        m_client->listMedia(0, 2000);
        return;
    }
    if (m_filteredItems.isEmpty()) {
        m_statusLabel->setText(tr("No items loaded. Click Refresh SD Card first."));
        return;
    }
    startDownloadQueue(m_filteredItems, true);
}

void GalleryWidget::startDownloadQueue(const QVector<MediaItem> &items, bool skipExisting) {
    if (m_downloading) {
        return;
    }
    const QString destDir = m_destDirEdit->text().trimmed();
    if (destDir.isEmpty() || !QDir().mkpath(destDir)) {
        m_statusLabel->setText(tr("Cannot create download folder: %1").arg(destDir));
        return;
    }
    m_downloadQueue.clear();
    const QString fmtKey = m_downloadFormatCombo->currentData().toString(); // "orig" | "raw" | "both"

    for (const MediaItem &item : items) {
        const bool isPhoto = (item.mediaType == QLatin1String("image"));
        const bool rawPossible = isPhoto && !item.rawUrl.isEmpty() && m_rawSizeCache.value(item.id, 0) != -1;

        if (fmtKey == QLatin1String("orig") || fmtKey == QLatin1String("both")) {
            m_downloadQueue.append({item.url, item.title});
        }
        if ((fmtKey == QLatin1String("raw") || fmtKey == QLatin1String("both")) && rawPossible) {
            if (item.rawUrl == item.url) {
                if (fmtKey == QLatin1String("raw")) {
                    m_downloadQueue.append({item.url, item.title});
                }
            } else {
                QString rawName = item.title;
                const int dot = rawName.lastIndexOf(QLatin1Char('.'));
                if (dot > 0) {
                    rawName = rawName.left(dot) + QStringLiteral(".RW2");
                } else {
                    rawName += QStringLiteral(".RW2");
                }
                m_downloadQueue.append({item.rawUrl, rawName});
            }
        }
    }

    if (m_downloadQueue.isEmpty()) {
        m_statusLabel->setText(tr("No files matching the selected format."));
        return;
    }

    m_downloadDone = 0;
    m_downloadSkipped = 0;
    m_downloadTotal = m_downloadQueue.size();
    m_skipExisting = skipExisting;
    m_downloading = true;
    m_dlSelectedBtn->setEnabled(false);
    m_dlAllBtn->setEnabled(false);

    m_progress->setRange(0, m_downloadTotal * 100);
    m_progress->setValue(0);
    m_progress->setFormat(QStringLiteral("%p%"));
    m_progress->setVisible(true);
    processNextDownload();
}

void GalleryWidget::processNextDownload() {
    if (m_downloadQueue.isEmpty() || !m_client) {
        m_downloading = false;
        m_dlSelectedBtn->setEnabled(true);
        m_dlAllBtn->setEnabled(true);
        m_progress->setVisible(false);
        m_statusLabel->setText(tr("Transfer complete: %1 saved, %2 skipped -> %3")
                                   .arg(m_downloadDone - m_downloadSkipped)
                                   .arg(m_downloadSkipped)
                                   .arg(m_destDirEdit->text()));
        return;
    }

    const DownloadTask task = m_downloadQueue.takeFirst();
    const QString safeFilename = QFileInfo(task.filename).fileName();
    if (safeFilename.isEmpty() || safeFilename == QLatin1String(".") || safeFilename == QLatin1String("..")) {
        ++m_downloadDone;
        ++m_downloadSkipped;
        processNextDownload();
        return;
    }
    const QString destPath = QDir(m_destDirEdit->text()).filePath(safeFilename);
    if (m_skipExisting && QFileInfo::exists(destPath)) {
        ++m_downloadDone;
        ++m_downloadSkipped;
        m_progress->setRange(0, m_downloadTotal * 100);
        m_progress->setValue(m_downloadDone * 100);
        processNextDownload();
        return;
    }

    m_statusLabel->setText(tr("Downloading %1 (%2/%3)...")
                               .arg(safeFilename)
                               .arg(m_downloadDone + 1)
                               .arg(m_downloadTotal));

    // Stream real-camera downloads directly into QSaveFile so multi-GB videos/RAWs use constant RAM
    // and failed writes never corrupt or delete an existing destination file.
    if (!m_client->isMockMode()) {
        QString streamErr;
        QNetworkReply *reply = m_client->openMediaStream(task.url, &streamErr);
        if (!reply) {
            ++m_downloadSkipped;
            ++m_downloadDone;
            m_statusLabel->setText(tr("Skipped %1 (%2)").arg(safeFilename, streamErr));
            processNextDownload();
            return;
        }
        auto saveFile = std::make_shared<QSaveFile>(destPath);
        if (!saveFile->open(QIODevice::WriteOnly)) {
            reply->abort();
            reply->deleteLater();
            ++m_downloadSkipped;
            ++m_downloadDone;
            m_statusLabel->setText(tr("Failed opening %1 (%2)").arg(safeFilename, saveFile->errorString()));
            processNextDownload();
            return;
        }
        const bool isRw2 = safeFilename.endsWith(QLatin1String(".RW2"), Qt::CaseInsensitive);
        auto firstChunkChecked = std::make_shared<bool>(false);
        auto bytesWrittenTotal = std::make_shared<qint64>(0);
        auto writeFailed = std::make_shared<bool>(false);
        auto rejectedRw2 = std::make_shared<bool>(false);

        connect(reply, &QNetworkReply::readyRead, this,
                [reply, saveFile, isRw2, firstChunkChecked, bytesWrittenTotal, writeFailed, rejectedRw2]() {
                    const QByteArray chunk = reply->readAll();
                    if (chunk.isEmpty() || *writeFailed || *rejectedRw2) return;
                    if (!*firstChunkChecked) {
                        *firstChunkChecked = true;
                        if (isRw2 && chunk.size() >= 2 &&
                            static_cast<unsigned char>(chunk[0]) == 0xFF &&
                            static_cast<unsigned char>(chunk[1]) == 0xD8) {
                            *rejectedRw2 = true;
                            saveFile->cancelWriting();
                            reply->abort();
                            return;
                        }
                    }
                    if (saveFile->write(chunk) != chunk.size()) {
                        *writeFailed = true;
                        saveFile->cancelWriting();
                        reply->abort();
                        return;
                    }
                    *bytesWrittenTotal += chunk.size();
                });

        connect(reply, &QNetworkReply::downloadProgress, this, [this, reply, safeFilename](qint64 received, qint64 total) {
            if (!m_downloading) return;
            qint64 effectiveTotal = total > 0 ? total : reply->rawHeader("X-FILE_SIZE").trimmed().toLongLong();
            if (effectiveTotal > 0) {
                const int filePct = qBound(0, static_cast<int>((received * 100) / effectiveTotal), 100);
                m_progress->setRange(0, m_downloadTotal * 100);
                m_progress->setValue(m_downloadDone * 100 + filePct);
                m_statusLabel->setText(tr("Downloading %1 (%2/%3) — %4 / %5")
                                           .arg(safeFilename)
                                           .arg(m_downloadDone + 1)
                                           .arg(m_downloadTotal)
                                           .arg(formatBytes(received), formatBytes(effectiveTotal)));
            } else if (received > 0) {
                m_progress->setRange(0, 0);
                m_statusLabel->setText(tr("Downloading %1 (%2/%3) — %4")
                                           .arg(safeFilename)
                                           .arg(m_downloadDone + 1)
                                           .arg(m_downloadTotal)
                                           .arg(formatBytes(received)));
            }
        });

        connect(reply, &QNetworkReply::finished, this,
                [this, reply, saveFile, safeFilename, bytesWrittenTotal, writeFailed, rejectedRw2]() {
                    const auto err = reply->error();
                    const QString errStr = reply->errorString();
                    if (!*writeFailed && !*rejectedRw2) {
                        const QByteArray tail = reply->readAll();
                        if (!tail.isEmpty()) {
                            if (saveFile->write(tail) != tail.size()) {
                                *writeFailed = true;
                            } else {
                                *bytesWrittenTotal += tail.size();
                            }
                        }
                    }
                    reply->deleteLater();

                    if (*rejectedRw2) {
                        ++m_downloadSkipped;
                        m_statusLabel->setText(tr("Skipped %1 (camera returned JPEG instead of RAW)").arg(safeFilename));
                    } else if (err != QNetworkReply::NoError || *bytesWrittenTotal <= 0) {
                        saveFile->cancelWriting();
                        ++m_downloadSkipped;
                        m_statusLabel->setText(tr("Skipped %1 (%2)").arg(safeFilename, errStr));
                    } else if (*writeFailed || !saveFile->commit()) {
                        saveFile->cancelWriting();
                        ++m_downloadSkipped;
                        m_statusLabel->setText(tr("Failed writing %1 (%2)").arg(safeFilename, saveFile->errorString()));
                    }
                    ++m_downloadDone;
                    m_progress->setRange(0, m_downloadTotal * 100);
                    m_progress->setValue(m_downloadDone * 100);
                    processNextDownload();
                });
        return;
    }

    m_client->fetchMedia(
        task.url,
        [this, destPath, safeFilename](bool ok, const QByteArray &data, const QString &, const QString &err) {
            if (!ok || data.isEmpty()) {
                ++m_downloadSkipped;
                m_statusLabel->setText(tr("Skipped %1 (%2)").arg(safeFilename, err));
            } else {
                QSaveFile f(destPath);
                const bool okWrite = f.open(QIODevice::WriteOnly) && (f.write(data) == data.size()) && f.commit();
                if (!okWrite) {
                    f.cancelWriting();
                    ++m_downloadSkipped;
                    m_statusLabel->setText(tr("Failed writing %1 (%2)").arg(safeFilename, f.errorString()));
                }
            }
            ++m_downloadDone;
            m_progress->setRange(0, m_downloadTotal * 100);
            m_progress->setValue(m_downloadDone * 100);
            processNextDownload();
        });
}

} // namespace lumix
