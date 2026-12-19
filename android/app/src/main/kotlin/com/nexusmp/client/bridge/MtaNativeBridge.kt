package com.nexusmp.client.bridge

/**
 * Pont JNI officiel vers libmta_android_core.so :
 * compile directement les véritables modules upstream/mtasa-blue (Shared/sdk, Shared/XML,
 * vendor/lua 5.1, CZoneNames, CEvents, CElementIDs, OpenNetBitStream/CNet et MtaClientSession)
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
    external fun nativeMtaGetSessionSnapshotJson(): String
}
