package com.nexusmp.client.bridge

/**
 * Pont JNI officiel vers libmta_android_core.so :
 * compile directement les véritables modules upstream/mtasa-blue (Shared/sdk, Shared/XML,
 * vendor/lua 5.1, CZoneNames, CEvents, CElementIDs, OpenNetBitStream/CNet, MtaClientSession)
 * ainsi que le moteur RenderWare open-source OpenGL ES 3.0 (IMG v2, IDE, IPL, DFF, TexDB)
 * pour Android arm64-v8a et x86_64 sous licence GNU GPLv3.
 */
object MtaNativeBridge {
    init {
        System.loadLibrary("mta_android_core")
    }

    external fun nativeGetMtaPortDiagnosticsJson(userGameDataPath: String): String
    external fun nativeLookupSanAndreasZone(x: Float, y: Float, z: Float): String

    // Session protocole réseau MTA:SA réel (mta-server64 + net.so open-source)
    external fun nativeMtaConnect(host: String, port: Int, nick: String, password: String = ""): Boolean
    external fun nativeMtaDisconnect()
    external fun nativeMtaPulse()
    external fun nativeMtaSendCommand(commandLine: String): Boolean
    external fun nativeMtaSendChatMessage(message: String): Boolean
    external fun nativeMtaSendServerEvent(
        eventName: String,
        sourceElementId: Long,
        arg1: String,
        arg2: String
    ): Boolean
    external fun nativeMtaSyncWorldStep(): String
    external fun nativeMtaGetSessionSnapshotJson(): String

    // Moteur RenderWare Open-Source OpenGL ES 3.0 (données légales extraites par l'utilisateur)
    external fun nativeRwMountUserData(userDataDir: String): Boolean
    external fun nativeRwUnmount()
    external fun nativeRwOnSurfaceCreated()
    external fun nativeRwOnSurfaceChanged(width: Int, height: Int)
    external fun nativeRwOnDrawFrame()
    external fun nativeRwReleaseGl()
    external fun nativeRwSetMoveInput(strafeX: Float, forwardY: Float, verticalZ: Float)
    external fun nativeRwAddLookDelta(deltaYawDeg: Float, deltaPitchDeg: Float)
    external fun nativeRwTeleport(x: Float, y: Float, z: Float, yawDeg: Float)
    external fun nativeRwSetControlMode(thirdPerson: Boolean)
    external fun nativeRwSetSprint(sprinting: Boolean)
    external fun nativeRwTriggerJump()
    external fun nativeRwSetPlayerSkin(skinName: String)
    external fun nativeRwGetStatsJson(): String
}
