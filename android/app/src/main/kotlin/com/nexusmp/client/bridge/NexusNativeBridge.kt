package com.nexusmp.client.bridge

/**
 * Pont JNI vers libnexus_android.so pour les prototypes d'interface mobile découplés
 * (Profils multi-serveurs, Roue radiale, Interactions contextuelles, Chat, Téléphone, Inventaire).
 * Note : le rendu 3D cubique provisoire a été retiré ; le cœur MTA réel réside dans libmta_android_core.so.
 */
object NexusNativeBridge {
    init {
        System.loadLibrary("nexus_android")
    }

    external fun nativeInit(resourcesPath: String)
    external fun nativeStartLocalServerAndConnect(
        profilePath: String,
        resourcesDir: String,
        playerName: String,
        roleToken: String
    ): Boolean

    external fun nativeConnect(host: String, port: Int, playerName: String, roleToken: String = ""): Boolean
    external fun nativeDisconnect()
    external fun nativeTick(
        dtSec: Float,
        moveJoyX: Float,
        moveJoyY: Float,
        camYawRad: Float,
        camPitchRad: Float,
        sprint: Boolean
    )

    external fun nativeExitVehicle()
    external fun nativeTriggerPrimaryAction(): Boolean
    external fun nativeOpenContextualRadial(): Boolean
    external fun nativeUpdateRadialTouch(dxNorm: Float, dyNorm: Float): Int
    external fun nativeCommitRadialTouch(): Boolean
    external fun nativeCloseRadial()
    external fun nativeSendChatOrCommand(text: String)
    external fun nativeTriggerServerEvent(eventName: String, arg: String)
    external fun nativeGetUiSnapshotJson(): String
}
