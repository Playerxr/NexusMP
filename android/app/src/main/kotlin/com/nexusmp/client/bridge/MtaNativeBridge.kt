package com.nexusmp.client.bridge

/**
 * Pont JNI officiel vers libmta_android_core.so :
 * compile directement les véritables modules upstream/mtasa-blue (Shared/sdk, Shared/XML,
 * vendor/lua 5.1, CZoneNames, NetBitStreamInterface/CNet open-source et contrat CGame)
 * pour Android arm64-v8a et x86_64 sous licence GNU GPLv3.
 */
object MtaNativeBridge {
    init {
        System.loadLibrary("mta_android_core")
    }

    external fun nativeGetMtaPortDiagnosticsJson(userGameDataPath: String): String
    external fun nativeLookupSanAndreasZone(x: Float, y: Float, z: Float): String
}
