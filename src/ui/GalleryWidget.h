#pragma once

#include "../core/LumixClient.h"

#include <QComboBox>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPixmap>
#include <QProgressBar>
#include <QPushButton>
#include <QSplitter>
#include <QVector>
#include <QWidget>

namespace lumix {

class GalleryWidget : public QWidget {
    Q_OBJECT
public:
    explicit GalleryWidget(LumixClient *client, QWidget *parent = nullptr);

    void saveSettings();
    void restoreSettings();

public slots:
    void refreshGallery();
    void onMediaListReady(const QVector<lumix::MediaItem> &items);
    void onMediaPageReady(const QVector<lumix::MediaItem> &items, int pageIndex, int pageSize, int totalItems);

private slots:
    void onFilterChanged();
    void onSelectionChanged();
    void onSelectModeToggled(bool enabled);
    void onItemChanged(QListWidgetItem *item);
    void selectAllChecked();
    void clearAllChecked();
    void onPrevPage();
    void onNextPage();
    void onShowAllToggled(bool showAll);
    void chooseDownloadDir();
    void downloadSelected();
    void downloadAllNew();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct DownloadTask {
        QString url;
        QString filename;
    };
    struct ThumbTask {
        int rowIdx = -1;
        QString itemId;
        QString url;
    };

    void rebuildGrid();
    void populateGridSlice(const QVector<MediaItem> &items, int startOffsetInAll, int totalCount);
    void requestPageOrRender(int pageIndex);
    void updatePaginationUi();
    void pumpThumbQueue();
    void clearCaches();
    void updateDownloadFormatOptions();
    void updateCheckedCountUi();
    QVector<MediaItem> activeSelectionItems() const;
    void updateMetadataLabel(
        const MediaItem &item,
        qint64 knownSize,
        qint64 knownRawSize,
        const QString &knownDate,
        const QString &knownRes,
        bool sizePending = false);
    void updatePreviewDisplay();
    void startDownloadQueue(const QVector<MediaItem> &items, bool skipExisting);
    void processNextDownload();
    bool matchesFilter(const MediaItem &item) const;
    static QString formatBytes(qint64 bytes);

    LumixClient *m_client = nullptr;
    QVector<MediaItem> m_allItems;
    QVector<MediaItem> m_filteredItems;
    QString m_selectedItemId;

    QHash<QString, QPixmap> m_thumbCache;
    QHash<QString, QPixmap> m_previewCache;
    QHash<QString, qint64> m_sizeCache;
    QHash<QString, qint64> m_rawSizeCache;
    QHash<QString, QString> m_dateCache;
    QHash<QString, QString> m_resCache;
    QPixmap m_currentPreviewPixmap;

    QComboBox *m_filterCombo = nullptr;
    QComboBox *m_downloadFormatCombo = nullptr;
    QLineEdit *m_destDirEdit = nullptr;
    QPushButton *m_refreshBtn = nullptr;
    QPushButton *m_selectModeBtn = nullptr;
    QPushButton *m_selectAllBtn = nullptr;
    QPushButton *m_clearSelBtn = nullptr;
    QPushButton *m_dlSelectedBtn = nullptr;
    QPushButton *m_dlAllBtn = nullptr;
    bool m_selectMode = false;

    QListWidget *m_grid = nullptr;
    QWidget *m_pageBar = nullptr;
    QPushButton *m_prevPageBtn = nullptr;
    QPushButton *m_nextPageBtn = nullptr;
    QLabel *m_pageLabel = nullptr;
    QPushButton *m_showAllBtn = nullptr;
    QSplitter *m_splitter = nullptr;
    static constexpr int kPageSize = 18;
    int m_currentPage = 0;
    bool m_showAll = false;
    bool m_hasFullList = false;
    int m_totalCardItems = 0;
    QHash<int, QVector<MediaItem>> m_pageCache;
    QLabel *m_previewLabel = nullptr;
    QLabel *m_metaLabel = nullptr;
    QProgressBar *m_progress = nullptr;
    QLabel *m_statusLabel = nullptr;

    QVector<DownloadTask> m_downloadQueue;
    int m_downloadDone = 0;
    int m_downloadTotal = 0;
    int m_downloadSkipped = 0;
    bool m_skipExisting = false;
    bool m_downloading = false;
    bool m_pendingDownloadAllNew = false;

    QVector<ThumbTask> m_thumbQueue;
    int m_thumbInFlight = 0;
    quint64 m_thumbGen = 0;
    bool m_lastConnected = false;
    bool m_lastMockMode = false;
};

} // namespace lumix
