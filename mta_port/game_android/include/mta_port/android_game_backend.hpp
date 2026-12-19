/*****************************************************************************
 *  mta_port — Couche d'adaptation Android pour CGame (upstream/mtasa-blue)
 *  Implémente le contrat abstrait CGame de Client/sdk/game/CGame.h et expose
 *  des diagnostics honnêtes sur l'état du portage et des données locales
 *  fournies par l'utilisateur (zéro ressource propriétaire embarquée).
 *****************************************************************************/
#pragma once

#include "mta_port/mta_cgame_compat.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

class CXML;

namespace mta_port::game_android {

// Singleton process-wide pour upstream/mtasa-blue/Shared/XML (évite double InitXMLInterface)
CXML* GetProcessXmlInterface();

struct UserGameDataScan {
    std::string scannedPath;
    bool directoryExists{false};
    bool hasGtaDat{false};
    bool hasHandlingCfg{false};
    bool hasVehiclesIde{false};
    bool hasGta3Img{false};
    bool readyForRenderWareLoader{false};
};

struct MtaPortDiagnostics {
    std::string mtaVersion;
    std::string targetArch;
    unsigned short bitstreamVersion{0};
    bool xmlEngineOk{false};
    bool lua51VmOk{false};
    bool zoneNamesOk{false};
    std::string sampleZoneName;
    std::string sampleCityName;
    bool syncStructuresBitStreamOk{false};
    bool cgameInterfaceBound{false};
    bool renderWareBackendImplemented{false};
    int totalCGameSubsystems{44};
    int implementedCGameSubsystems{0};
    UserGameDataScan userDataScan;
};

class MtaAndroidGameBackend final : public CGame {
public:
    MtaAndroidGameBackend();
    ~MtaAndroidGameBackend();

    // Helpers spécifiques au portage Android
    UserGameDataScan scanUserGameDataDir(const std::string& userDir) const;
    MtaPortDiagnostics runSelfDiagnostics(const std::string& userGameDataDir = {}) const;
    std::string buildDiagnosticsJson(const std::string& userGameDataDir = {}) const;

    // -------------------------------------------------------------------------
    // Implémentation du contrat officiel upstream/mtasa-blue/Client/sdk/game/CGame.h
    // Les 44 sous-systèmes GTA:SA retournent nullptr tant que le backend
    // RenderWare open-source correspondant n'est pas implémenté.
    // -------------------------------------------------------------------------
    CPools* GetPools() const noexcept override { return nullptr; }
    CPlayerInfo* GetPlayerInfo() override { return nullptr; }
    CProjectileInfo* GetProjectileInfo() override { return nullptr; }
    CRadar* GetRadar() override { return nullptr; }
    CClock* GetClock() override { return nullptr; }
    CCheckpoints* GetCheckpoints() override { return nullptr; }
    CCoronas* GetCoronas() override { return nullptr; }
    CEventList* GetEventList() override { return nullptr; }
    CFireManager* GetFireManager() override { return nullptr; }
    CExplosionManager* GetExplosionManager() override { return nullptr; }
    CGarages* GetGarages() override { return nullptr; }
    CHud* GetHud() override { return nullptr; }
    CWeather* GetWeather() override { return nullptr; }
    CWorld* GetWorld() override { return nullptr; }
    CCamera* GetCamera() override { return nullptr; }
    CPickups* GetPickups() override { return nullptr; }
    C3DMarkers* Get3DMarkers() override { return nullptr; }
    CPad* GetPad() override { return nullptr; }
    CAERadioTrackManager* GetAERadioTrackManager() override { return nullptr; }
    CAudioEngine* GetAudioEngine() override { return nullptr; }
    CAEAudioHardware* GetAEAudioHardware() override { return nullptr; }
    CAESoundManager* GetAESoundManager() override { return nullptr; }
    CAudioContainer* GetAudioContainer() override { return nullptr; }
    CStats* GetStats() override { return nullptr; }
    CTasks* GetTasks() override { return nullptr; }
    CGameSettings* GetSettings() override { return nullptr; }
    CCarEnterExit* GetCarEnterExit() override { return nullptr; }
    CControllerConfigManager* GetControllerConfigManager() override { return nullptr; }
    CRenderWare* GetRenderWare() override { return nullptr; }
    CHandlingManager* GetHandlingManager() const noexcept override { return nullptr; }
    CAnimManager* GetAnimManager() override { return nullptr; }
    CStreaming* GetStreaming() override { return nullptr; }
    CVisibilityPlugins* GetVisibilityPlugins() override { return nullptr; }
    CKeyGen* GetKeyGen() override { return nullptr; }
    CRopes* GetRopes() override { return nullptr; }
    CFx* GetFx() override { return nullptr; }
    CFxManager* GetFxManager() override { return nullptr; }
    CWaterManager* GetWaterManager() override { return nullptr; }
    CWeaponStatManager* GetWeaponStatManager() override { return nullptr; }
    CPointLights* GetPointLights() override { return nullptr; }
    CColStore* GetCollisionStore() override { return nullptr; }
    CBuildingRemoval* GetBuildingRemoval() override { return nullptr; }
    CRenderer* GetRenderer() const noexcept override { return nullptr; }
    CVehicleAudioSettingsManager* GetVehicleAudioSettingsManager() const noexcept override { return nullptr; }

    CWeaponInfo* GetWeaponInfo(eWeaponType, eWeaponSkill = WEAPONSKILL_STD) override { return nullptr; }
    CModelInfo* GetModelInfo(DWORD, bool = false) override { return nullptr; }

    DWORD GetSystemTime() override;
    int GetSystemFrameCounter() const override { return m_frameCounter; }
    bool IsAtMenu() override { return m_systemState != SystemState::GS_PLAYING_GAME; }
    void StartGame() override { m_systemState = SystemState::GS_INIT_PLAYING_GAME; }
    void SetSystemState(SystemState::Enum State) override { m_systemState = State; }
    SystemState::Enum GetSystemState() override { return m_systemState; }
    void Pause(bool bPaused) override { m_paused = bPaused; }
    void SetTimeScale(float fTimeScale) override { m_timeScale = fTimeScale; }
    float GetFPS() override { return m_fps; }
    float GetTimeStep() override { return m_timeStep; }
    float GetOldTimeStep() override { return m_oldTimeStep; }
    float GetTimeScale() override { return m_timeScale; }

    void Initialize() override { m_initialized = true; }
    void Reset() override;
    void Terminate() override { m_initialized = false; }

    bool InitLocalPlayer(class CClientPed*) override { return false; }

    float GetGravity() override { return m_gravity; }
    void SetGravity(float fGravity) override { m_gravity = fGravity; }
    float GetGameSpeed() override { return m_gameSpeed; }
    void SetGameSpeed(float fSpeed) override { m_gameSpeed = fSpeed; }
    unsigned long GetMinuteDuration() override { return m_minuteDuration; }
    void SetMinuteDuration(unsigned long ulDelay) override { m_minuteDuration = ulDelay; }
    unsigned char GetBlurLevel() override { return m_blurLevel; }
    void SetBlurLevel(unsigned char ucLevel) override { m_blurLevel = ucLevel; }

    void SetJetpackWeaponEnabled(eWeaponType weaponType, bool bEnabled) override;
    bool GetJetpackWeaponEnabled(eWeaponType weaponType) override;

    eGameVersion GetGameVersion() override { return VERSION_UNKNOWN; }

    bool IsCheatEnabled(const char* szCheatName) override;
    bool SetCheatEnabled(const char* szCheatName, bool bEnable) override;
    void ResetCheats() override { m_cheats.clear(); }

    bool IsRandomFoliageEnabled() override { return m_randomFoliage; }
    void SetRandomFoliageEnabled(bool bEnable) override { m_randomFoliage = bEnable; }
    bool IsMoonEasterEggEnabled() override { return m_moonEasterEgg; }
    void SetMoonEasterEggEnabled(bool bEnable) override { m_moonEasterEgg = bEnable; }
    bool IsExtraAirResistanceEnabled() override { return m_extraAirResistance; }
    void SetExtraAirResistanceEnabled(bool bEnable) override { m_extraAirResistance = bEnable; }
    bool IsUnderWorldWarpEnabled() override { return m_underWorldWarp; }
    void SetUnderWorldWarpEnabled(bool bEnable) override { m_underWorldWarp = bEnable; }
    void SetVehicleSunGlareEnabled(bool bEnabled) override { m_vehicleSunGlare = bEnabled; }
    bool IsVehicleSunGlareEnabled() override { return m_vehicleSunGlare; }
    void SetCoronaZTestEnabled(bool isEnabled) override { m_coronaZTest = isEnabled; }
    bool IsCoronaZTestEnabled() const noexcept override { return m_coronaZTest; }
    bool IsWaterCreaturesEnabled() const noexcept override { return m_waterCreatures; }
    void SetWaterCreaturesEnabled(bool isEnabled) override { m_waterCreatures = isEnabled; }
    bool IsBurnFlippedCarsEnabled() const noexcept override { return m_burnFlippedCars; }
    void SetBurnFlippedCarsEnabled(bool isEnabled) override { m_burnFlippedCars = isEnabled; }
    bool IsFireballDestructEnabled() const noexcept override { return m_fireballDestruct; }
    void SetFireballDestructEnabled(bool isEnabled) override { m_fireballDestruct = isEnabled; }
    bool IsExtendedWaterCannonsEnabled() const noexcept override { return m_extendedWaterCannons; }
    void SetExtendedWaterCannonsEnabled(bool isEnabled) override { m_extendedWaterCannons = isEnabled; }
    bool IsRoadSignsTextEnabled() const noexcept override { return m_roadSignsText; }
    void SetRoadSignsTextEnabled(bool isEnabled) override { m_roadSignsText = isEnabled; }
    bool IsTunnelWeatherBlendEnabled() const noexcept override { return m_tunnelWeatherBlend; }
    void SetTunnelWeatherBlendEnabled(bool isEnabled) override { m_tunnelWeatherBlend = isEnabled; }
    bool IsIgnoreFireStateEnabled() const noexcept override { return m_ignoreFireState; }
    void SetIgnoreFireStateEnabled(bool isEnabled) override { m_ignoreFireState = isEnabled; }
    bool IsVehicleBurnExplosionsEnabled() const noexcept override { return m_vehicleBurnExplosions; }
    void SetVehicleBurnExplosionsEnabled(bool isEnabled) override { m_vehicleBurnExplosions = isEnabled; }

    CWeapon* CreateWeapon() override { return nullptr; }
    CWeaponStat* CreateWeaponStat(eWeaponType, eWeaponSkill) override { return nullptr; }
    void SetWeaponRenderEnabled(bool enabled) override { m_weaponRender = enabled; }
    bool IsWeaponRenderEnabled() const override { return m_weaponRender; }

    bool VerifySADataFileNames() override { return false; }
    bool PerformChecks() override { return true; }
    int& GetCheckStatus() override { return m_checkStatus; }

    void SetAsyncLoadingFromScript(bool bScriptEnabled, bool) override { m_asyncLoading = bScriptEnabled; }
    void SuspendASyncLoading(bool bSuspend, uint = 0) override { m_asyncSuspended = bSuspend; }
    bool IsASyncLoadingEnabled(bool bIgnoreSuspend = false) override {
        return m_asyncLoading && (bIgnoreSuspend || !m_asyncSuspended);
    }

    void FlushPendingRestreamIPL() override {}
    void ResetModelLodDistances() override {}
    void ResetModelFlags() override {}
    void ResetAlphaTransparencies() override {}
    void DisableVSync() override {}
    void ResetModelTimes() override {}

    void OnPedContextChange(CPed* pPedContext) override { m_pedContext = pPedContext; }
    CPed* GetPedContext() override { return m_pedContext; }
    void GetShaderReplacementStats(SShaderReplacementStats& outStats) override { outStats = {}; }

    void SetPreWeaponFireHandler(PreWeaponFireHandler* p) override { m_preWeaponFire = p; }
    void SetPostWeaponFireHandler(PostWeaponFireHandler* p) override { m_postWeaponFire = p; }
    void SetTaskSimpleBeHitHandler(TaskSimpleBeHitHandler* p) override { m_taskBeHit = p; }

    CObjectGroupPhysicalProperties* GetObjectGroupPhysicalProperties(unsigned char) override { return nullptr; }

    uint32_t GetBaseIDforDFF() override { return 0; }
    uint32_t GetBaseIDforTXD() override { return 20000; }
    uint32_t GetBaseIDforCOL() override { return 25000; }
    uint32_t GetBaseIDforIPL() override { return 25255; }
    uint32_t GetBaseIDforDAT() override { return 25511; }
    uint32_t GetBaseIDforIFP() override { return 25575; }
    uint32_t GetBaseIDforRRR() override { return 25755; }
    uint32_t GetBaseIDforSCM() override { return 26230; }
    uint32_t GetCountOfAllFileIDs() override { return 26316; }

    void RemoveGameWorld() override {}
    void RestoreGameWorld() override {}
    bool SetBuildingPoolSize(size_t) override { return false; }

private:
    bool m_initialized{false};
    bool m_paused{false};
    int m_frameCounter{0};
    int m_checkStatus{0};
    SystemState::Enum m_systemState{SystemState::GS_FRONTEND};
    float m_timeScale{1.0f};
    float m_fps{60.0f};
    float m_timeStep{1.0f / 60.0f};
    float m_oldTimeStep{1.0f / 60.0f};
    float m_gravity{0.008f};
    float m_gameSpeed{1.0f};
    unsigned long m_minuteDuration{1000};
    unsigned char m_blurLevel{0};
    bool m_randomFoliage{true};
    bool m_moonEasterEgg{true};
    bool m_extraAirResistance{true};
    bool m_underWorldWarp{true};
    bool m_vehicleSunGlare{true};
    bool m_coronaZTest{true};
    bool m_waterCreatures{true};
    bool m_burnFlippedCars{true};
    bool m_fireballDestruct{true};
    bool m_extendedWaterCannons{true};
    bool m_roadSignsText{true};
    bool m_tunnelWeatherBlend{true};
    bool m_ignoreFireState{false};
    bool m_vehicleBurnExplosions{true};
    bool m_weaponRender{true};
    bool m_asyncLoading{false};
    bool m_asyncSuspended{false};
    CPed* m_pedContext{nullptr};
    PreWeaponFireHandler* m_preWeaponFire{nullptr};
    PostWeaponFireHandler* m_postWeaponFire{nullptr};
    TaskSimpleBeHitHandler* m_taskBeHit{nullptr};
    std::unordered_map<std::string, bool> m_cheats;
    std::unordered_map<int, bool> m_jetpackWeapons;
};

}  // namespace mta_port::game_android
