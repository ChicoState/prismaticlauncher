#pragma once

#include <QWidget>

class QNetworkAccessManager;
class LauncherConfig;
class ModBrowser;
class NexusModClient;

class NexusPage : public QWidget {
    Q_OBJECT
   public:
    /// @brief Builds a Nexus browser that reads credentials from the supplied config per request.
    /// @param config Launcher settings, which must remain valid while the page is in use.
    explicit NexusPage(const LauncherConfig& config, QWidget* parent = nullptr,
                       bool showBack = true, QNetworkAccessManager* networkManager = nullptr);
    void fetchMods();

   signals:
    void backRequested();

   private:
    /// @brief Loads the requested offset with the current key or reports an unavailable key.
    void requestPage(int offset);
    /// @brief Reports a list or page error and restores idle pagination controls.
    void showPageError(const QString& message);
    /// @brief Returns instructions for configuring the API key and retrying browsing.
    static QString missingApiKeyMessage();
    void updatePagination();

    const LauncherConfig& config_;
    int offset_ = 0;
    int requestedOffset_ = 0;
    qint64 totalCount_ = 0;
    int returnedCount_ = 0;
    bool hasPage_ = false;
    NexusModClient* client_;
    ModBrowser* browser_;
    bool loading_ = false;
};
