/*****************************************************************************
 *  mta_port — Implémentation open-source GPLv3 de CNetHTTPDownloadManagerInterface
 *  Conforme à upstream/mtasa-blue/Shared/sdk/net/CNetHTTPDownloadManagerInterface.h
 *  Garantit un pointeur non-nul pour deathmatch.so (ASE / CALL_REMOTE / Client).
 *****************************************************************************/
#pragma once

#include <SharedUtil.h>
#include <net/CNetHTTPDownloadManagerInterface.h>

#include <mutex>
#include <string>

namespace mta_port::net {

class OpenHttpDownloadManager final : public CNetHTTPDownloadManagerInterface {
public:
    OpenHttpDownloadManager() = default;
    ~OpenHttpDownloadManager() = default;

    uint GetDownloadSizeNow() override { return 0; }
    void ResetDownloadSize() override {}
    const char* GetError() override { return m_lastError.c_str(); }

    // Retourne true lorsqu'aucun téléchargement asynchrone n'est en attente.
    bool ProcessQueuedFiles() override { return true; }

    bool QueueFile(
        const char* /*szURL*/,
        const char* /*szOutputFile*/,
        void* /*objectPtr*/ = nullptr,
        PFN_DOWNLOAD_FINISHED_CALLBACK /*pfnDownloadFinishedCallback*/ = nullptr,
        const SHttpRequestOptionsTx& /*options*/ = SHttpRequestOptionsTx()) override {
        return false;
    }

    void SetMaxConnections(int iMaxConnections) override {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_maxConnections = iMaxConnections;
    }

    void Reset() override {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_lastError.clear();
    }

    bool CancelDownload(void*, PFN_DOWNLOAD_FINISHED_CALLBACK) override { return false; }

    bool GetDownloadStatus(void*, PFN_DOWNLOAD_FINISHED_CALLBACK, SDownloadStatus& outDownloadStatus) override {
        outDownloadStatus = SDownloadStatus{};
        return false;
    }

private:
    std::mutex m_mutex;
    int m_maxConnections{4};
    std::string m_lastError;
};

}  // namespace mta_port::net
